// export_job_test: Phase 8.1 source snapshot, output transaction (incl. multi-process races) and job state machine.
// Uses real files in a private temp folder and a FAKE backend. No Ghostscript, no MuPDF document, no libtiff.
// Failure injection (rename errors, permission errors, "disk full") is SIMULATED through a wrapper around IFileOps;
// a genuine full-volume test is not part of this suite and is not claimed.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "export/ExportJob.h"
#include "export/ExportOutputTransaction.h"
#include "export/ExportSource.h"
#include "export/Sha256.h"
#include "export_test_util.h"

using namespace pdffix;
using namespace pdffix::pexport;
namespace fs = std::filesystem;

namespace {

// ---------------------------------------------------------------- helpers
fs::path u8(const std::string& s) { return fs::u8path(s); }
std::string str(const fs::path& p) { return p.u8string(); }

std::string readAll(const std::string& path) {
    std::ifstream f(u8(path), std::ios::binary);
    std::ostringstream o;
    o << f.rdbuf();
    return o.str();
}
void writeAll(const std::string& path, const std::string& content) {
    std::ofstream f(u8(path), std::ios::binary | std::ios::trunc);
    f << content;
}
bool exists(const std::string& p) { std::error_code ec; return fs::exists(u8(p), ec); }
std::vector<std::string> entries(const std::string& dir) {
    std::vector<std::string> v;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(u8(dir), ec)) v.push_back(str(e.path().filename()));
    std::sort(v.begin(), v.end());
    return v;
}
std::string join(const std::string& a, const std::string& b) { return joinPath(a, b); }
std::string sha(const std::string& path) {
    std::string c = readAll(path);
    return Sha256::hashHex(c.data(), c.size());
}

struct Sandbox {
    std::string root, src, tmp, dest;
    explicit Sandbox(const std::string& tag) {
        std::ostringstream n;
        n << "lx81_" << tag << "_" << GetCurrentProcessId() << "_" << std::chrono::steady_clock::now().time_since_epoch().count();
        root = str(fs::temp_directory_path() / n.str());
        src = join(root, "src"); tmp = join(root, "tmp"); dest = join(root, "dest");
        for (auto& d : {root, src, tmp, dest}) fs::create_directories(u8(d));
    }
    ~Sandbox() { std::error_code ec; fs::remove_all(u8("\\\\?\\" + root), ec); }
};

// IFileOps wrapper with deterministic fault injection hooks
class HookOps : public IFileOps {
public:
    explicit HookOps(std::shared_ptr<IFileOps> inner) : in_(std::move(inner)) {}
    std::function<FsResult(const std::string&, const std::string&, int)> beforeMove;  // return !ok to fail the call
    std::function<void(const std::string&, const std::string&, int)> afterMove;
    std::function<FsResult(const std::string&)> beforeCreateDir;
    std::function<void(const std::string&)> afterCopy;
    std::uint64_t freeOverride = 0;
    bool useFreeOverride = false;
    int moveCalls = 0;

    FsResult createDirectoryExclusive(const std::string& p) override {
        if (beforeCreateDir) { FsResult r = beforeCreateDir(p); if (!r.ok) return r; }
        return in_->createDirectoryExclusive(p);
    }
    FsResult createFileExclusive(const std::string& p, const std::string& c) override { return in_->createFileExclusive(p, c); }
    FsResult moveNoReplace(const std::string& a, const std::string& b) override {
        int n = ++moveCalls;
        if (beforeMove) { FsResult r = beforeMove(a, b, n); if (!r.ok) return r; }
        FsResult r = in_->moveNoReplace(a, b);
        if (r.ok && afterMove) afterMove(a, b, n);
        return r;
    }
    FsResult removeFile(const std::string& p) override { return in_->removeFile(p); }
    FsResult removeDirectory(const std::string& p) override { return in_->removeDirectory(p); }
    FsResult stat(const std::string& p, FileStat* o) override { return in_->stat(p, o); }
    FsResult listDirectory(const std::string& p, std::vector<std::string>* n) override { return in_->listDirectory(p, n); }
    FsResult readSmallFile(const std::string& p, std::string* c) override { return in_->readSmallFile(p, c); }
    FsResult freeSpace(const std::string& f, std::uint64_t* b) override {
        if (useFreeOverride) { *b = freeOverride; return FsResult::success(); }
        return in_->freeSpace(f, b);
    }
    FsResult copyNewFileHashed(const std::string& s, const std::string& d, const CancellationToken& t, CopyResult* o) override {
        FsResult r = in_->copyNewFileHashed(s, d, t, o);
        if (r.ok && afterCopy) afterCopy(s);
        return r;
    }
    FsResult hashFile(const std::string& p, const CancellationToken& t, std::string* s, std::uint64_t* b) override { return in_->hashFile(p, t, s, b); }

private:
    std::shared_ptr<IFileOps> in_;
};

std::string testPdfBytes(int seed) {
    std::string s = "%PDF-1.4\n% fake pdf for export tests, seed " + std::to_string(seed) + "\n";
    for (int i = 0; i < 5000; ++i) s += "line " + std::to_string(i * seed) + "\n";
    return s + "%%EOF\n";
}

