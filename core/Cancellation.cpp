#include "Cancellation.h"

#include <algorithm>
#include <set>

namespace pdffix {

CancellationSource::CancellationSource() : flag_(std::make_shared<std::atomic<bool>>(false)) {}

void CancellationSource::requestCancel() noexcept { flag_->store(true, std::memory_order_release); }

bool CancellationSource::isCancellationRequested() const noexcept { return flag_->load(std::memory_order_acquire); }

CancellationToken CancellationSource::token() const {
    return CancellationToken(std::shared_ptr<const std::atomic<bool>>(flag_));
}

namespace {

/** Runs the cleanup exactly once, even if the job body leaves early. */
class CleanupGuard {
public:
    CleanupGuard(const JobCleanup& fn, PagedJobReport* report) : fn_(fn), report_(report) {}
    ~CleanupGuard() { run(); }
    void run() noexcept {
        if (done_) return;
        done_ = true;
        if (fn_) {
            try {
                fn_();
            } catch (...) {
                report_->cleanupThrew = true;
            }
        }
        report_->cleanupRan = true;
    }

private:
    const JobCleanup& fn_;
    PagedJobReport* report_;
    bool done_ = false;
};

}  // namespace

PagedJobReport runPagedJob(const std::vector<int>& pages, const CancellationToken& token,
                           DocumentGeneration generation, const PageStep& step, const JobCleanup& cleanup) {
    PagedJobReport r;
    r.generation = generation;
    try {
        r.requestedPages = pages;
        r.pageStates.assign(pages.size(), PageScanState::NotScanned);
        r.pageErrors.assign(pages.size(), std::string());
    } catch (...) {
        r.requestedPages.clear();
        r.pageStates.clear();
        r.pageErrors.clear();
    }
    CleanupGuard guard(cleanup, &r);
    bool stopped = false;
    for (size_t i = 0; i < r.requestedPages.size() && !stopped; ++i) {
        ++r.checkpoints;
        if (token.isCancellationRequested()) break;  // checkpoint: remaining pages stay NotScanned
        ++r.pagesStarted;
        PageStepResult res = PageStepResult::Failed;
        std::string err;
        try {
            res = step ? step(r.requestedPages[i], token, &err) : PageStepResult::Failed;
            if (!step) err = "no page step";
        } catch (const std::exception& e) {
            res = PageStepResult::Failed;
            err = std::string("exception: ") + e.what();
        } catch (...) {
            res = PageStepResult::Failed;
            err = "unknown exception";
        }
        switch (res) {
            case PageStepResult::Completed: r.pageStates[i] = PageScanState::Scanned; break;
            case PageStepResult::Failed:
                r.pageStates[i] = PageScanState::Failed;
                try { r.pageErrors[i] = err.empty() ? std::string("failed") : err; } catch (...) {}
                break;
            case PageStepResult::Cancelled:
                r.pageStates[i] = PageScanState::Cancelled;
                stopped = true;
                break;
        }
    }
    bool missing = false, failed = false;
    for (PageScanState s : r.pageStates) {
        missing = missing || s == PageScanState::NotScanned || s == PageScanState::Cancelled;
        failed = failed || s == PageScanState::Failed;
    }
    r.status = missing ? InventoryStatus::Cancelled
             : failed  ? InventoryStatus::CompleteWithFailures
                       : InventoryStatus::Complete;
    guard.run();
    return r;
}

void finalizeInventory(ImageInventory* staged, const PagedJobReport& report) {
    staged->generation = report.generation;
    staged->requestedPages = report.requestedPages;
    staged->pageStates = report.pageStates;
    staged->status = report.status;
    std::set<int> scanned;
    for (size_t i = 0; i < report.requestedPages.size() && i < report.pageStates.size(); ++i)
        if (report.pageStates[i] == PageScanState::Scanned) scanned.insert(report.requestedPages[i]);
    auto& obs = staged->observations;
    obs.erase(std::remove_if(obs.begin(), obs.end(), [&](const ImageObservation& o) { return !scanned.count(o.pageIndex); }),
              obs.end());
    std::set<std::string> used;
    for (const ImageObservation& o : obs)
        if (o.resourceKey) used.insert(*o.resourceKey);
    auto& res = staged->resources;
    res.erase(std::remove_if(res.begin(), res.end(), [&](const ImageResource& r) { return !used.count(r.key); }), res.end());
    if (report.status == InventoryStatus::NotStarted) {
        obs.clear();
        res.clear();
    }
}

}  // namespace pdffix
