// ExportSource: immutable source snapshot (Phase 8.1 brief section 11).
//
// An export job never reads the viewer's file directly. acquireSnapshot() copies the chosen PDF (the original, or the
// accepted After/Live Preview PDF at a stated revision) into a directory OWNED by the snapshot, hashing while copying,
// and returns an object whose lifetime is independent of MainWindow, previewEngine and previewDir. Deleting or
// replacing the original afterwards does not affect the snapshot. The original is opened read-only (shared) and never
// modified. Source changes DURING acquisition are detected (size/mtime before vs after, plus optional expected hash)
// and reported; a generation check before and after the copy reports stale requests.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "export/ExportFileOps.h"
#include "export/ExportOutputTransaction.h"
#include "export/ExportTypes.h"

namespace pdffix::pexport {

enum class SnapshotStatus {
    Ok,
    SourceMissing,
    SourceChanged,      // size or mtime differ before/after the copy
    ChecksumMismatch,   // expectedSha256 given and different
    Stale,              // generation no longer current
    Cancelled,
    IoError
};
const char* toString(SnapshotStatus);

class SourceSnapshot {
public:
    const SourceIdentity& identity() const { return id_; }
    const std::string& path() const { return id_.path; }
    /** Re-hashes the snapshot file; false if it was modified or removed since acquisition. */
    bool verify(const CancellationToken& token, std::string* error) const;
    /** Cheap: the generation the snapshot was made for is still the viewer's current one. */
    bool isCurrent(const GenerationCounter& counter) const { return isCurrentGeneration(counter, id_.generation); }
    /** Removes the snapshot copy and its directory now; returns false (and lists what stayed) if removal failed. */
    bool release(std::vector<std::string>* leftovers);
    ~SourceSnapshot();

private:
    friend SnapshotStatus acquireSnapshot(std::shared_ptr<IFileOps>, const SourceRef&, const std::string&, const GenerationCounter*,
                                          const CancellationToken&, std::unique_ptr<SourceSnapshot>*, std::string*);
    SourceSnapshot() = default;
    static bool isCurrentGeneration(const GenerationCounter& c, DocumentGeneration g) { return c.current() == g; }
    std::shared_ptr<IFileOps> ops_;
    std::unique_ptr<OwnedTempDir> dir_;
    SourceIdentity id_;
};

/**
 * tempRoot: existing folder in which the snapshot directory is created (job-owned; removed with the snapshot).
 * generations: optional; when given, a request whose ref.generation is not current is Stale (checked before and after).
 */
SnapshotStatus acquireSnapshot(std::shared_ptr<IFileOps> ops, const SourceRef& ref, const std::string& tempRoot,
                               const GenerationCounter* generations, const CancellationToken& token,
                               std::unique_ptr<SourceSnapshot>* out, std::string* error);

}  // namespace pdffix::pexport
