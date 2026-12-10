#include "export/ExportSource.h"

namespace pdffix::pexport {

const char* toString(SnapshotStatus s) {
    switch (s) {
        case SnapshotStatus::Ok: return "Ok";
        case SnapshotStatus::SourceMissing: return "SourceMissing";
        case SnapshotStatus::SourceChanged: return "SourceChanged";
        case SnapshotStatus::ChecksumMismatch: return "ChecksumMismatch";
        case SnapshotStatus::Stale: return "Stale";
        case SnapshotStatus::Cancelled: return "Cancelled";
        case SnapshotStatus::IoError: return "IoError";
    }
    return "?";
}

SourceSnapshot::~SourceSnapshot() = default;  // OwnedTempDir removes the snapshot copy and its directory

bool SourceSnapshot::release(std::vector<std::string>* leftovers) {
    if (!dir_) return true;
    bool ok = dir_->dispose();
    if (!ok && leftovers) for (auto& l : dir_->leftovers()) leftovers->push_back(l);
    return ok;
}

bool SourceSnapshot::verify(const CancellationToken& token, std::string* error) const {
    std::string h;
    std::uint64_t n = 0;
    FsResult r = ops_->hashFile(id_.path, token, &h, &n);
    if (!r.ok) { if (error) *error = "snapshot unreadable: " + r.message; return false; }
    if (n != id_.sizeBytes || h != id_.sha256) { if (error) *error = "snapshot content changed"; return false; }
    return true;
}

SnapshotStatus acquireSnapshot(std::shared_ptr<IFileOps> ops, const SourceRef& ref, const std::string& tempRoot, const GenerationCounter* gens,
                               const CancellationToken& token, std::unique_ptr<SourceSnapshot>* out, std::string* error) {
    auto fail = [&](SnapshotStatus s, const std::string& m) { if (error) *error = m; return s; };
    out->reset();
    if (gens && gens->current() != ref.generation) return fail(SnapshotStatus::Stale, "The document changed before the export started (generation mismatch).");
    if (token.isCancellationRequested()) return fail(SnapshotStatus::Cancelled, "cancelled");

    FileStat before;
    FsResult r = ops->stat(ref.path, &before);
    if (!r.ok || before.isDirectory) return fail(SnapshotStatus::SourceMissing, "The source PDF is not available: " + ref.path);

    FsResult te;
    auto dir = OwnedTempDir::create(*ops, tempRoot, "source snapshot", &te);
    if (!dir) return fail(SnapshotStatus::IoError, "Could not create the snapshot directory: " + te.message);
    dir->registerFile("source.pdf");
    const std::string dst = dir->filePath("source.pdf");

    CopyResult cr;
    r = ops->copyNewFileHashed(ref.path, dst, token, &cr);
    if (!r.ok) {
        if (r.code == kErrCancelled) return fail(SnapshotStatus::Cancelled, "cancelled");
        if (r.code == kErrFileNotFound) return fail(SnapshotStatus::SourceMissing, "The source PDF disappeared: " + ref.path);
        return fail(SnapshotStatus::IoError, "Copy failed: " + r.message);
    }
    FileStat after;
    r = ops->stat(ref.path, &after);
    if (!r.ok) return fail(SnapshotStatus::SourceChanged, "The source PDF disappeared during the snapshot.");
    if (after.size != before.size || after.mtime100ns != before.mtime100ns || cr.bytes != before.size)
        return fail(SnapshotStatus::SourceChanged, "The source PDF changed while it was being snapshotted.");
    if (!ref.expectedSha256.empty() && ref.expectedSha256 != cr.sha256)
        return fail(SnapshotStatus::ChecksumMismatch, "The source PDF does not match the expected checksum.");
    if (gens && gens->current() != ref.generation) return fail(SnapshotStatus::Stale, "The document changed while the snapshot was taken.");

    std::unique_ptr<SourceSnapshot> snap(new SourceSnapshot());
    snap->ops_ = std::move(ops);
    snap->dir_ = std::move(dir);
    snap->id_.kind = ref.kind;
    snap->id_.path = dst;
    snap->id_.sizeBytes = cr.bytes;
    snap->id_.sha256 = cr.sha256;
    snap->id_.generation = ref.generation;
    snap->id_.previewRevision = ref.previewRevision;
    *out = std::move(snap);
    return SnapshotStatus::Ok;
}

}  // namespace pdffix::pexport
