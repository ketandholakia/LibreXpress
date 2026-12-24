// ExportJob: backend-neutral export state machine (Phase 8.1 brief section 13).
//
// Ownership: the job owns the source snapshot, the output transaction and its temp directories for exactly as long as
// it runs; all are released before the terminal state is reported, so when a terminal result is visible nothing the
// job created is left behind (except a failed-rollback temp directory, reported in ExportResult::leftovers).
//
// Threading: run() executes on the calling thread; start()/wait() run it on an owned std::thread. cancel() may be
// called from any thread at any time (before start, during any state, after the end) and only sets the shared
// CancellationSource flag; the job observes it at checkpoints (before every state, between files, inside the backend,
// before every rename). MuPDF's fz_cookie is never written from another thread: cancellation is token-based only.
//
// Terminal outcomes (exactly one per job): Completed, Cancelled, Failed. A cancel requested after the publication
// commit point cannot undo published output; the job then ends Completed with cancelTooLate = true.
//
// Callbacks: progress callbacks run on the job thread and are serialised by a recursive mutex; detachCallbacks()
// blocks until any running callback returned and guarantees none runs afterwards (no stale callbacks into a destroyed UI).
#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "export/ExportInterfaces.h"
#include "export/ExportOutputTransaction.h"
#include "export/ExportProgress.h"
#include "export/ExportSource.h"

namespace pdffix::pexport {

struct ExportJobConfig {
    ExportSettings settings;
    std::shared_ptr<IFileOps> fileOps;           // default: makeWinFileOps()
    std::shared_ptr<IExportBackend> backend;     // required
    std::string tempRoot;                        // folder for the source snapshot directory (required, must exist)
    const GenerationCounter* generations = nullptr;  // optional staleness check, only at snapshot acquisition
    ProgressCallback onProgress;
    std::uint64_t jobId = 0;
};

struct ExportError {
    std::string code;     // "validation", "source.*", "plan.invalid", "backend.<code>", "verify.failed", "tx.*", "internal.exception"
    std::string message;
};

struct ExportResult {
    ExportState terminal = ExportState::Pending;       // Completed / Cancelled / Failed
    ExportError error;                                 // for Failed (and a note for Cancelled)
    std::vector<ExportIssue> issues;                   // validation/plan issues
    std::vector<std::string> published;                // final file paths (Completed only)
    std::vector<std::string> leftovers;                // rollback-incomplete files, or temp dir that could not be removed
    bool cancelTooLate = false;                        // cancel requested after the commit point
    bool cleanupComplete = true;                       // snapshot + temp dir fully removed
    std::vector<ExportState> history;                  // every state entered, in order, ending with the terminal state
    DocumentGeneration generation = 0;
    ExportPlan plan;                                   // available once Planning succeeded
};

class ExportJob {
public:
    explicit ExportJob(ExportJobConfig config);
    ~ExportJob();  // cancels and joins if still running
    ExportJob(const ExportJob&) = delete;
    ExportJob& operator=(const ExportJob&) = delete;

    /** Synchronous; callable once. Never throws. */
    ExportResult run();
    /** Asynchronous; callable once. wait() returns the same result as run() would have. */
    void start();
    ExportResult wait();

    void cancel() noexcept { cancelSource_.requestCancel(); }
    ExportState state() const;
    bool finished() const { return finished_.load(std::memory_order_acquire); }

    /** After return no progress callback is running and none will run again. */
    void detachCallbacks();

private:
    void enter(ExportState s, const std::string& message = {}, int fileIndex = 0, int fileCount = 0, std::uint64_t done = 0, std::uint64_t total = 0);
    void emitProgress(ExportState s, const std::string& message, int fileIndex, int fileCount, std::uint64_t done, std::uint64_t total);
    ExportResult execute();
    ExportResult runClaimed();

    ExportJobConfig cfg_;
    CancellationSource cancelSource_;
    mutable std::mutex mu_;
    ExportState state_ = ExportState::Pending;
    std::vector<ExportState> history_;
    std::atomic<bool> finished_{false};
    std::atomic<bool> started_{false};
    std::recursive_mutex cbMu_;
    bool callbacksEnabled_ = true;
    std::thread thread_;
    std::mutex threadMu_;  // serializes creation/join; never acquired by the worker
    ExportResult result_;
};

}  // namespace pdffix::pexport
