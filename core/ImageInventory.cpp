// Phase 7.4 implementation. See ImageInventory.h for the layer contracts.
#include "ImageInventory.h"

#include <algorithm>
#include <mutex>
#include <unordered_set>

namespace pdffix {

// ---------------------------------------------------------------------------------------------
// Test seam (compiled into pdffix_core; inert unless a test installs it)
// ---------------------------------------------------------------------------------------------
namespace inventory_testing_impl {

std::mutex& hookMutex() {
    static std::mutex m;
    return m;
}
inventory_testing::PageStepHook& hook() {
    static inventory_testing::PageStepHook h;
    return h;
}

}  // namespace inventory_testing_impl

namespace inventory_testing {

void setPageStepHook(PageStepHook hook) {
    std::lock_guard<std::mutex> lock(inventory_testing_impl::hookMutex());
    inventory_testing_impl::hook() = std::move(hook);
}
PageStepHook pageStepHook() {
    std::lock_guard<std::mutex> lock(inventory_testing_impl::hookMutex());
    return inventory_testing_impl::hook();
}

}  // namespace inventory_testing

// ---------------------------------------------------------------------------------------------
// InventoryBuilder
// ---------------------------------------------------------------------------------------------
void InventoryBuilder::begin(const std::vector<int>& pages, DocumentGeneration generation) {
    pages_ = pages;
    generation_ = generation;
    staged_ = ImageInventory{};
    validation_.clear();
    progress_ = InventoryJobProgress{};
    progress_.total = static_cast<int>(pages.size());
    staged_.generation = generation;
    staged_.requestedPages = pages;
    staged_.pageStates.assign(pages_.size(), PageScanState::NotScanned);
    staged_.status = InventoryStatus::NotStarted;
}

bool InventoryBuilder::addPage(const PageImageScan& scan) {
    // The page must be part of this job's scope.
    const auto it = std::find(pages_.begin(), pages_.end(), scan.pageIndex);
    if (it == pages_.end()) return false;
    const size_t slot = static_cast<size_t>(it - pages_.begin());

    // Observations of the page (kept in the page's own paint order; jobs run pages in order).
    for (const ImageObservation& o : scan.observations) staged_.observations.push_back(o);
    progress_.observations += static_cast<int>(scan.observations.size());
    progress_.metadataCacheHits += scan.metadataDiagnostics.cacheHits;
    progress_.metadataCacheMisses += scan.metadataDiagnostics.cacheMisses;

    // Resources merged by key: the first page reporting a key supplies the ImageResource; later
    // pages never overwrite it. A page without a key (Option C, adapter fault, unattributed)
    // contributes no resource and no count. Cache diagnostics never become placement counts.
    std::unordered_set<std::string> known;
    known.reserve(staged_.resources.size());
    for (const ImageResource& r : staged_.resources) known.insert(r.key);
    for (const ImageResource& r : scan.resources) {
        if (r.key.empty()) continue;
        if (known.insert(r.key).second) {
            staged_.resources.push_back(r);
            ++progress_.resources;
        }
    }
    staged_.pageStates[slot] = PageScanState::Scanned;
    ++progress_.pagesScanned;
    return true;
}

void InventoryBuilder::notePageStarted() { ++progress_.pagesStarted; }
void InventoryBuilder::notePageFailed() { ++progress_.pagesFailed; }

ImageInventory InventoryBuilder::finish(InventoryStatus status) {
    staged_.status = status;
    progress_.status = status;
    validation_ = validateInventory(staged_);
    return staged_;
}

InventoryJobProgress InventoryBuilder::progress() const { return progress_; }

// ---------------------------------------------------------------------------------------------
// runInventoryJob
// ---------------------------------------------------------------------------------------------
InventoryJobResult runInventoryJob(PdfSeparationEngine& engine, const std::vector<int>& pages,
                                   const ScanOptions& options, DocumentGeneration generation,
                                   std::uint64_t requestId, const CancellationToken& token,
                                   const std::function<void(const InventoryJobProgress&)>& onProgress) {
    InventoryJobResult out;
    out.requestId = requestId;
    out.generation = generation;
    out.cancellationRequested = token.isCancellationRequested();

    InventoryBuilder builder;
    builder.begin(pages, generation);

    // Progress: at most two callbacks per page (before the step with the in-flight page, after
    // it with the updated counts) plus one at the start and one at the end — per-page
    // granularity, never per operator.
    auto emit = [&](int currentPage) {
        if (!onProgress) return;
        InventoryJobProgress p = builder.progress();
        p.currentPage = currentPage;
        p.cancellationRequested = token.isCancellationRequested();
        try {
            onProgress(p);
        } catch (...) {
            // A progress sink must never break the job (same policy as runPagedJob's cleanup).
        }
    };
    emit(-1);

    PageStep step = [&](int pageIndex, const CancellationToken& /*stepToken*/, std::string* error) -> PageStepResult {
        builder.notePageStarted();
        emit(pageIndex);  // in-flight page for the UI
        // Deterministic test seam (inert in production).
        bool injectedFailure = false;
        {
            inventory_testing::PageStepHook hook = inventory_testing::pageStepHook();
            if (hook) injectedFailure = hook(requestId, pageIndex);
        }
        if (injectedFailure) {
            builder.notePageFailed();
            if (error) *error = "injected page failure";
            return PageStepResult::Failed;
        }
        PageObjects pageObjects;
        PageImageScan scan;
        const bool ok = engine.scanObjects(pageIndex, options, &pageObjects, &scan, error);
        if (!ok) {
            builder.notePageFailed();
            return PageStepResult::Failed;
        }
        if (token.isCancellationRequested()) {
            // Observed at the end of the page: discard the page's staged data and end the job.
            // (The next checkpoint would have stopped us anyway; reporting the page Cancelled
            // keeps the report honest — its observations are NOT published.)
            return PageStepResult::Cancelled;
        }
        builder.addPage(scan);
        emit(-1);
        return PageStepResult::Completed;
    };

    const PagedJobReport report = runPagedJob(pages, token, generation, step, {});
    // finish() stamps status and staged data; finalizeInventory() then copies the REPORT's page
    // states (Failed/Cancelled pages are only known to the runner), drops any observation of a
    // page that did not complete and any resource left unreferenced, and stamps generation.
    out.inventory = builder.finish(report.status);
    finalizeInventory(&out.inventory, report);
    out.validation = validateInventory(out.inventory);
    out.progress = builder.progress();
    out.progress.cancellationRequested = token.isCancellationRequested();
    out.pageErrors = report.pageErrors;
    out.status = report.status;
    out.cancellationRequested = token.isCancellationRequested();
    emit(-1);
    return out;
}

// ---------------------------------------------------------------------------------------------
// ImageInventorySession
// ---------------------------------------------------------------------------------------------
std::uint64_t ImageInventorySession::beginRequest(std::vector<int> pages) {
    cancelSource_.requestCancel();       // ensure any prior request's token observes cancellation
    cancelSource_ = CancellationSource{};  // fresh flag for the new request
    token_ = cancelSource_.token();
    pages_ = std::move(pages);
    ++currentRequest_;  // 0 means "no request"; the first request is 1
    return currentRequest_;
}

bool ImageInventorySession::accept(InventoryJobResult&& result) {
    if (result.requestId == 0 || result.requestId != currentRequest_) return false;  // stale request
    if (!pdffix::isCurrent(generation_, result.generation)) return false;            // stale document
    if (result.requestId == acceptedRequest_) return false;                          // duplicate delivery
    acceptedRequest_ = result.requestId;
    accepted_ = std::move(result);
    return true;
}

}  // namespace pdffix
