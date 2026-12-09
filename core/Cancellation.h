// Cancellation: Qt-free cancellation and staleness foundation for document-wide jobs (Phase 7.1).
//
// Scope of 7.1: the primitives and a bounded page-job runner, tested against real multi-page
// scans in image_inspection_test. Production integration (image inventory job, MainWindow,
// worker threads, UI) is Phase 7.4; see docs/prepress/PHASE7_1_NOTES.md section "Cancellation".
//
// Rules this file encodes
//   * Cancellation is cooperative and observed only at checkpoints: before every page, and wherever a
//     page step polls the token itself. Nothing is interrupted asynchronously, so MuPDF state is never
//     left half-updated by cancellation.
//   * The runner never touches the document. It calls the caller's step; the step does the (read-only)
//     scan. Cancellation therefore cannot mutate the PDF or the rendering state.
//   * Results are reported per page with an explicit state; a cancelled or failed job can never be
//     reported as complete (InventoryStatus, finalizeInventory()).
//   * Cleanup runs exactly once on every path (completion, cancellation, failure, exception).
//   * Every job is stamped with the DocumentGeneration it ran against; a result whose generation is no
//     longer current must be discarded by the receiver (isCurrent()).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ImageInspection.h"  // PageScanState, InventoryStatus, ImageInventory

namespace pdffix {

class CancellationToken;

/** Owner side: the UI/controller keeps the source and calls requestCancel(). Thread-safe. */
class CancellationSource {
public:
    CancellationSource();
    void requestCancel() noexcept;
    bool isCancellationRequested() const noexcept;
    CancellationToken token() const;

private:
    std::shared_ptr<std::atomic<bool>> flag_;
};

/** Job side: cheap to copy, thread-safe to poll. A default token can never be cancelled. */
class CancellationToken {
public:
    CancellationToken() = default;
    bool isCancellationRequested() const noexcept { return flag_ && flag_->load(std::memory_order_acquire); }
    bool canBeCancelled() const noexcept { return static_cast<bool>(flag_); }

private:
    friend class CancellationSource;
    explicit CancellationToken(std::shared_ptr<const std::atomic<bool>> f) : flag_(std::move(f)) {}
    std::shared_ptr<const std::atomic<bool>> flag_;
};

/** Monotonic document generation (plan amendment 7). Bumped on open/close/reload/replace/preview swap. */
using DocumentGeneration = std::uint64_t;

class GenerationCounter {
public:
    DocumentGeneration current() const noexcept { return value_.load(std::memory_order_acquire); }
    /** Returns the new generation. Every outstanding job result becomes stale. */
    DocumentGeneration bump() noexcept { return value_.fetch_add(1, std::memory_order_acq_rel) + 1; }

private:
    std::atomic<DocumentGeneration> value_{1};
};

inline bool isCurrent(const GenerationCounter& counter, DocumentGeneration resultGeneration) {
    return resultGeneration == counter.current();
}

/** What one page step reports. */
enum class PageStepResult {
    Completed,  // page fully processed; its staged data may be kept
    Failed,     // page could not be processed; error filled; job continues
    Cancelled,  // the step observed cancellation mid-page; its staged data must be discarded
};

struct PagedJobReport {
    DocumentGeneration generation = 0;
    std::vector<int> requestedPages;
    std::vector<PageScanState> pageStates;  // parallel to requestedPages
    std::vector<std::string> pageErrors;    // parallel; empty unless Failed
    InventoryStatus status = InventoryStatus::NotStarted;
    int pagesStarted = 0;
    int checkpoints = 0;         // checkpoints evaluated by the runner (one before each page)
    bool cleanupRan = false;
    bool cleanupThrew = false;
};

using PageStep = std::function<PageStepResult(int pageIndex, const CancellationToken& token, std::string* error)>;
using JobCleanup = std::function<void()>;

/**
 * Runs `step` for each page in order on the calling thread.
 *   - checkpoint before every page: once cancellation is observed, no further step is started and
 *     the remaining pages stay NotScanned;
 *   - a step returning Cancelled marks its own page Cancelled and ends the job;
 *   - a step returning Failed, or throwing, marks the page Failed and the job continues;
 *   - `cleanup` (may be empty) runs exactly once, last, on every path; an exception from it is caught
 *     and recorded.
 * Status: Cancelled if any page is NotScanned/Cancelled; else CompleteWithFailures if any Failed; else Complete.
 * Never throws.
 */
PagedJobReport runPagedJob(const std::vector<int>& pages, const CancellationToken& token,
                           DocumentGeneration generation, const PageStep& step, const JobCleanup& cleanup = {});

/**
 * Copies the report's page states, status and generation into `staged` and removes every observation
 * from a page that is not Scanned (and resources no remaining observation refers to), so a partial
 * result can never carry data from an interrupted page. The result passes validateInventory()
 * whenever the staged observations were themselves valid.
 */
void finalizeInventory(ImageInventory* staged, const PagedJobReport& report);

}  // namespace pdffix
