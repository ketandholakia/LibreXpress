// Phase 7.4: document-wide image inventory — aggregation, job and request session (Qt-free).
//
// Layers, built strictly on the approved Phase 7.1 model (ImageInspection.h) and the Phase 7.1
// cancellation foundation (Cancellation.h):
//
//   InventoryBuilder    aggregates finished per-page PageImageScan results into one
//                       ImageInventory: unique resources by key (first page that reports a key
//                       supplies it), every observation kept in paint order, per-page states and
//                       status owned by runPagedJob/finalizeInventory. Repeated scans never
//                       inflate anything: one builder per job, resources merged by key, counts
//                       always derived from observations (reuseCount()).
//   InventoryJobProgress  monotonic per-job progress (Stage F): pages in the requested scope,
//                       scanned/failed so far, the page being scanned, observed images. Cancelled
//                       jobs never report a complete status (runPagedJob owns that invariant).
//   runInventoryJob     the job itself (Stage D): runPagedJob over the requested pages on the
//                       CALLING thread; each page step runs the production scanner on the shared
//                       engine (the engine mutex serialises with rendering per page), stages the
//                       page through the builder, and never publishes a page that observed a
//                       cancellation request. Results are plain data; no MuPDF pointer escapes.
//   ImageInventorySession (Stage E): Qt-free request/acceptance boundary. A request id per scan
//                       plus the DocumentGeneration decide at accept() whether a delivered result
//                       is current; a finished old result can never replace a newer one, and a
//                       stale generation is rejected exactly once, at the acceptance boundary.
//
// Threading contract (verified against the Phase 7.4 JPX gate; see PHASE7_4_NOTES.md):
//   * The caller runs runInventoryJob on one worker thread per scan. Pages of one job are
//     sequential (page-granular cancellation; mid-page interruption is not possible without
//     fz_cookie and is documented as such).
//   * The engine shared with rendering is safe because every MuPDF entry point takes the engine
//     mutex, and every fz_context in the process shares one lock set (core/MupdfContext.h), which
//     serialises the MuPDF decoder/shaper sections that carry process-global state.
//   * The session object itself is used from one thread (the owner's, e.g. the UI thread); it
//     holds no lock because nothing else touches it.
//
// Test seam: pdffix::inventory_testing::setPageStepHook installs a callback invoked at the start
// of every page step of every job (compiled into pdffix_core, inert unless called — same policy as
// imgid::testing). Tests use it for deterministic cancellation points instead of sleeps.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Cancellation.h"
#include "ImageInspection.h"
#include "PdfSeparationEngine.h"

namespace pdffix {

// ---------------------------------------------------------------------------------------------
// Progress (Stage F)
// ---------------------------------------------------------------------------------------------
struct InventoryJobProgress {
    int total = 0;                     // pages in the requested scope
    int pagesStarted = 0;              // page steps begun (<= total)
    int pagesScanned = 0;              // steps completed and staged (Scanned)
    int pagesFailed = 0;               // steps that failed (job continues)
    int currentPage = -1;              // page inside a step right now, -1 otherwise
    int observations = 0;              // image paints staged so far
    int resources = 0;                 // unique resources staged so far
    int metadataCacheHits = 0;         // document metadata cache hits of the job so far
    int metadataCacheMisses = 0;       // ... and misses (distinct resources read)
    InventoryStatus status = InventoryStatus::NotStarted;  // set by runPagedJob at the end
    bool cancellationRequested = false;
};

// ---------------------------------------------------------------------------------------------
// Aggregation (Stage B/C)
// ---------------------------------------------------------------------------------------------
/**
 * Stages the results of one job. One builder per job. addPage stores every observation of the
 * page and merges the page's resources by key (first one wins; a later page never overwrites).
 * finish() stamps generation, requested pages, status and runs the model invariants
 * (validateInventory); any violation is returned in `validation` and never swallowed.
 */
class InventoryBuilder {
public:
    void begin(const std::vector<int>& pages, DocumentGeneration generation);

    /** Stages one completed page scan. Returns false (and stages nothing) when `scan` is not a
     *  page of this job's requested scope. Never throws. */
    bool addPage(const PageImageScan& scan);

    /** Counters of a page step that did NOT stage anything: started (every step) and failed.
     *  Keeps progress snapshots monotonic and consistent with the PagedJobReport. */
    void notePageStarted();
    void notePageFailed();

    ImageInventory finish(InventoryStatus status);

    /** model invariants of the staged inventory (empty = valid; populated by finish()). */
    const std::vector<std::string>& validation() const { return validation_; }