// ---------------------------------------------------------------- SHA-256
void testSha256() {
    CHECK(Sha256::hashHex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(Sha256::hashHex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const char* two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(Sha256::hashHex(two, 56) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    std::string million(1000000, 'a');
    CHECK(Sha256::hashHex(million.data(), million.size()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    Sha256 h;  // split updates give the same digest
    for (size_t i = 0; i < million.size(); i += 777) h.update(million.data() + i, std::min<size_t>(777, million.size() - i));
    CHECK(h.hexDigest() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    std::string b55(55, 'x'), b56(56, 'x'), b64(64, 'x');  // padding boundaries
    CHECK(Sha256::hashHex(b55.data(), 55) != Sha256::hashHex(b56.data(), 56));
    CHECK(Sha256::hashHex(b64.data(), 64).size() == 64);
}

// ---------------------------------------------------------------- snapshot
void testSnapshot() {
    Sandbox sb("snap");
    auto ops = makeWinFileOps();
    const std::string orig = join(sb.src, "in.pdf");
    writeAll(orig, testPdfBytes(3));
    const std::string origHash = sha(orig);
    GenerationCounter gens;
    SourceRef ref; ref.path = orig; ref.generation = gens.current();
    std::unique_ptr<SourceSnapshot> snap;
    std::string err;
    CancellationSource cs;

    CHECK(acquireSnapshot(ops, ref, sb.tmp, &gens, cs.token(), &snap, &err) == SnapshotStatus::Ok && snap);
    CHECK(snap->identity().sha256 == origHash && snap->identity().sizeBytes == readAll(orig).size() && snap->identity().path != orig);
    CHECK(snap->identity().generation == ref.generation && snap->identity().kind == SourceKind::OriginalPdf);
    CHECK(sha(snap->path()) == origHash);
    CHECK(snap->verify(cs.token(), &err) && snap->isCurrent(gens));
    // the original is never modified and the snapshot survives its deletion/replacement
    CHECK(sha(orig) == origHash);
    fs::remove(u8(orig));
    CHECK(snap->verify(cs.token(), &err));
    writeAll(orig, "REPLACED");
    CHECK(snap->verify(cs.token(), &err) && sha(snap->path()) == origHash);
    // tampering with the snapshot is detected
    {
        std::ofstream f(u8(snap->path()), std::ios::binary | std::ios::app);
        f << "x";
    }
    CHECK(!snap->verify(cs.token(), &err));
    // snapshot lifetime owns its directory
    snap.reset();
    CHECK(entries(sb.tmp).empty());

    writeAll(orig, testPdfBytes(4));
    ref.generation = gens.current();
    // accepted preview revision is carried in the identity
    ref.kind = SourceKind::AcceptedAfterPreview; ref.previewRevision = 7;
    CHECK(acquireSnapshot(ops, ref, sb.tmp, &gens, cs.token(), &snap, &err) == SnapshotStatus::Ok);
    CHECK(snap->identity().kind == SourceKind::AcceptedAfterPreview && snap->identity().previewRevision == 7);
    // preview deletion after acquisition does not affect the job's source
    fs::remove(u8(orig));
    CHECK(snap->verify(cs.token(), &err));
    // stale generation after acquisition is observable by the owner but the snapshot stays valid
    gens.bump();
    CHECK(!snap->isCurrent(gens) && snap->verify(cs.token(), &err));
    snap.reset();

    // failure statuses leave nothing behind
    ref = SourceRef{}; ref.path = join(sb.src, "missing.pdf"); ref.generation = gens.current();
    CHECK(acquireSnapshot(ops, ref, sb.tmp, &gens, cs.token(), &snap, &err) == SnapshotStatus::SourceMissing && !snap);
    writeAll(orig, testPdfBytes(5));
    ref.path = orig;
    ref.generation = gens.current() - 1;
    CHECK(acquireSnapshot(ops, ref, sb.tmp, &gens, cs.token(), &snap, &err) == SnapshotStatus::Stale);
    ref.generation = gens.current();
    ref.expectedSha256 = std::string(64, '0');
    CHECK(acquireSnapshot(ops, ref, sb.tmp, &gens, cs.token(), &snap, &err) == SnapshotStatus::ChecksumMismatch);
    ref.expectedSha256 = sha(orig);
    CHECK(acquireSnapshot(ops, ref, sb.tmp, &gens, cs.token(), &snap, &err) == SnapshotStatus::Ok);
    snap.reset();
    cs.requestCancel();
    CHECK(acquireSnapshot(ops, ref, sb.tmp, &gens, cs.token(), &snap, &err) == SnapshotStatus::Cancelled && !snap);
    CHECK(acquireSnapshot(ops, ref, join(sb.root, "nope"), nullptr, CancellationToken(), &snap, &err) == SnapshotStatus::IoError);
    CHECK(entries(sb.tmp).empty());

    // source replaced while it is being copied
    auto hook = std::make_shared<HookOps>(ops);
    hook->afterCopy = [&](const std::string& s) { std::ofstream f(u8(s), std::ios::binary | std::ios::app); f << "more bytes appended during copy"; };
    ref.expectedSha256.clear();
    CHECK(acquireSnapshot(hook, ref, sb.tmp, &gens, CancellationToken(), &snap, &err) == SnapshotStatus::SourceChanged && !snap);
    CHECK(entries(sb.tmp).empty());
    // generation bumped while copying
    auto hook2 = std::make_shared<HookOps>(ops);
    hook2->afterCopy = [&](const std::string&) { gens.bump(); };
    ref.generation = gens.current();
    CHECK(acquireSnapshot(hook2, ref, sb.tmp, &gens, CancellationToken(), &snap, &err) == SnapshotStatus::Stale && entries(sb.tmp).empty());
    // Unicode and long source paths
    std::string uni = join(sb.src, "\xC3\xBC" "ber_\xE6\x97\xA5\xE6\x9C\xAC");
    fs::create_directories(u8(uni));
    std::string up = join(uni, "t\xC3\xABst_\xE5\x85\xA5\xE5\x8A\x9B.pdf");
    writeAll(up, testPdfBytes(6));
    ref.path = up; ref.generation = gens.current();
    CHECK(acquireSnapshot(ops, ref, sb.tmp, &gens, CancellationToken(), &snap, &err) == SnapshotStatus::Ok && snap->identity().sha256 == sha(up));
    snap.reset();
    std::string deep = sb.src;
    for (int i = 0; i < 8; ++i) { deep = join(deep, "directory_with_a_long_name_number_" + std::to_string(i) + "_padding_padding_padding"); CHECK(ops->createDirectoryExclusive(deep).ok); }
    std::string lp = join(deep, "long.pdf");
    CHECK(lp.size() > 300);
    {
        std::ofstream f(u8("\\\\?\\" + lp), std::ios::binary);
        f << testPdfBytes(7);
    }
    ref.path = lp;
    CHECK(acquireSnapshot(ops, ref, sb.tmp, &gens, CancellationToken(), &snap, &err) == SnapshotStatus::Ok && snap->identity().sizeBytes > 0);
}

// ---------------------------------------------------------------- transaction
struct Tx {
    std::shared_ptr<IFileOps> ops;
    std::unique_ptr<OutputTransaction> tx;
    TxError e;
};
Tx beginTx(std::shared_ptr<IFileOps> ops, const std::string& dest, const std::string& source = {}) {
    Tx t; t.ops = ops;
    t.tx = OutputTransaction::begin(ops, {dest, source, "test"}, &t.e);
    return t;
}
bool stageWrite(Tx& t, const std::string& name, const std::string& content) {
    std::string tmp;
    if (!t.tx->stage(name, &tmp, &t.e)) return false;
    writeAll(tmp, content);
    return t.tx->markWritten(name, content.size(), &t.e);
}
void removeAllIn(const std::string& dir) {
    for (auto& n : entries(dir)) { std::error_code ec; fs::remove_all(u8(join(dir, n)), ec); }
}

void testTransaction() {
    Sandbox sb("tx");
    auto real = makeWinFileOps();

    // 1. basic publish of three files: contents arrive, temp directory disappears, nothing else is left
    {
        Tx t = beginTx(real, sb.dest);
        CHECK(t.tx != nullptr);
        CHECK(entries(sb.dest).size() == 1 && entries(sb.dest)[0].rfind(kTempDirPrefix, 0) == 0);  // owned temp dir inside destination
        CHECK(stageWrite(t, "a.tif", "AAA") && stageWrite(t, "b.tif", "BBBB") && stageWrite(t, "c.tif", "CCCCC"));
        PublishOutcome o = t.tx->commit(CancellationToken());
        CHECK(o.status == PublishStatus::Published && o.committed() && o.published.size() == 3 && t.tx->state() == TxState::Committed);
        CHECK(readAll(join(sb.dest, "a.tif")) == "AAA" && readAll(join(sb.dest, "c.tif")) == "CCCCC");
        CHECK((entries(sb.dest) == std::vector<std::string>{"a.tif", "b.tif", "c.tif"}));
        t.tx.reset();
        CHECK((entries(sb.dest) == std::vector<std::string>{"a.tif", "b.tif", "c.tif"}));  // destroying a committed tx never deletes output
    }
    removeAllIn(sb.dest);

    // 2. existing destination files are never overwritten (pre-check path)
    {
        writeAll(join(sb.dest, "b.tif"), "OLD");
        Tx t = beginTx(real, sb.dest);
        CHECK(stageWrite(t, "a.tif", "A") && stageWrite(t, "b.tif", "B") && stageWrite(t, "c.tif", "C"));
        PublishOutcome o = t.tx->commit(CancellationToken());
        CHECK(o.status == PublishStatus::RolledBack && o.error.code == "tx.exists" && t.tx->state() == TxState::RolledBack);
        CHECK(readAll(join(sb.dest, "b.tif")) == "OLD" && (entries(sb.dest) == std::vector<std::string>{"b.tif"}));
        fs::remove(u8(join(sb.dest, "b.tif")));
    }
    // 3. a foreign file appears AFTER planning, between two renames: the OS refuses the overwrite, earlier files roll back
    {
        auto hook = std::make_shared<HookOps>(real);
        hook->beforeMove = [&](const std::string&, const std::string&, int n) {
            if (n == 2) writeAll(join(sb.dest, "b.tif"), "FOREIGN");  // created by "another process" just before the 2nd rename
            return FsResult::success();
        };
        Tx t = beginTx(hook, sb.dest);
        CHECK(stageWrite(t, "a.tif", "A") && stageWrite(t, "b.tif", "B") && stageWrite(t, "c.tif", "C"));
        PublishOutcome o = t.tx->commit(CancellationToken());
        CHECK(o.status == PublishStatus::RolledBack && o.error.code == "tx.exists");
        CHECK(readAll(join(sb.dest, "b.tif")) == "FOREIGN" && !exists(join(sb.dest, "a.tif")) && !exists(join(sb.dest, "c.tif")));
        CHECK((entries(sb.dest) == std::vector<std::string>{"b.tif"}));
        fs::remove(u8(join(sb.dest, "b.tif")));
    }
    // 4. injected rename error (permission) at the 3rd file: complete rollback
    {
        auto hook = std::make_shared<HookOps>(real);
        hook->beforeMove = [](const std::string&, const std::string&, int n) { return n == 3 ? FsResult::fail(kErrAccessDenied, "injected") : FsResult::success(); };
        Tx t = beginTx(hook, sb.dest);
        CHECK(stageWrite(t, "a.tif", "A") && stageWrite(t, "b.tif", "B") && stageWrite(t, "c.tif", "C"));
        PublishOutcome o = t.tx->commit(CancellationToken());
        CHECK(o.status == PublishStatus::RolledBack && o.error.code == "tx.permission" && o.error.win32 == kErrAccessDenied && o.published.empty());
        CHECK(entries(sb.dest).empty());
    }
    // 5. simulated disk-full during publication
    {
        auto hook = std::make_shared<HookOps>(real);
        hook->beforeMove = [](const std::string&, const std::string&, int n) { return n == 2 ? FsResult::fail(kErrDiskFull, "simulated disk full") : FsResult::success(); };
        Tx t = beginTx(hook, sb.dest);
        CHECK(stageWrite(t, "a.tif", "A") && stageWrite(t, "b.tif", "B"));
        PublishOutcome o = t.tx->commit(CancellationToken());
        CHECK(o.status == PublishStatus::RolledBack && o.error.code == "tx.disk_full" && entries(sb.dest).empty());
    }
    // 6. rollback itself fails: nothing is deleted, the published file is reported, the temp dir is kept for recovery
    {
        auto hook = std::make_shared<HookOps>(real);
        hook->beforeMove = [](const std::string&, const std::string&, int n) { return n >= 2 ? FsResult::fail(kErrAccessDenied, "injected") : FsResult::success(); };
        Tx t = beginTx(hook, sb.dest);
        CHECK(stageWrite(t, "a.tif", "A") && stageWrite(t, "b.tif", "B"));
        PublishOutcome o = t.tx->commit(CancellationToken());
        CHECK(o.status == PublishStatus::RollbackIncomplete && o.leftovers.size() == 1 && o.leftovers[0] == join(sb.dest, "a.tif") && t.tx->state() == TxState::Failed);
        CHECK(readAll(join(sb.dest, "a.tif")) == "A");  // never deleted
        std::string td = t.tx->tempDir();
        t.tx.reset();
        // the temp dir only held our unpublished staged file and is removed; the published file stays at its final path
        CHECK(!exists(td) && exists(join(sb.dest, "a.tif")) && readAll(join(sb.dest, "a.tif")) == "A");
        CHECK((entries(sb.dest) == std::vector<std::string>{"a.tif"}));
        removeAllIn(sb.dest);
    }
    // 7. a published file that someone replaced meanwhile is NOT ours to move back or delete
    {
        auto hook = std::make_shared<HookOps>(real);
        hook->beforeMove = [&](const std::string&, const std::string&, int n) {
            if (n != 2) return FsResult::success();
            fs::remove(u8(join(sb.dest, "a.tif")));
            writeAll(join(sb.dest, "a.tif"), "SOMEONE ELSE'S FILE WITH DIFFERENT SIZE");
            return FsResult::fail(kErrAccessDenied, "injected");
        };
        Tx t = beginTx(hook, sb.dest);
        CHECK(stageWrite(t, "a.tif", "A") && stageWrite(t, "b.tif", "B"));
        PublishOutcome o = t.tx->commit(CancellationToken());
        CHECK(o.status == PublishStatus::RollbackIncomplete && o.leftovers.size() == 1);
        CHECK(readAll(join(sb.dest, "a.tif")) == "SOMEONE ELSE'S FILE WITH DIFFERENT SIZE");
        t.tx.reset();
        removeAllIn(sb.dest);
    }
    // 8. cancellation: before the commit (rolled back), between renames (rolled back), after the last rename (committed)
    {
        CancellationSource cs;
        cs.requestCancel();
        Tx t = beginTx(real, sb.dest);
        CHECK(stageWrite(t, "a.tif", "A") && stageWrite(t, "b.tif", "B"));
        PublishOutcome o = t.tx->commit(cs.token());
        CHECK(o.status == PublishStatus::CancelledRolledBack && entries(sb.dest).empty());
    }
    {
        CancellationSource cs;
        auto hook = std::make_shared<HookOps>(real);
        hook->afterMove = [&](const std::string&, const std::string&, int n) { if (n == 1) cs.requestCancel(); };
        Tx t = beginTx(hook, sb.dest);
        CHECK(stageWrite(t, "a.tif", "A") && stageWrite(t, "b.tif", "B") && stageWrite(t, "c.tif", "C"));
        PublishOutcome o = t.tx->commit(cs.token());
        CHECK(o.status == PublishStatus::CancelledRolledBack && entries(sb.dest).empty());
    }
    {
        CancellationSource cs;
        auto hook = std::make_shared<HookOps>(real);
        hook->afterMove = [&](const std::string&, const std::string&, int n) { if (n == 3) cs.requestCancel(); };  // after the LAST rename
        Tx t = beginTx(hook, sb.dest);
        CHECK(stageWrite(t, "a.tif", "A") && stageWrite(t, "b.tif", "B") && stageWrite(t, "c.tif", "C"));
        PublishOutcome o = t.tx->commit(cs.token());
        CHECK(o.status == PublishStatus::Published && o.published.size() == 3);  // commit point passed: cancel cannot undo it
        t.tx.reset();
        CHECK((entries(sb.dest) == std::vector<std::string>{"a.tif", "b.tif", "c.tif"}));
        removeAllIn(sb.dest);
    }
    // 9. abort / destruction before commit cleans the temp dir and publishes nothing
    {
        Tx t = beginTx(real, sb.dest);
        CHECK(stageWrite(t, "a.tif", "A"));
        t.tx.reset();
        CHECK(entries(sb.dest).empty());
        Tx t2 = beginTx(real, sb.dest);
        CHECK(stageWrite(t2, "a.tif", "A"));
        t2.tx->abort();
        CHECK(entries(sb.dest).empty());
        CHECK(!stageWrite(t2, "z.tif", "Z") && t2.e.code == "tx.state");
    }
    // 10. staging rules: unsafe names, duplicates (case-insensitive), the source file itself, unverified/empty/wrong-size files
    {
        const std::string srcFile = join(sb.dest, "source.pdf");
        Tx t = beginTx(real, sb.dest, srcFile);
        std::string tmp;
        for (auto bad : {"..\\x.tif", "a/b.tif", "CON.tif", "x.tif ", "x.tif.", "", ".", "..", "a:b.tif", "con", "nul.txt"})
            CHECK_MSG(!t.tx->stage(bad, &tmp, &t.e) && (t.e.code == "tx.name"), bad);
        CHECK(!t.tx->stage("source.pdf", &tmp, &t.e) && t.e.code == "tx.source_identity");
        CHECK(!t.tx->stage("SOURCE.PDF", &tmp, &t.e) && t.e.code == "tx.source_identity");
        CHECK(t.tx->stage("a.tif", &tmp, &t.e));
        CHECK(!t.tx->stage("A.TIF", &tmp, &t.e) && t.e.code == "tx.duplicate");
        CHECK(!t.tx->markWritten("a.tif", 0, &t.e) && t.e.code == "tx.verify");   // staged file missing
        writeAll(tmp, "");
        CHECK(!t.tx->markWritten("a.tif", 0, &t.e));                                // empty
        writeAll(tmp, "123");
        CHECK(!t.tx->markWritten("a.tif", 5, &t.e));                                // wrong size
        CHECK(!t.tx->markWritten("nope.tif", 0, &t.e) && t.e.code == "tx.unknown");
        PublishOutcome o = t.tx->commit(CancellationToken());                       // never verified => refused
        CHECK(o.status == PublishStatus::RolledBack && o.error.code == "tx.unverified");
        Tx e = beginTx(real, sb.dest);
        CHECK(e.tx->commit(CancellationToken()).error.code == "tx.empty");
    }
    // 11. destination problems
    {
        TxError e;
        CHECK(OutputTransaction::begin(real, {join(sb.root, "no_such_folder"), "", "t"}, &e) == nullptr && e.code == "tx.destination");
        writeAll(join(sb.root, "afile"), "x");
        CHECK(OutputTransaction::begin(real, {join(sb.root, "afile"), "", "t"}, &e) == nullptr && e.code == "tx.destination");
        auto hook = std::make_shared<HookOps>(real);
        hook->beforeCreateDir = [](const std::string&) { return FsResult::fail(kErrDiskFull, "simulated"); };
        CHECK(OutputTransaction::begin(hook, {sb.dest, "", "t"}, &e) == nullptr && e.code == "tx.disk_full");
        hook->beforeCreateDir = [](const std::string&) { return FsResult::fail(kErrAccessDenied, "simulated"); };
        CHECK(OutputTransaction::begin(hook, {sb.dest, "", "t"}, &e) == nullptr && e.code == "tx.permission");
        CHECK(entries(sb.dest).empty());
    }
    // 12. free-space checks (simulated volumes; the real query is exercised too)
    {
        auto hook = std::make_shared<HookOps>(real);
        Tx t = beginTx(hook, sb.dest);
        hook->useFreeOverride = true; hook->freeOverride = 1000;
        CHECK(!t.tx->checkFreeSpace(10, &t.e) && t.e.code == "tx.disk_space");
        hook->freeOverride = (16ULL << 20) + 100;
        CHECK(t.tx->checkFreeSpace(100, &t.e) && !t.tx->checkFreeSpace(101, &t.e));
        hook->useFreeOverride = false;
        CHECK(t.tx->checkFreeSpace(1024, &t.e));
        CHECK(!t.tx->checkFreeSpace(~0ULL / 2, &t.e));
    }
    // 13. Unicode destination, Unicode file names, and a destination path far beyond MAX_PATH
    {
        std::string d = join(sb.dest, "\xC3\x9C" "nic\xC3\xB6" "de_\xE6\x97\xA5\xE6\x9C\xAC");
        CHECK(real->createDirectoryExclusive(d).ok);
        for (int i = 0; i < 8; ++i) { d = join(d, "directory_with_a_long_name_number_" + std::to_string(i) + "_padding_padding_padding"); CHECK(real->createDirectoryExclusive(d).ok); }
        CHECK(d.size() > 300);
        Tx t = beginTx(real, d);
        CHECK(t.tx != nullptr);
        const std::string name = "t\xC3\xABst_\xE5\x85\xA5\xE5\x8A\x9B.tif";
        std::string tmp;
        CHECK(t.tx->stage(name, &tmp, &t.e));
        {
            std::ofstream f(u8("\\\\?\\" + tmp), std::ios::binary);
            f << "unicode";
        }
        CHECK(t.tx->markWritten(name, 7, &t.e));
        PublishOutcome o = t.tx->commit(CancellationToken());
        CHECK(o.status == PublishStatus::Published && o.published.size() == 1);
        FileStat st;
        CHECK(real->stat(join(d, name), &st).ok && st.size == 7);
        std::vector<std::string> names;
        CHECK(real->listDirectory(d, &names).ok && names.size() == 1 && names[0] == name);
    }
}

// ---------------------------------------------------------------- stale temp dirs
void testStaleSweep() {
    Sandbox sb("sweep");
    auto ops = makeWinFileOps();
    // a process that has exited: its pid + start time are recorded in a forged marker
    STARTUPINFOW si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"cmd.exe /c exit 0";
    CHECK(CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
    WaitForSingleObject(pi.hProcess, 10000);
    FILETIME c, e, k, u;
    GetProcessTimes(pi.hProcess, &c, &e, &k, &u);
    const std::uint64_t deadStart = (static_cast<std::uint64_t>(c.dwHighDateTime) << 32) | c.dwLowDateTime;
    const unsigned long deadPid = pi.dwProcessId;
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    CHECK(!processIsAlive(deadPid, deadStart));

    auto marker = [](unsigned long pid, std::uint64_t start) {
        return "librexpress-export-owner v1\npid=" + std::to_string(pid) + "\nstart=" + std::to_string(start) + "\npurpose=test\n";
    };
    auto mk = [&](const std::string& name, const std::string& markerText, bool foreignFile) {
        std::string d = join(sb.dest, name);
        fs::create_directories(u8(d));
        if (!markerText.empty()) writeAll(join(d, kOwnerMarkerName), markerText);
        writeAll(join(d, "1.part"), "partial");
        if (foreignFile) writeAll(join(d, "precious.docx"), "user data");
        return d;
    };
    const unsigned long self = currentProcessId();
    const std::uint64_t selfStart = processStartTime100ns(self);
    std::string dDead = mk(std::string(kTempDirPrefix) + "dead", marker(deadPid, deadStart), false);
    std::string dReuse = mk(std::string(kTempDirPrefix) + "reuse", marker(self, selfStart + 12345), false);  // pid alive but start time differs: pid was reused
    std::string dAlive = mk(std::string(kTempDirPrefix) + "alive", marker(self, selfStart), false);
    std::string dNoMarker = mk(std::string(kTempDirPrefix) + "nomarker", "", false);
    std::string dForeign = mk(std::string(kTempDirPrefix) + "foreign", marker(deadPid, deadStart), true);
    std::string dGarbage = mk(std::string(kTempDirPrefix) + "garbage", "this is not our marker", false);
    std::string dOther = join(sb.dest, "my_own_folder");
    fs::create_directories(u8(dOther));
    writeAll(join(dOther, "x.txt"), "x");

    StaleSweepReport r = sweepStaleTempDirs(*ops, sb.dest);
    CHECK(!exists(dDead) && !exists(dReuse));
    CHECK(exists(dAlive) && exists(dNoMarker) && exists(dForeign) && exists(dGarbage) && exists(dOther));
    CHECK(exists(join(dForeign, "precious.docx")) && readAll(join(dForeign, "precious.docx")) == "user data");
    CHECK(r.removed.size() == 2 && r.kept.size() == 4);
    CHECK(readAll(join(dOther, "x.txt")) == "x");
    // a live OwnedTempDir is never swept
    FsResult fe;
    auto live = OwnedTempDir::create(*ops, sb.dest, "live", &fe);
    CHECK(live != nullptr);
    sweepStaleTempDirs(*ops, sb.dest);
    CHECK(exists(live->path()));
    CHECK(live->dispose() && !exists(live->path()));
}

// ---------------------------------------------------------------- races
int raceChild(int argc, char** argv) {  // --race-child <dest> <name> <startMs(FILETIME/10000)> <resultFile>
    if (argc < 6) return 2;
    auto ops = makeWinFileOps();
    TxError e;
    auto tx = OutputTransaction::begin(ops, {argv[2], "", "race"}, &e);
    std::string result;
    if (!tx) result = "ERR begin " + e.code;
    else {
        std::string tmp;
        const std::string content = "child-" + std::to_string(GetCurrentProcessId());
        if (!tx->stage(argv[3], &tmp, &e)) result = "ERR stage";
        else {
            writeAll(tmp, content);
            tx->markWritten(argv[3], content.size(), &e);
            const long long when = _atoi64(argv[4]);
            FILETIME ft; ULARGE_INTEGER u;
            do { GetSystemTimeAsFileTime(&ft); u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime; } while (static_cast<long long>(u.QuadPart / 10000) < when);
            PublishOutcome o = tx->commit(CancellationToken());
            result = o.committed() ? "WIN " + content : "LOSE " + o.error.code;
        }
    }
    tx.reset();
    writeAll(argv[5], result);
    return 0;
}

std::vector<HANDLE> spawnChildren(const std::string& dest, const std::vector<std::string>& names, long long when, const std::vector<std::string>& resultFiles) {
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    std::vector<HANDLE> procs;
    for (size_t i = 0; i < names.size(); ++i) {
        std::wstring w = L"\"" + std::wstring(exe) + L"\" --race-child \"" + u8(dest).wstring() + L"\" " + u8(names[i]).wstring() + L" " +
                         std::to_wstring(when) + L" \"" + u8(resultFiles[i]).wstring() + L"\"";
        STARTUPINFOW si{}; si.cb = sizeof(si); PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, w.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { procs.push_back(pi.hProcess); CloseHandle(pi.hThread); }
    }
    return procs;
}
long long nowMs100() {
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    return static_cast<long long>(u.QuadPart / 10000);
}
bool noTempDirs(const std::string& dir) {
    for (auto& e : entries(dir)) if (e.rfind(kTempDirPrefix, 0) == 0) return false;
    return true;
}

void testRaces() {
    Sandbox sb("race");
    auto real = makeWinFileOps();
    // (a) several processes publish the SAME name at the same instant: exactly one wins, nobody overwrites anybody
    for (int trial = 0; trial < 3; ++trial) {
        const std::string name = "raced_" + std::to_string(trial) + ".tif";
        std::vector<std::string> names(6, name), results;
        for (int i = 0; i < 6; ++i) results.push_back(join(sb.root, "result_" + std::to_string(trial) + "_" + std::to_string(i) + ".txt"));
        auto procs = spawnChildren(sb.dest, names, nowMs100() + 2500, results);
        CHECK(procs.size() == 6);
        for (HANDLE h : procs) { WaitForSingleObject(h, 60000); CloseHandle(h); }
        int wins = 0, loses = 0;
        std::string winnerContent;
        for (auto& rf : results) {
            std::string r = readAll(rf);
            if (r.rfind("WIN ", 0) == 0) { ++wins; winnerContent = r.substr(4); }
            else if (r.rfind("LOSE ", 0) == 0) ++loses;
            else CHECK_MSG(false, "unexpected child result: " + r);
        }
        CHECK_MSG(wins == 1 && loses == 5, "wins=" + std::to_string(wins) + " loses=" + std::to_string(loses));
        CHECK(readAll(join(sb.dest, name)) == winnerContent && !winnerContent.empty());
        CHECK(noTempDirs(sb.dest));  // every loser cleaned its own temp dir; nobody removed another process's
    }
    // (b) processes publishing DIFFERENT names into the same folder never interfere
    {
        std::vector<std::string> names, results;
        for (int i = 0; i < 4; ++i) { names.push_back("distinct_" + std::to_string(i) + ".tif"); results.push_back(join(sb.root, "diff_result_" + std::to_string(i) + ".txt")); }
        auto procs = spawnChildren(sb.dest, names, nowMs100() + 2500, results);
        for (HANDLE h : procs) { WaitForSingleObject(h, 60000); CloseHandle(h); }
        int wins = 0;
        for (auto& rf : results) if (readAll(rf).rfind("WIN ", 0) == 0) ++wins;
        CHECK(wins == 4 && noTempDirs(sb.dest));
    }
    // (c) threads in one process, same destination, same name
    {
        std::atomic<bool> go{false};
        std::atomic<int> wins{0}, losses{0};
        std::vector<std::thread> th;
        for (int i = 0; i < 6; ++i)
            th.emplace_back([&, i] {
                auto ops = makeWinFileOps();
                TxError e;
                auto tx = OutputTransaction::begin(ops, {sb.dest, "", "thr"}, &e);
                std::string tmp;
                tx->stage("threads.tif", &tmp, &e);
                writeAll(tmp, "thread-" + std::to_string(i));
                tx->markWritten("threads.tif", 0, &e);
                while (!go.load()) std::this_thread::yield();
                if (tx->commit(CancellationToken()).committed()) ++wins; else ++losses;
            });
        go = true;
        for (auto& t : th) t.join();
        CHECK(wins == 1 && losses == 5 && readAll(join(sb.dest, "threads.tif")).rfind("thread-", 0) == 0);
        CHECK(noTempDirs(sb.dest));
    }
    // (d) many transactions get distinct temp directories
    {
        std::set<std::string> dirs;
        std::vector<std::unique_ptr<OutputTransaction>> txs;
        for (int i = 0; i < 20; ++i) {
            TxError e;
            auto t = OutputTransaction::begin(real, {sb.dest, "", "many"}, &e);
            CHECK(t != nullptr);
            if (t) { dirs.insert(t->tempDir()); txs.push_back(std::move(t)); }
        }
        CHECK(dirs.size() == 20);
    }
}

// ---------------------------------------------------------------- job
class FakeBackend : public IExportBackend {
public:
    DocumentFacts facts;
    bool failInspect = false, throwInExport = false, tamperSnapshot = false, blockUntilCancel = false, cancelInInspect = false;
    int failExportAt = -1, failVerifyAt = -1;
    int slowMs = 0;
    std::uint64_t fileBytes = 1000;
    std::function<void(size_t)> onExport;
    std::atomic<bool> inside{false};
    std::atomic<int> exported{0};

    BackendStatus inspect(const std::string& path, const ExportSettings&, DocumentFacts* out, const CancellationToken&) override {
        if (failInspect) return BackendStatus::failed("inspect.failed", "cannot read document");
        if (cancelInInspect) return BackendStatus::cancelled();
        if (!exists(path)) return BackendStatus::failed("inspect.nofile", "snapshot missing");
        *out = facts;
        return BackendStatus::ok();
    }
    BackendStatus exportFile(const ExportPlan& plan, size_t i, const std::string& tmp, const CancellationToken& token, const FileProgressFn& progress) override {
        inside = true;
        if (onExport) onExport(i);
        if (blockUntilCancel) {
            while (!token.isCancellationRequested()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            return BackendStatus::cancelled();
        }
        if (throwInExport) throw std::runtime_error("backend exploded");
        if (static_cast<int>(i) == failExportAt) return BackendStatus::failed("render.failed", "render error in file " + std::to_string(i));
        for (int step = 0; step < 4; ++step) {
            if (token.isCancellationRequested()) return BackendStatus::cancelled();
            if (slowMs) std::this_thread::sleep_for(std::chrono::milliseconds(slowMs));
            progress(static_cast<std::uint64_t>(step + 1), 4);
        }
        writeAll(tmp, std::string(static_cast<size_t>(fileBytes), static_cast<char>('a' + i)));
        if (tamperSnapshot) { std::ofstream f(u8(plan.source.path), std::ios::binary | std::ios::app); f << "tampered"; }
        ++exported;
        return BackendStatus::ok();
    }
    BackendStatus verifyFile(const ExportPlan&, size_t i, const std::string& tmp, const CancellationToken&) override {
        if (static_cast<int>(i) == failVerifyAt) return BackendStatus::failed("dim", "dimensions do not match the plan");
        if (!exists(tmp)) return BackendStatus::failed("missing", "staged file missing");
        return BackendStatus::ok();
    }
};

struct JobEnv {
    Sandbox sb;
    std::shared_ptr<FakeBackend> backend = std::make_shared<FakeBackend>();
    GenerationCounter gens;
    ExportJobConfig cfg;
    std::string original;
    std::mutex mu;
    std::vector<ExportProgress> events;

    explicit JobEnv(const std::string& tag, int pages = 1, bool perPage = false) : sb(tag) {
        original = join(sb.src, "in.pdf");
        writeAll(original, testPdfBytes(11));
        cfg.settings.source.path = original;
        cfg.settings.source.generation = gens.current();
        cfg.settings.destination = {sb.dest, "out"};
        cfg.settings.dpi = 72;
        cfg.settings.compression = TiffCompression::None;
        if (perPage) cfg.settings.layout = TiffLayout::FilePerPage;
        cfg.tempRoot = sb.tmp;
        cfg.backend = backend;
        cfg.generations = &gens;
        cfg.jobId = 42;
        backend->facts.pageCount = pages;
        for (int i = 0; i < pages; ++i) {
            PageBoxData p; p.media = {0, 0, 612, 792};
            backend->facts.pages.push_back(p);
        }
        cfg.onProgress = [this](const ExportProgress& p) { std::lock_guard<std::mutex> l(mu); events.push_back(p); };
    }
    int terminals() {
        std::lock_guard<std::mutex> l(mu);
        int n = 0;
        for (auto& e : events) if (isTerminal(e.state)) ++n;
        return n;
    }
    bool lastEventIsTerminal() { std::lock_guard<std::mutex> l(mu); return !events.empty() && isTerminal(events.back().state); }
    bool clean() { return entries(sb.tmp).empty() && entries(sb.dest).empty(); }
};

using S = ExportState;
const std::vector<S> kHappy = {S::Validating, S::PreparingSource, S::Planning, S::Exporting, S::Verifying, S::Publishing, S::Completed};

void testJobHappyPath() {
    JobEnv env("happy", 3, true);
    const std::string origHash = sha(env.original);
    ExportJob job(env.cfg);
    ExportResult r = job.run();
    CHECK_MSG(r.terminal == S::Completed, r.error.message);
    CHECK(r.history == kHappy);
    CHECK(r.published.size() == 3 && r.cleanupComplete && r.leftovers.empty() && !r.cancelTooLate);
    CHECK((entries(env.sb.dest) == std::vector<std::string>{"out_p001.tif", "out_p002.tif", "out_p003.tif"}));
    CHECK(readAll(join(env.sb.dest, "out_p002.tif")) == std::string(1000, 'b'));
    CHECK(entries(env.sb.tmp).empty());  // snapshot and its directory are gone
    CHECK(sha(env.original) == origHash);
    CHECK(r.plan.ok() && r.plan.files.size() == 3 && r.generation == env.cfg.settings.source.generation);
    CHECK(job.state() == S::Completed && job.finished());
    // exactly one terminal callback, last, with states in order and structured progress during export
    CHECK(env.terminals() == 1 && env.lastEventIsTerminal());
    std::vector<S> seen;
    bool progressSeen = false;
    for (auto& e : env.events) {
        if (seen.empty() || seen.back() != e.state) seen.push_back(e.state);
        if (e.state == S::Exporting && e.unitsTotal == 4 && e.fileCount == 3) progressSeen = true;
        CHECK(e.jobId == 42);
    }
    CHECK(seen == kHappy && progressSeen);
    // a job runs once
    ExportResult again = job.run();
    CHECK(again.terminal == S::Failed && again.error.code == "internal.reuse" && env.terminals() == 1);
    // single multi-page file
    JobEnv e2("happy2", 3, false);
    ExportJob j2(e2.cfg);
    ExportResult r2 = j2.run();
    CHECK(r2.terminal == S::Completed && (entries(e2.sb.dest) == std::vector<std::string>{"out.tif"}));
    // asynchronous run
    JobEnv e3("happy3", 1);
    ExportJob j3(e3.cfg);
    j3.start();
    ExportResult r3 = j3.wait();
    CHECK(r3.terminal == S::Completed && r3.history == kHappy && j3.finished());
    // QR-1D: reserve the one-shot claim BEFORE launching a worker. Concurrent
    // starts must neither overwrite a joinable thread nor publish twice.
    for (int iteration = 0; iteration < 20; ++iteration) {
        JobEnv repeated("qr1start_" + std::to_string(iteration), 1);
        ExportJob once(repeated.cfg);
        std::atomic<int> ready{0};
        std::atomic<bool> go{false};
        std::vector<std::thread> callers;
        for (int n = 0; n < 8; ++n) callers.emplace_back([&] {
            ++ready;
            while (!go.load()) std::this_thread::yield();
            once.start();
        });
        while (ready.load() != 8) std::this_thread::yield();
        go.store(true);
        for (auto& caller : callers) caller.join();
        once.start();  // also while the first worker may still be joinable
        const auto result = once.wait();
        CHECK(result.terminal == S::Completed && result.history == kHappy);
        CHECK(repeated.terminals() == 1);
        once.start();  // completed jobs are not restarted
        CHECK(once.wait().history == kHappy);
    }
}

void testJobFailures() {
    {  // validation
        JobEnv env("val");
        env.cfg.settings.dpi = 0;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "validation" && (r.history == std::vector<S>{S::Validating, S::Failed}) && env.clean());
        CHECK(env.terminals() == 1);
    }
    {  // vector EPS is on hold: no job can start it
        JobEnv env("eps");
        env.cfg.settings.format = ExportFormat::VectorEps;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && hasIssue(r.issues, "format.on_hold") && env.clean() && env.backend->exported == 0);
    }
    {  // source missing
        JobEnv env("missing");
        fs::remove(u8(env.original));
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "source.SourceMissing" && (r.history == std::vector<S>{S::Validating, S::PreparingSource, S::Failed}) && env.clean());
    }
    {  // stale generation at acquisition
        JobEnv env("stale");
        env.gens.bump();
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "source.Stale" && env.clean());
    }
    {  // backend inspect failure
        JobEnv env("inspect");
        env.backend->failInspect = true;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "backend.inspect.failed" && env.clean());
    }
    {  // plan error (page range out of bounds) is reported with its issues
        JobEnv env("plan");
        env.cfg.settings.pages.kind = PageScopeKind::CustomRange; env.cfg.settings.pages.rangeText = "5";
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "plan.invalid" && hasIssue(r.issues, "scope.range_out_of_bounds") && env.clean());
    }
    {  // backend failure on the 2nd of 3 files: first staged file is cleaned, nothing published
        JobEnv env("fail2", 3, true);
        env.backend->failExportAt = 1;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "backend.render.failed" && env.clean() && r.cleanupComplete && env.backend->exported == 1);
        CHECK(r.history.back() == S::Failed && env.terminals() == 1);
    }
    {  // verification failure
        JobEnv env("verify", 2, true);
        env.backend->failVerifyAt = 1;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "verify.failed" && env.clean() && (r.history.back() == S::Failed));
        CHECK(std::find(r.history.begin(), r.history.end(), S::Publishing) == r.history.end());
    }
    {  // source tampered with while exporting: caught at verification
        JobEnv env("tamper");
        env.backend->tamperSnapshot = true;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "verify.source_changed" && env.clean());
    }
    {  // backend throws
        JobEnv env("throw");
        env.backend->throwInExport = true;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "internal.exception" && env.clean() && env.terminals() == 1);
    }
    {  // existing destination file is protected end to end
        JobEnv env("exists", 1);
        writeAll(join(env.sb.dest, "out.tif"), "PRECIOUS");
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "tx.exists" && readAll(join(env.sb.dest, "out.tif")) == "PRECIOUS");
        CHECK((entries(env.sb.dest) == std::vector<std::string>{"out.tif"}) && entries(env.sb.tmp).empty());
    }
    {  // output may not be the source itself
        JobEnv env("selfsrc", 1);
        env.cfg.settings.destination = {env.sb.src, "in"};  // writes in.tif next to in.pdf: allowed, different name
        ExportJob job(env.cfg);
        CHECK(job.run().terminal == S::Completed);
        JobEnv env2("selfsrc2", 1);
        env2.cfg.settings.source.path = join(env2.sb.dest, "out.tif");  // the original IS the planned output
        writeAll(env2.cfg.settings.source.path, "x");
        ExportJob job2(env2.cfg);
        ExportResult r2 = job2.run();
        CHECK(r2.terminal == S::Failed && hasIssue(r2.issues, "dest.overwrites_source") && readAll(env2.cfg.settings.source.path) == "x");
    }
    {  // simulated disk-full: destination volume too small
        JobEnv env("disk", 1);
        auto hook = std::make_shared<HookOps>(makeWinFileOps());
        hook->useFreeOverride = true; hook->freeOverride = 1000;
        env.cfg.fileOps = hook;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "tx.disk_space" && env.clean() && env.backend->exported == 0);
    }
}

