// ExportOutputTransaction: new-file-only publication of export results (Phase 8.1 brief section 12).
//
// Design (builds on the Phase 8.0 file-safety spike, evidence file_safety_*.txt):
//   * Staging happens in an OWNED temporary directory created INSIDE the destination folder (same volume, so rename
//     never copies). It is created with an exclusive CreateDirectory and carries an owner marker (pid + process start
//     time + purpose). The transaction only ever deletes files it registered itself, never enumerates-and-wipes.
//   * Publication moves each staged file to its final name with MoveFileEx WITHOUT replace, so the OS itself
//     guarantees that an existing file (even one that appeared after planning, created by another process) is never
//     overwritten. A refused rename is a normal failure, not an overwrite.
//   * Multi-file publication is NOT atomic: files are renamed one by one. The COMMIT POINT is the success of the
//     last rename. Before it, any failure or cancellation rolls back by moving published files back into the temp
//     directory (only if the file at the final name is still the one we published: volume+index+size identity),
//     leaving foreign files untouched. After the commit point nothing published is ever deleted; late cancellation
//     is reported as Published.
//   * A crash between the first and last rename can leave a partial set; the remaining files stay in the owned temp
//     directory, which sweepStaleTempDirs() reports and removes later only when the owner process is gone.
//   * Disk-full and permission failures are surfaced as typed errors; the transaction itself never guesses.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "export/ExportFileOps.h"

namespace pdffix::pexport {

constexpr const char* kTempDirPrefix = ".librexpress-export-";
constexpr const char* kOwnerMarkerName = "owner.txt";

/** An exclusively-created directory with an owner marker; deletes only what it registered. */
class OwnedTempDir {
public:
    /** parent must exist. purpose is free text stored in the marker. */
    static std::unique_ptr<OwnedTempDir> create(IFileOps& ops, const std::string& parent, const std::string& purpose, FsResult* error);
    ~OwnedTempDir();
    OwnedTempDir(const OwnedTempDir&) = delete;
    OwnedTempDir& operator=(const OwnedTempDir&) = delete;

    const std::string& path() const { return path_; }
    std::string filePath(const std::string& name) const { return joinPath(path_, name); }
    /** Records that `name` (a plain file name inside the directory) belongs to us and may be deleted on dispose. */
    void registerFile(const std::string& name);
    void unregisterFile(const std::string& name);
    /** Deletes registered files and the marker, then the directory if empty. Idempotent. Returns false if something stayed. */
    bool dispose();
    const std::vector<std::string>& leftovers() const { return leftovers_; }

private:
    OwnedTempDir(IFileOps& ops, std::string path) : ops_(ops), path_(std::move(path)) {}
    IFileOps& ops_;
    std::string path_;
    std::vector<std::string> files_;
    std::vector<std::string> leftovers_;
    bool disposed_ = false;
};

struct StaleSweepReport {
    std::vector<std::string> removed;   // temp dirs removed
    std::vector<std::string> kept;      // temp dirs left (owner alive, unreadable marker, or foreign content)
};
/** Removes temp dirs whose owner process is gone. Never touches directories without a valid marker or with foreign content. */
StaleSweepReport sweepStaleTempDirs(IFileOps& ops, const std::string& parent);

enum class TxState { Open, Committed, RolledBack, Failed };

enum class PublishStatus {
    Published,                 // all files published; commit point reached
    RolledBack,                // a failure before the commit point; destination exactly as before
    RollbackIncomplete,        // failure and some files could not be moved back; see leftovers
    CancelledRolledBack,       // cancellation before the commit point; destination exactly as before
    CancelledRollbackIncomplete
};

struct TxError {
    std::string code;     // "tx.*"
    std::string message;
    unsigned long win32 = 0;
};

struct PublishOutcome {
    PublishStatus status = PublishStatus::RolledBack;
    TxError error;
    std::vector<std::string> published;  // final paths; non-empty only for Published
    std::vector<std::string> leftovers;  // paths that could not be rolled back (published files still at final name)
    bool committed() const { return status == PublishStatus::Published; }
};

class OutputTransaction {
public:
    struct Options {
        std::string destinationFolder;
        std::string sourcePath;   // optional: no output may resolve to this path
        std::string purpose = "export";
    };
    static std::unique_ptr<OutputTransaction> begin(std::shared_ptr<IFileOps> ops, const Options& o, TxError* error);
    ~OutputTransaction();  // rolls back an uncommitted transaction and removes the temp dir

    /** Reserves the temp path where the writer must produce `finalName`. Nothing is created. */
    bool stage(const std::string& finalName, std::string* tempPath, TxError* error);
    /** The writer finished `finalName`; verifies the staged file exists, is non-empty and (if given) has the expected size. */
    bool markWritten(const std::string& finalName, std::uint64_t expectedBytes, TxError* error);
    /** Fails with tx.disk_space if the destination volume has less than required + 16 MiB free. */
    bool checkFreeSpace(std::uint64_t requiredBytes, TxError* error);

    /** Publishes every staged file or none (subject to the commit-point semantics above). Cancellation is polled before each rename. */
    PublishOutcome commit(const CancellationToken& token);
    /** Pre-commit: discards staged files and the temp dir. Post-commit: only removes the (empty) temp dir; published files stay. */
    void abort();

    /** Temp path of a staged file ('' if unknown). */
    std::string stagedPath(const std::string& finalName) const {
        for (const auto& it : items_) if (it.finalName == finalName) return it.tempPath;
        return {};
    }
    TxState state() const { return state_; }
    /** Files/dirs of ours that could not be removed (valid after abort()/commit()). */
    const std::vector<std::string>& tempLeftovers() const { return temp_->leftovers(); }
    const std::string& tempDir() const { return temp_->path(); }
    const std::string& destinationFolder() const { return opt_.destinationFolder; }

private:
    OutputTransaction() = default;
    struct Item {
        std::string finalName, finalPath, tempName, tempPath;
        bool written = false;
        std::uint64_t expectedBytes = 0;
        bool published = false;
        FileStat publishedId;
    };
    bool rollback(std::vector<std::string>* leftovers);

    std::shared_ptr<IFileOps> ops_;
    Options opt_;
    std::unique_ptr<OwnedTempDir> temp_;
    std::vector<Item> items_;
    TxState state_ = TxState::Open;
};

/** True if `name` is a safe single file name component (no separators, not reserved, no trailing dot/space). */
bool isSafeFinalName(const std::string& name);

}  // namespace pdffix::pexport
