#include "export/ExportOutputTransaction.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <random>
#include <sstream>

#include "export/ExportInk.h"

namespace pdffix::pexport {
namespace {
std::atomic<unsigned> g_counter{0};

std::string hex(std::uint64_t v, int digits) {
    static const char* d = "0123456789abcdef";
    std::string s(static_cast<size_t>(digits), '0');
    for (int i = digits - 1; i >= 0; --i) { s[static_cast<size_t>(i)] = d[v & 15]; v >>= 4; }
    return s;
}
bool startsWith(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }
}  // namespace

bool isSafeFinalName(const std::string& n) {
    if (n.empty() || n.size() > 240 || n == "." || n == "..") return false;
    if (n.find_first_of("<>:\"/\\|?*") != std::string::npos) return false;
    for (unsigned char c : n) if (c < 0x20) return false;
    if (n.back() == '.' || n.back() == ' ') return false;
    return sanitizeFileComponent(n, 240) == n;  // fixed point of the sanitiser: also rejects reserved device names
}

// ---- OwnedTempDir ------------------------------------------------------------------------------------------------
std::unique_ptr<OwnedTempDir> OwnedTempDir::create(IFileOps& ops, const std::string& parent, const std::string& purpose, FsResult* error) {
    std::random_device rd;
    for (int attempt = 0; attempt < 8; ++attempt) {
        std::uint64_t rnd = (static_cast<std::uint64_t>(rd()) << 32) ^ rd();
        std::uint64_t tick = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        std::string name = std::string(kTempDirPrefix) + std::to_string(currentProcessId()) + "-" + hex(tick ^ rnd, 8) + "-" + std::to_string(g_counter++);
        std::string path = joinPath(parent, name);
        FsResult r = ops.createDirectoryExclusive(path);
        if (!r.ok) {
            if (r.code == kErrAlreadyExists || r.code == kErrFileExists) continue;  // improbable name clash: try another
            if (error) *error = r;
            return nullptr;
        }
        std::unique_ptr<OwnedTempDir> d(new OwnedTempDir(ops, path));
        std::ostringstream m;
        m << "librexpress-export-owner v1\npid=" << currentProcessId() << "\nstart=" << processStartTime100ns(currentProcessId())
          << "\npurpose=" << purpose << "\n";
        r = ops.createFileExclusive(d->filePath(kOwnerMarkerName), m.str());
        if (!r.ok) {
            ops.removeDirectory(path);
            if (error) *error = r;
            return nullptr;
        }
        return d;
    }
    if (error) *error = FsResult::fail(kErrAlreadyExists, "could not choose a unique temporary directory name");
    return nullptr;
}

OwnedTempDir::~OwnedTempDir() { dispose(); }

void OwnedTempDir::registerFile(const std::string& name) {
    if (std::find(files_.begin(), files_.end(), name) == files_.end()) files_.push_back(name);
}
void OwnedTempDir::unregisterFile(const std::string& name) { files_.erase(std::remove(files_.begin(), files_.end(), name), files_.end()); }

bool OwnedTempDir::dispose() {
    if (disposed_) return leftovers_.empty();
    disposed_ = true;
    leftovers_.clear();
    for (const auto& f : files_) {
        FsResult r = ops_.removeFile(filePath(f));
        if (!r.ok && r.code != kErrFileNotFound) leftovers_.push_back(filePath(f));
    }
    FsResult r = ops_.removeFile(filePath(kOwnerMarkerName));
    if (!r.ok && r.code != kErrFileNotFound) leftovers_.push_back(filePath(kOwnerMarkerName));
    if (leftovers_.empty()) {
        r = ops_.removeDirectory(path_);  // fails if anything foreign is inside: then the directory is deliberately left
        if (!r.ok && r.code != kErrFileNotFound) leftovers_.push_back(path_);
    } else {
        leftovers_.push_back(path_);
    }
    return leftovers_.empty();
}

// ---- stale sweep -------------------------------------------------------------------------------------------------
StaleSweepReport sweepStaleTempDirs(IFileOps& ops, const std::string& parent) {
    StaleSweepReport rep;
    std::vector<std::string> names;
    if (!ops.listDirectory(parent, &names).ok) return rep;
    for (const auto& n : names) {
        if (!startsWith(n, kTempDirPrefix)) continue;
        const std::string dir = joinPath(parent, n);
        FileStat st;
        if (!ops.stat(dir, &st).ok || !st.isDirectory) continue;
        std::string marker;
        if (!ops.readSmallFile(joinPath(dir, kOwnerMarkerName), &marker).ok || !startsWith(marker, "librexpress-export-owner v1\n")) {
            rep.kept.push_back(dir);
            continue;
        }
        unsigned long pid = 0;
        std::uint64_t start = 0;
        auto field = [&](const char* key) -> std::string {
            size_t p = marker.find(std::string("\n") + key + "=");
            if (p == std::string::npos) return {};
            p += std::string(key).size() + 2;
            return marker.substr(p, marker.find('\n', p) - p);
        };
        try {
            pid = std::stoul(field("pid"));
            start = std::stoull(field("start"));
        } catch (...) { rep.kept.push_back(dir); continue; }
        if (processIsAlive(pid, start)) { rep.kept.push_back(dir); continue; }
        // owner is gone: remove only files we recognise (staged parts and the marker); anything else keeps the dir
        std::vector<std::string> inside;
        ops.listDirectory(dir, &inside);
        bool clean = true;
        for (const auto& f : inside) {
            const bool ours = f == kOwnerMarkerName || (f.size() > 5 && f.compare(f.size() - 5, 5, ".part") == 0) || f == "source.pdf";
            if (!ours || !ops.removeFile(joinPath(dir, f)).ok) clean = false;
        }
        if (clean && ops.removeDirectory(dir).ok) rep.removed.push_back(dir);
        else rep.kept.push_back(dir);
    }
    return rep;
}

// ---- OutputTransaction -------------------------------------------------------------------------------------------
std::unique_ptr<OutputTransaction> OutputTransaction::begin(std::shared_ptr<IFileOps> ops, const Options& o, TxError* error) {
    FileStat st;
    FsResult r = ops->stat(o.destinationFolder, &st);
    if (!r.ok || !st.isDirectory) {
        if (error) *error = {"tx.destination", "The destination folder does not exist or is not a folder: " + o.destinationFolder, r.code};
        return nullptr;
    }
    FsResult te;
    auto temp = OwnedTempDir::create(*ops, o.destinationFolder, o.purpose, &te);
    if (!temp) {
        if (error) *error = {te.code == kErrAccessDenied ? "tx.permission" : (te.code == kErrDiskFull ? "tx.disk_full" : "tx.temp_dir"),
                             "Could not create the temporary directory in the destination folder: " + te.message, te.code};
        return nullptr;
    }
    std::unique_ptr<OutputTransaction> t(new OutputTransaction());
    t->ops_ = std::move(ops);
    t->opt_ = o;
    t->temp_ = std::move(temp);
    return t;
}

OutputTransaction::~OutputTransaction() { abort(); }

bool OutputTransaction::stage(const std::string& finalName, std::string* tempPath, TxError* error) {
    auto fail = [&](const char* code, const std::string& msg) { if (error) *error = {code, msg, 0}; return false; };
    if (state_ != TxState::Open) return fail("tx.state", "The transaction is no longer open.");
    if (!isSafeFinalName(finalName)) return fail("tx.name", "Unsafe output file name: " + finalName);
    for (const auto& it : items_)
        if (foldCaseKey(it.finalName) == foldCaseKey(finalName)) return fail("tx.duplicate", "Output name staged twice (case-insensitive): " + finalName);
    Item it;
    it.finalName = finalName;
    it.finalPath = joinPath(opt_.destinationFolder, finalName);
    if (!opt_.sourcePath.empty() && samePathCaseInsensitive(it.finalPath, opt_.sourcePath)) return fail("tx.source_identity", "The output would be the source file: " + finalName);
    it.tempName = std::to_string(items_.size() + 1) + ".part";
    it.tempPath = temp_->filePath(it.tempName);
    temp_->registerFile(it.tempName);
    *tempPath = it.tempPath;
    items_.push_back(std::move(it));
    return true;
}

bool OutputTransaction::markWritten(const std::string& finalName, std::uint64_t expectedBytes, TxError* error) {
    for (auto& it : items_) {
        if (it.finalName != finalName) continue;
        FileStat st;
        FsResult r = ops_->stat(it.tempPath, &st);
        if (!r.ok) { if (error) *error = {"tx.verify", "Staged file is missing: " + finalName, r.code}; return false; }
        if (st.size == 0) { if (error) *error = {"tx.verify", "Staged file is empty: " + finalName, 0}; return false; }
        if (expectedBytes != 0 && st.size != expectedBytes) { if (error) *error = {"tx.verify", "Staged file has an unexpected size: " + finalName, 0}; return false; }
        it.written = true;
        it.expectedBytes = st.size;
        return true;
    }
    if (error) *error = {"tx.unknown", "Unknown staged file: " + finalName, 0};
    return false;
}

bool OutputTransaction::checkFreeSpace(std::uint64_t required, TxError* error) {
    std::uint64_t freeBytes = 0;
    FsResult r = ops_->freeSpace(opt_.destinationFolder, &freeBytes);
    if (!r.ok) { if (error) *error = {"tx.disk_space", "Could not read free disk space: " + r.message, r.code}; return false; }
    constexpr std::uint64_t kMargin = 16ULL << 20;
    if (required > freeBytes || freeBytes - required < kMargin) {
        if (error) *error = {"tx.disk_space", "Not enough free disk space on the destination volume (need " + std::to_string(required) + " bytes plus a 16 MiB margin, have " + std::to_string(freeBytes) + ").", kErrDiskFull};
        return false;
    }
    return true;
}

bool OutputTransaction::rollback(std::vector<std::string>* leftovers) {
    bool complete = true;
    for (auto it = items_.rbegin(); it != items_.rend(); ++it) {
        if (!it->published) continue;
        FileStat cur;
        if (!ops_->stat(it->finalPath, &cur).ok) { it->published = false; continue; }  // already gone: nothing of ours remains
        if (!cur.sameFile(it->publishedId)) {  // someone replaced it: it is no longer ours
            leftovers->push_back(it->finalPath);
            complete = false;
            continue;
        }
        FsResult r = ops_->moveNoReplace(it->finalPath, it->tempPath);
        if (!r.ok) { leftovers->push_back(it->finalPath); complete = false; continue; }
        it->published = false;
        temp_->registerFile(it->tempName);  // back in our directory: ours to delete again
    }
    return complete;
}

PublishOutcome OutputTransaction::commit(const CancellationToken& token) {
    PublishOutcome out;
    if (state_ != TxState::Open) { out.error = {"tx.state", "The transaction is not open.", 0}; out.status = PublishStatus::RolledBack; return out; }
    if (items_.empty()) { out.error = {"tx.empty", "Nothing was staged.", 0}; out.status = PublishStatus::RolledBack; return out; }

    auto finishFailure = [&](bool cancelled, TxError e) {
        std::vector<std::string> left;
        bool complete = rollback(&left);
        out.error = std::move(e);
        out.leftovers = left;
        if (complete) {
            out.status = cancelled ? PublishStatus::CancelledRolledBack : PublishStatus::RolledBack;
            state_ = TxState::RolledBack;
            temp_->dispose();
        } else {
            out.status = cancelled ? PublishStatus::CancelledRollbackIncomplete : PublishStatus::RollbackIncomplete;
            state_ = TxState::Failed;
        }
        return out;
    };

    // 1. everything staged must have been verified by the writer
    for (const auto& it : items_)
        if (!it.written) return finishFailure(false, {"tx.unverified", "Staged file was not marked written: " + it.finalName, 0});
    // 2. nothing may exist at a final name now (the OS re-checks atomically at each rename; this gives an early, complete message)
    for (const auto& it : items_) {
        FileStat st;
        if (ops_->stat(it.finalPath, &st).ok) return finishFailure(false, {"tx.exists", "Refusing to overwrite an existing file: " + it.finalName, kErrAlreadyExists});
    }
    // 3. publish one by one; the commit point is the success of the last rename
    for (auto& it : items_) {
        if (token.isCancellationRequested()) return finishFailure(true, {"tx.cancelled", "Cancelled before the commit point.", kErrCancelled});
        FsResult r = ops_->moveNoReplace(it.tempPath, it.finalPath);
        if (!r.ok) {
            const char* code = (r.code == kErrAlreadyExists || r.code == kErrFileExists) ? "tx.exists" : r.code == kErrAccessDenied ? "tx.permission" : r.code == kErrDiskFull ? "tx.disk_full" : "tx.rename";
            return finishFailure(false, {code, "Could not publish " + it.finalName + ": " + r.message, r.code});
        }
        it.published = true;
        temp_->unregisterFile(it.tempName);
        FileStat st;
        if (ops_->stat(it.finalPath, &st).ok) it.publishedId = st;
    }
    // COMMIT POINT: all renames succeeded
    state_ = TxState::Committed;
    for (const auto& it : items_) out.published.push_back(it.finalPath);
    out.status = PublishStatus::Published;
    temp_->dispose();  // only the marker and the now-empty directory remain; published files are never touched
    return out;
}

void OutputTransaction::abort() {
    if (state_ == TxState::Open) state_ = TxState::RolledBack;
    // The temp directory only ever holds our own unpublished staged files, in every state (including Failed, i.e.
    // rollback incomplete): files that could not be moved back stay at their FINAL path, are reported in
    // PublishOutcome::leftovers and are never deleted. So disposing the temp directory is always safe.
    temp_->dispose();
}

}  // namespace pdffix::pexport