void testJobCancellation() {
    // cancel requested at entry of every state
    for (S st : {S::Validating, S::PreparingSource, S::Planning, S::Exporting, S::Verifying, S::Publishing}) {
        JobEnv env(std::string("cancel_") + toString(st), 2, true);
        const std::string origHash = sha(env.original);
        ExportJob* jp = nullptr;
        auto prev = env.cfg.onProgress;
        env.cfg.onProgress = [&, prev](const ExportProgress& p) { prev(p); if (p.state == st && jp) jp->cancel(); };
        ExportJob job(env.cfg);
        jp = &job;
        ExportResult r = job.run();
        CHECK_MSG(r.terminal == S::Cancelled, std::string("state ") + toString(st) + ": " + toString(r.terminal) + " " + r.error.message);
        CHECK_MSG(env.clean() && r.cleanupComplete && r.published.empty(), std::string("cleanup after cancel in ") + toString(st));
        CHECK(env.terminals() == 1 && env.lastEventIsTerminal() && r.history.back() == S::Cancelled);
        CHECK(std::count(r.history.begin(), r.history.end(), S::Cancelled) == 1 && std::count(r.history.begin(), r.history.end(), S::Completed) == 0);
        CHECK(sha(env.original) == origHash);
        // states after the cancelled one were never entered (except Publishing, where the transaction itself observes the token)
        auto it = std::find(r.history.begin(), r.history.end(), st);
        CHECK(it != r.history.end() && (st == S::Publishing || (it + 2 == r.history.end())));
    }
    {  // cancel before the job starts
        JobEnv env("precancel", 1);
        ExportJob job(env.cfg);
        job.cancel();
        ExportResult r = job.run();
        CHECK(r.terminal == S::Cancelled && (r.history == std::vector<S>{S::Validating, S::Cancelled}) && env.clean());
    }
    {  // cancel from another thread while the backend is working
        JobEnv env("midexport", 2, true);
        env.backend->blockUntilCancel = true;
        ExportJob job(env.cfg);
        job.start();
        while (!env.backend->inside) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        job.cancel();
        ExportResult r = job.wait();
        CHECK(r.terminal == S::Cancelled && env.clean() && env.terminals() == 1);
    }
    {  // backend reports cancellation during inspection
        JobEnv env("insp", 1);
        env.backend->cancelInInspect = true;
        ExportJob job(env.cfg);
        CHECK(job.run().terminal == S::Cancelled && env.clean());
    }
    {  // cancel after the commit point of publication: output stays, job is Completed (cancelTooLate)
        JobEnv env("late", 2, true);
        auto hook = std::make_shared<HookOps>(makeWinFileOps());
        ExportJob* jp = nullptr;
        hook->afterMove = [&](const std::string&, const std::string&, int n) { if (n == 2 && jp) jp->cancel(); };
        env.cfg.fileOps = hook;
        ExportJob job(env.cfg);
        jp = &job;
        ExportResult r = job.run();
        CHECK(r.terminal == S::Completed && r.cancelTooLate && r.published.size() == 2 && entries(env.sb.dest).size() == 2 && entries(env.sb.tmp).empty());
        CHECK(env.terminals() == 1);
    }
    {  // cancel between renames: everything rolls back
        JobEnv env("between", 3, true);
        auto hook = std::make_shared<HookOps>(makeWinFileOps());
        ExportJob* jp = nullptr;
        hook->afterMove = [&](const std::string&, const std::string&, int n) { if (n == 1 && jp) jp->cancel(); };
        env.cfg.fileOps = hook;
        ExportJob job(env.cfg);
        jp = &job;
        ExportResult r = job.run();
        CHECK(r.terminal == S::Cancelled && env.clean() && r.published.empty());
    }
    {  // injected rename failure during job publication: rollback, one terminal Failed
        JobEnv env("renamefail", 3, true);
        auto hook = std::make_shared<HookOps>(makeWinFileOps());
        hook->beforeMove = [](const std::string&, const std::string&, int n) { return n == 2 ? FsResult::fail(kErrAccessDenied, "injected") : FsResult::success(); };
        env.cfg.fileOps = hook;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && r.error.code == "tx.permission" && env.clean() && env.terminals() == 1);
    }
    {  // rollback failure surfaces leftovers and keeps the files (never deleted)
        JobEnv env("rbfail", 2, true);
        auto hook = std::make_shared<HookOps>(makeWinFileOps());
        hook->beforeMove = [](const std::string&, const std::string&, int n) { return n >= 2 ? FsResult::fail(kErrAccessDenied, "injected") : FsResult::success(); };
        env.cfg.fileOps = hook;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Failed && !r.leftovers.empty() && !r.cleanupComplete);
        CHECK(exists(join(env.sb.dest, "out_p001.tif")));
    }
}