    /** Progress snapshot; monotonic within one builder. */
    InventoryJobProgress progress() const;

private:
    std::vector<int> pages_;
    DocumentGeneration generation_ = 0;
    ImageInventory staged_;
    std::vector<std::string> validation_;
    InventoryJobProgress progress_;
};

// ---------------------------------------------------------------------------------------------
// The job (Stage D)
// ---------------------------------------------------------------------------------------------
struct InventoryJobResult {
    std::uint64_t requestId = 0;
    DocumentGeneration generation = 0;
    InventoryStatus status = InventoryStatus::NotStarted;
    ImageInventory inventory;              // finalized by finalizeInventory(), validated
    std::vector<std::string> validation;   // model-invariant messages (empty = valid)
    InventoryJobProgress progress;         // final snapshot (status filled)
    std::vector<std::string> pageErrors;   // parallel to inventory.requestedPages; Failed pages only
    bool cancellationRequested = false;    // observed at any checkpoint or page end
};

/**
 * Runs the inventory over `pages` on the calling thread. Each page runs the production scanner
 * (options.imageDetail selects the mode; Metadata is the document-inventory default) under the
 * engine mutex; a page whose scan fails marks that page Failed and the job continues; a page that
 * observes a cancellation request is discarded and ends the job. `onProgress`, when set, is
 * called from this thread: once before the first page, after every page step, and once at the
 * end with the final status. Never throws; always returns a finalized result.
 */
InventoryJobResult runInventoryJob(PdfSeparationEngine& engine, const std::vector<int>& pages,
                                   const ScanOptions& options, DocumentGeneration generation,
                                   std::uint64_t requestId, const CancellationToken& token,
                                   const std::function<void(const InventoryJobProgress&)>& onProgress = {});

// ---------------------------------------------------------------------------------------------
// Request session (Stage E)
// ---------------------------------------------------------------------------------------------
/**
 * Owns the "which scan is current" decision. The owner (MainWindow) keeps one session, bumps its
 * GenerationCounter on open/close/reload/replace/preview swap, and calls beginRequest() for every
 * new scan; the worker delivers results to accept() (the acceptance boundary — the ONLY place a
 * result becomes the visible inventory).
 */
class ImageInventorySession {
public:
    explicit ImageInventorySession(const GenerationCounter& generation) : generation_(generation) {}

    /** Starts a new request: assigns a fresh request id and cancels the previous request's token.
     *  `pages` must be the exact scope (current page or the whole document). */
    std::uint64_t beginRequest(std::vector<int> pages);

    std::uint64_t currentRequest() const { return currentRequest_; }
    bool hasRequest() const { return currentRequest_ != 0; }
    /** The cancellation token of the current request (a default token when there is none). */
    CancellationToken token() const { return token_; }
    /** Cancels the current request (the running job observes it at its next checkpoint or page
     *  end; latency depends on the page MuPDF is processing — never promised instantaneous). */
    void requestCancel() { cancelSource_.requestCancel(); }

    /** True only while `requestId` names the current request (progress filters use this). */
    bool isCurrent(std::uint64_t requestId) const { return requestId == currentRequest_; }

    /**
     * The acceptance boundary. A result is accepted only when it names the current request AND
     * carries the current generation. Returns true and stores the result when accepted; a stale
     * result (older request or any generation change since it started) is dropped, never stored.
     * One accepted result per request; a duplicate delivery of the same request is rejected.
     */
    bool accept(InventoryJobResult&& result);

    /** The accepted inventory of the current document generation, if any. Discarded by
     *  invalidate() (the owner bumps the generation on document change). */
    const std::optional<InventoryJobResult>& lastAccepted() const { return accepted_; }

    /** Drops the accepted result without changing the generation (explicit reset, e.g. tests). */
    void reset() { accepted_.reset(); acceptedRequest_ = 0; }

private:
    const GenerationCounter& generation_;
    std::uint64_t currentRequest_ = 0;
    std::uint64_t acceptedRequest_ = 0;
    CancellationSource cancelSource_;
    CancellationToken token_;
    std::vector<int> pages_;
    std::optional<InventoryJobResult> accepted_;
};

// ---------------------------------------------------------------------------------------------
// Test seam (compiled into pdffix_core; inert unless a test installs it)
// ---------------------------------------------------------------------------------------------
namespace inventory_testing {
/** Called at the START of every page step: (jobRequestId, pageIndex). Return true to make the
 *  step fail (deterministic page-failure injection); false to continue normally. May block. */
using PageStepHook = std::function<bool(std::uint64_t, int)>;
void setPageStepHook(PageStepHook hook);
PageStepHook pageStepHook();
}  // namespace inventory_testing

}  // namespace pdffix