void testJobIndependenceAndLifecycle() {
    {  // viewer changes during the job do not alter it: original deleted at Planning, generation bumped during export
        JobEnv env("viewer", 2, true);
        auto prev = env.cfg.onProgress;
        env.cfg.onProgress = [&, prev](const ExportProgress& p) { prev(p); if (p.state == S::Planning) fs::remove(u8(env.original)); };
        env.backend->onExport = [&](size_t) { env.gens.bump(); };
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK_MSG(r.terminal == S::Completed, r.error.message);
        CHECK(r.published.size() == 2 && entries(env.sb.tmp).empty());
        CHECK(r.plan.source.path != env.original && r.plan.source.generation == env.cfg.settings.source.generation);
    }
    {  // an accepted-preview request is bound to its revision
        JobEnv env("rev", 1);
        env.cfg.settings.source.kind = SourceKind::AcceptedAfterPreview;
        env.cfg.settings.source.previewRevision = 9;
        ExportJob job(env.cfg);
        ExportResult r = job.run();
        CHECK(r.terminal == S::Completed && r.plan.source.previewRevision == 9 && r.plan.source.kind == SourceKind::AcceptedAfterPreview);
        JobEnv env2("rev2", 1);
        env2.cfg.settings.source.kind = SourceKind::AcceptedAfterPreview;  // revision 0
        ExportJob j2(env2.cfg);
        CHECK(j2.run().terminal == S::Failed);
    }
    {  // detachCallbacks: nothing is delivered afterwards
        JobEnv env("detach", 2, true);
        env.backend->slowMs = 20;
        ExportJob job(env.cfg);
        job.start();
        while (!env.backend->inside) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        job.detachCallbacks();
        size_t before, after;
        { std::lock_guard<std::mutex> l(env.mu); before = env.events.size(); }
        ExportResult r = job.wait();
        { std::lock_guard<std::mutex> l(env.mu); after = env.events.size(); }
        CHECK(r.terminal == S::Completed && before == after);
        CHECK(env.terminals() == 0);  // the observer that detached never hears about the end
    }
    {  // destroying a running job cancels it and joins; no leaks
        JobEnv env("dtor", 1);
        env.backend->blockUntilCancel = true;
        {
            ExportJob job(env.cfg);
            job.start();
            while (!env.backend->inside) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(env.clean());
    }
    {  // a throwing observer cannot corrupt the job
        JobEnv env("observer", 1);
        env.cfg.onProgress = [](const ExportProgress&) { throw std::runtime_error("observer bug"); };
        ExportJob job(env.cfg);
        CHECK(job.run().terminal == S::Completed);
    }
    {  // several jobs in parallel into one destination with distinct names do not interfere
        Sandbox sb("par");
        std::vector<std::thread> th;
        std::atomic<int> completed{0};
        for (int i = 0; i < 4; ++i)
            th.emplace_back([&, i] {
                JobEnv env("p" + std::to_string(i), 1);  // own sandbox for sources/temp
                env.cfg.settings.destination = {sb.dest, "parallel_" + std::to_string(i)};
                ExportJob job(env.cfg);
                if (job.run().terminal == S::Completed) ++completed;
            });
        for (auto& t : th) t.join();
        CHECK(completed == 4 && entries(sb.dest).size() == 4);
    }
    {  // two jobs racing for the SAME output name: one completes, the other fails with tx.exists, nothing is overwritten
        Sandbox sb("same");
        std::atomic<int> completed{0}, collided{0};
        std::atomic<bool> go{false};
        std::vector<std::thread> th;
        for (int i = 0; i < 2; ++i)
            th.emplace_back([&, i] {
                JobEnv env("s" + std::to_string(i), 1);
                env.cfg.settings.destination = {sb.dest, "same"};
                env.backend->fileBytes = 100 + static_cast<std::uint64_t>(i);
                env.backend->onExport = [&](size_t) { while (!go.load()) std::this_thread::yield(); };
                ExportJob job(env.cfg);
                ExportResult r = job.run();
                if (r.terminal == S::Completed) ++completed;
                else if (r.error.code == "tx.exists") ++collided;
            });
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        go = true;
        for (auto& t : th) t.join();
        CHECK(completed == 1 && collided == 1 && (entries(sb.dest) == std::vector<std::string>{"same.tif"}));
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--race-child") return raceChild(argc, argv);
    testSha256();
    testSnapshot();
    testTransaction();
    testStaleSweep();
    testRaces();
    testJobHappyPath();
    testJobFailures();
    testJobCancellation();
    testJobIndependenceAndLifecycle();
    return finishTest("export_job_test");
}
