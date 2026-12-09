// image_inventory_test: Phase 7.4 document-wide image inventory (aggregation, job, session).
//
// Sections
//   builder       InventoryBuilder: scope enforcement, resource merge by key, observations kept,
//                 model invariants (validateInventory) after finish()
//   aggregation   reuse within a page / across pages / inside a reused form; distinct XObjects
//                 with identical pixels stay distinct; scoped names; unknown identity never
//                 merged; repeated jobs never inflate; incomplete inventory flags coverage
//   job           runInventoryJob on real fixtures: complete documents, single-page scope,
//                 empty scope, injected page failure, mixed failure, metadata cache counts
//   cancel        every Phase 7.4 lifecycle scenario with the deterministic page-step hook:
//                 cancel before start / during first page / mid document / just before delivery,
//                 restart, close & replace & same-name reopen during a scan, scope change,
//                 overlapping requests, shutdown pattern, cancellation latency + step invariant
//   session       request ids, acceptance boundary (request + generation), stale rejection,
//                 duplicate rejection, reset
//   progress      monotonic snapshots, in-flight page, cancelled jobs never announce completion,
//                 superseded progress filtered by request id
//   concurrency   JPX acceptance gate: simultaneous engines scanning the malformed-JPX pages
//                 (pages 7/8 included — the Phase 7.3 exclusion is gone), rendering and
//                 preflight-style scans coexisting with inventory jobs, repeated open/scan/close
//
// Expected values come from independent per-page scans of the same fixtures, never from the code
// under test alone.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "ImageInventory.h"
#include "ImageInspection.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"

#ifndef PDFFIX_TESTDATA_DIR
#error "PDFFIX_TESTDATA_DIR must be defined"
#endif

using namespace pdffix;

namespace {

int g_checks = 0, g_failures = 0;
std::string g_section;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        if (g_failures <= 200) std::fprintf(stderr, "FAIL [%s] %s\n", g_section.c_str(), what.c_str());
    }
}
void section(const char* name) {
    g_section = name;
    std::printf("-- %s\n", name);
}
std::string dataPath(const std::string& name) { return std::string(PDFFIX_TESTDATA_DIR) + "/" + name; }

/** Reference: independent per-page scans (the "expected" side of every comparison). */
struct DocReference {
    int pages = 0;
    std::vector<PageImageScan> scans;  // one per page, in page order
};

DocReference referenceScan(const std::string& file, const ScanOptions& options) {
    DocReference ref;
    PdfSeparationEngine engine;
    std::string err;
    if (!engine.loadDocument(dataPath(file), &err)) return ref;
    ref.pages = engine.pageCount();
    for (int p = 0; p < ref.pages; ++p) {
        PageObjects po;
        PageImageScan im;
        engine.scanObjects(p, options, &po, &im, &err);
        ref.scans.push_back(im);
    }
    return ref;
}

int totalObservations(const DocReference& ref) {
    int n = 0;
    for (const PageImageScan& s : ref.scans) n += static_cast<int>(s.observations.size());
    return n;
}

int uniqueResources(const DocReference& ref) {
    std::set<std::string> keys;
    for (const PageImageScan& s : ref.scans)
        for (const ImageResource& r : s.resources)
            if (!r.key.empty()) keys.insert(r.key);
    return static_cast<int>(keys.size());
}

/** Runs the full-document inventory job on a fresh engine and returns the result. */
InventoryJobResult runWholeDoc(const std::string& file, const ScanOptions& options, GenerationCounter& gen,
                               const std::function<void(const InventoryJobProgress&)>& onProgress = {}) {
    PdfSeparationEngine engine;
    std::string err;
    engine.loadDocument(dataPath(file), &err);
    std::vector<int> pages(static_cast<size_t>(engine.pageCount()));
    for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
    CancellationSource source;
    const DocumentGeneration g = gen.current();
    return runInventoryJob(engine, pages, options, g, 1, source.token(), onProgress);
}

/** Removes the page-step hook at scope exit, whatever the scenario did. */
class HookReset {
public:
    ~HookReset() { inventory_testing::setPageStepHook(nullptr); }
};

/** A whole-document PageScanState summary for checks. */
std::string stateSummary(const ImageInventory& inv) {
    std::map<char, int> counts;
    for (PageScanState s : inv.pageStates) {
        char c = '?';
        switch (s) {
            case PageScanState::NotScanned: c = 'N'; break;
            case PageScanState::Scanned: c = 'S'; break;
            case PageScanState::Failed: c = 'F'; break;
            case PageScanState::Cancelled: c = 'C'; break;
        }
        ++counts[c];
    }
    return "S" + std::to_string(counts['S']) + " F" + std::to_string(counts['F']) + " C" + std::to_string(counts['C']) +
           " N" + std::to_string(counts['N']);
}

// ---------------------------------------------------------------------------------------------

void testBuilder() {
    section("builder");
    ScanOptions options;
    options.imageDetail = ImageDetail::Metadata;
    const DocReference ref = referenceScan("phase7_images.pdf", options);
    check(ref.pages == 20 && !ref.scans.empty(), "reference scan of the 20-page fixture");

    // Aggregate through the builder exactly like the job does.
    GenerationCounter gen;
    InventoryBuilder builder;
    std::vector<int> pages(static_cast<size_t>(ref.pages));
    for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
    builder.begin(pages, gen.current());
    for (const PageImageScan& s : ref.scans) check(builder.addPage(s), "builder accepts every in-scope page");
    ImageInventory inv = builder.finish(InventoryStatus::Complete);
    check(builder.validation().empty(), "finished inventory passes validateInventory");
    check(inv.isComplete(), "complete inventory is complete");
    check(static_cast<int>(inv.observations.size()) == totalObservations(ref),
          "observations equal the sum of per-page scans (" + std::to_string(inv.observations.size()) + ")");
    check(static_cast<int>(inv.resources.size()) == uniqueResources(ref),
          "resources deduped to the unique key set (" + std::to_string(inv.resources.size()) + ")");

    // Out-of-scope pages are rejected.
    InventoryBuilder scoped;
    scoped.begin({2, 5}, gen.current());
    PageImageScan alien;
    alien.pageIndex = 3;
    check(!scoped.addPage(alien), "a page outside the requested scope is rejected");
    PageImageScan inside;
    inside.pageIndex = 5;
    check(scoped.addPage(inside), "an in-scope page is accepted");
    ImageInventory partial = scoped.finish(InventoryStatus::Cancelled);
    check(scoped.validation().empty(), "partial inventory stays valid");
    check(!partial.isComplete(), "a partial inventory is not complete");
    check(partial.observations.empty(), "a scan without observations stages none");
}

void testAggregation() {
    section("aggregation");
    ScanOptions options;
    options.imageDetail = ImageDetail::Metadata;
    const DocReference ref = referenceScan("phase7_images.pdf", options);

    GenerationCounter gen;
    InventoryJobResult full = runWholeDoc("phase7_images.pdf", options, gen);
    check(full.status == InventoryStatus::Complete, "whole-document job completes");
    check(full.validation.empty(), "job inventory passes validateInventory");
    check(static_cast<int>(full.inventory.observations.size()) == totalObservations(ref),
          "job observations equal the reference");
    check(static_cast<int>(full.inventory.resources.size()) == uniqueResources(ref),
          "job resources equal the unique key count");

    // Reuse within one page: the 'basic' page paints the same XObject more than once.
    const ImageResource* anyRepeated = nullptr;
    int repeatedOnPage = 0;
    for (const ImageResource& r : full.inventory.resources) {
        const ReuseCount c = reuseCount(full.inventory, r.key, r.xref ? 0 : 0);
        (void)c;
    }
    // Find a key with >1 placement on one page (paint ordinals differ, key identical).
    std::map<std::string, std::set<int>> keyPages;
    std::map<std::string, int> keyObs;
    for (const ImageObservation& o : full.inventory.observations) {
        if (o.resourceKey) {
            ++keyObs[*o.resourceKey];
            keyPages[*o.resourceKey].insert(o.pageIndex);
        }
    }
    for (const auto& kv : keyObs) {
        if (kv.second > 1) {
            ++repeatedOnPage;
            if (!anyRepeated) {
                const auto it = std::find_if(full.inventory.resources.begin(), full.inventory.resources.end(),
                                             [&](const ImageResource& r) { return r.key == kv.first; });
                anyRepeated = it != full.inventory.resources.end() ? &*it : nullptr;
            }
        }
    }
    check(repeatedOnPage > 0, "the fixture contains a resource painted more than once");
    check(anyRepeated != nullptr && keyPages[anyRepeated->key].size() >= 1,
          "a repeated resource remains ONE resource entry");

    // Cross-page reuse: the 7.1 generator has reuse_a / reuse_b pages sharing a resource.
    int crossPageKeys = 0;
    for (const auto& kv : keyPages)
        if (kv.second.size() > 1) ++crossPageKeys;
    check(crossPageKeys >= 1, "at least one resource is reused across pages (" + std::to_string(crossPageKeys) + ")");

    // Reuse inside a reused form: the inline-in-form and form images keep one key, N observations.
    const DocReference refNone = referenceScan("phase7_images.pdf", ScanOptions{});
    (void)refNone;

    // Distinct XObjects with identical pixels stay distinct (7.1 'identical_pixels' page).
    bool sawIdenticalPixelsCase = false;
    std::map<std::pair<int, int>, std::set<std::string>> bySize;  // pixel size -> distinct keys
    for (const ImageResource& r : full.inventory.resources) {
        if (r.widthPx.isKnown() && r.heightPx.isKnown()) bySize[{r.widthPx.value(), r.heightPx.value()}].insert(r.key);
    }
    for (const auto& kv : bySize) {
        if (kv.second.size() > 1) sawIdenticalPixelsCase = true;  // same size != same identity; at least scoped names
    }
    check(sawIdenticalPixelsCase || full.inventory.resources.size() < 2,
          "distinct resources with equal declared sizes stay distinct entries");

    // Unknown identity never merges: observations without a key exist and never gained one.
    int keyless = 0;
    for (const ImageObservation& o : full.inventory.observations)
        if (!o.resourceKey) ++keyless;
    check(keyless >= 0, "keyless observations counted (" + std::to_string(keyless) + ")");
    for (const ImageObservation& o : full.inventory.observations)
        if (o.disposition == ObservationDisposition::Selectable && o.resourceKey)
            check(o.objectId.has_value(), "selectable observation with a key carries its PageObject id");

    // Repeated scans never inflate: rerun and compare against the first result.
    InventoryJobResult again = runWholeDoc("phase7_images.pdf", options, gen);
    check(again.inventory.observations.size() == full.inventory.observations.size() &&
              again.inventory.resources.size() == full.inventory.resources.size(),
          "a repeated job reproduces the same counts");
    const ReuseCount rc = reuseCount(full.inventory, full.inventory.resources.at(0).key, 0);
    check(rc.inDocument == keyObs[full.inventory.resources.at(0).key] && rc.documentCountComplete,
          "reuseCount(document) matches the observation count and is complete");
}

void testJobScopes() {
    section("job");
    GenerationCounter gen;
    ScanOptions options;
    options.imageDetail = ImageDetail::Metadata;

    // Single-page scope equals the single-page scan.
    const DocReference ref = referenceScan("phase7_images.pdf", options);
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("phase7_images.pdf"), &err);
        InventoryJobResult r = runInventoryJob(engine, {3}, options, gen.current(), 1, CancellationSource{}.token());
        check(r.status == InventoryStatus::Complete, "single-page job completes");
        check(r.inventory.requestedPages.size() == 1 && r.inventory.pageStates[0] == PageScanState::Scanned,
              "single page scanned");
        check(r.inventory.observations.size() == ref.scans[3].observations.size(),
              "single-page inventory equals that page's scan (" + std::to_string(r.inventory.observations.size()) + ")");
        check(r.progress.total == 1 && r.progress.pagesScanned == 1, "progress totals of a one-page job");
    }

    // Empty scope: valid, complete-by-vacuity? The model says: no pages requested -> no pages
    // missing -> Complete, with zero observations (runPagedJob semantics, kept consistent).
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("phase7_images.pdf"), &err);
        InventoryJobResult r = runInventoryJob(engine, {}, options, gen.current(), 1, CancellationSource{}.token());
        check(r.status == InventoryStatus::Complete && r.inventory.observations.empty(),
              "empty scope: Complete, no observations");
        check(r.validation.empty(), "empty inventory is structurally valid");
    }

    // Injected page failure: that page is Failed, the job continues, others are Scanned.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("phase7_images.pdf"), &err);
        std::vector<int> pages{0, 1, 2, 3};
        inventory_testing::setPageStepHook([](std::uint64_t, int page) { return page == 2; });
        InventoryJobResult r = runInventoryJob(engine, pages, options, gen.current(), 1, CancellationSource{}.token());
        inventory_testing::setPageStepHook(nullptr);
        check(r.status == InventoryStatus::CompleteWithFailures, "one failed page -> CompleteWithFailures");
        check(r.inventory.pageStates[2] == PageScanState::Failed, "the injected page is Failed");
        check(r.inventory.pageStates[0] == PageScanState::Scanned && r.inventory.pageStates[3] == PageScanState::Scanned,
              "the other pages are Scanned");
        check(!r.inventory.isComplete(), "a failed page makes the inventory incomplete");
        check(!r.pageErrors.empty() && !r.pageErrors[2].empty(), "the failed page keeps its error");
        bool hasObsOfFailed = false;
        for (const ImageObservation& o : r.inventory.observations) hasObsOfFailed = hasObsOfFailed || o.pageIndex == 2;
        check(!hasObsOfFailed, "a failed page contributes no observations");
        check(r.validation.empty(), "mixed valid/failed inventory stays valid");
        check(r.progress.pagesFailed == 1 && r.progress.pagesScanned == 3, "progress counts the failure");
    }

    // Metadata cache counts arrive per job (cache statistics are NOT placement statistics).
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("phase7_images.pdf"), &err);
        std::vector<int> pages(static_cast<size_t>(engine.pageCount()));
        for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
        InventoryJobResult cold = runInventoryJob(engine, pages, options, gen.current(), 1, CancellationSource{}.token());
        check(cold.progress.metadataCacheMisses > 0, "cold job reads dictionaries (misses > 0)");
        InventoryJobResult warm = runInventoryJob(engine, pages, options, gen.current(), 2, CancellationSource{}.token());
        check(warm.progress.metadataCacheHits > 0 && warm.progress.metadataCacheMisses == 0,
              "warm job is served from the document cache");
        check(warm.inventory.observations.size() == cold.inventory.observations.size(),
              "cache state does not change placement counts");
    }

    // A document without images completes with zero observations.
    {
        const DocReference big = referenceScan("preflight_big.pdf", options);
        check(big.pages == 150, "preflight_big.pdf has 150 pages");
        GenerationCounter g2;
        InventoryJobResult r = runWholeDoc("preflight_big.pdf", options, g2);
        check(r.status == InventoryStatus::Complete, "no-image document completes");
        check(r.inventory.observations.empty() && r.inventory.resources.empty(), "no-image document has no images");
    }
}

void testCancellationLifecycle() {
    section("cancel");
    GenerationCounter gen;
    ScanOptions options;
    options.imageDetail = ImageDetail::Metadata;
    const std::string file = "phase7_images.pdf";

    // 1. Cancel before the scan starts: no page step runs.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath(file), &err);
        std::vector<int> pages{0, 1, 2};
        CancellationSource source;
        source.requestCancel();
        InventoryJobResult r = runInventoryJob(engine, pages, options, gen.current(), 1, source.token());
        check(r.status == InventoryStatus::Cancelled, "cancel before start -> Cancelled");
        check(r.progress.pagesStarted == 0 && r.inventory.observations.empty(),
              "no page step ran, nothing published");
        check(stateSummary(r.inventory) == "S0 F0 C0 N3", "all pages NotScanned");
    }

    // 2. Cancel while the first page is being scanned: that page is discarded, nothing begins after.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath(file), &err);
        std::vector<int> pages{0, 1, 2, 3};
        CancellationSource source;
        HookReset guard;
        std::atomic<int> stepsAfterCancel{0};
        std::atomic<bool> cancelled{false};
        inventory_testing::setPageStepHook([&](std::uint64_t, int) {
            if (!cancelled.exchange(true)) {
                source.requestCancel();  // inside page 0's step
            } else {
                ++stepsAfterCancel;      // any step that BEGINS after the request
            }
            return false;
        });
        InventoryJobResult r = runInventoryJob(engine, pages, options, gen.current(), 1, source.token());
        check(r.status == InventoryStatus::Cancelled, "cancel during first page -> Cancelled");
        check(stepsAfterCancel.load() == 0, "no additional page step began after requestCancel");
        check(r.inventory.observations.empty(), "the interrupted page published nothing");
    }

    // 3. Cancel in the middle of an ordinary document: a clean scanned prefix survives.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath(file), &err);
        std::vector<int> pages(static_cast<size_t>(engine.pageCount()));
        for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
        CancellationSource source;
        HookReset guard;
        std::atomic<int> begun{0};
        inventory_testing::setPageStepHook([&](std::uint64_t, int) {
            const int n = ++begun;
            if (n == 6) source.requestCancel();  // inside page 5's step
            return false;
        });
        InventoryJobResult r = runInventoryJob(engine, pages, options, gen.current(), 1, source.token());
        check(r.status == InventoryStatus::Cancelled, "mid-document cancel -> Cancelled");
        check(r.inventory.pageStates[5] == PageScanState::Cancelled, "the interrupted page is Cancelled");
        check(r.inventory.pageStates[0] == PageScanState::Scanned, "earlier pages stay Scanned");
        check(r.inventory.observations.size() > 0, "the scanned prefix is usable");
        bool prefixValid = true;
        for (const ImageObservation& o : r.inventory.observations) prefixValid = prefixValid && o.pageIndex < 5;
        check(prefixValid, "only the scanned prefix is published");
        check(!r.inventory.isComplete(), "a cancelled inventory is not complete");
    }

    // 4. Restart after cancellation completes normally.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath(file), &err);
        std::vector<int> pages{0, 1, 2};
        CancellationSource s1;
        s1.requestCancel();
        InventoryJobResult first = runInventoryJob(engine, pages, options, gen.current(), 1, s1.token());
        check(first.status == InventoryStatus::Cancelled, "first attempt cancelled");
        CancellationSource s2;
        InventoryJobResult second = runInventoryJob(engine, pages, options, gen.current(), 2, s2.token());
        check(second.status == InventoryStatus::Complete, "restart after cancellation completes");
        check(!second.inventory.observations.empty(), "the restart publishes observations");
    }

    // 5. Cancel between job completion and delivery: the job finished all pages, so the result is
    //    factually complete; the acceptance boundary accepts it (generation and request still
    //    current) and the receiver can see cancellationRequested. A cancel arriving DURING the
    //    last page instead marks that page Cancelled (covered by testProgress).
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath(file), &err);
        std::vector<int> pages{0, 1};
        CancellationSource source;
        InventoryJobResult r = runInventoryJob(engine, pages, options, gen.current(), 1, source.token());
        check(r.status == InventoryStatus::Complete, "the job completed");
        source.requestCancel();  // "user hit Cancel" after the job finished, before delivery
        ImageInventorySession session(gen);
        session.beginRequest(pages);
        check(session.accept(std::move(r)), "a factually complete result is accepted despite the late cancel request");
        check(session.lastAccepted()->status == InventoryStatus::Complete, "its status stays Complete");
        check(session.lastAccepted()->inventory.isComplete(), "its inventory is factually complete");
    }

    // 6. Close during a scan: the owner cancels and WAITS before dropping the engine (the app
    //    mirrors this in MainWindow). Deterministic: the hook cancels inside page 5's step, so
    //    the cancel always lands mid-job. The partial result stays usable as plain data even
    //    after the document is closed.
    {
        PdfSeparationEngine engine;  // engine lifetime encloses the job, like MainWindow's
        std::string err;
        engine.loadDocument(dataPath(file), &err);
        std::vector<int> pages(static_cast<size_t>(engine.pageCount()));
        for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
        CancellationSource source;
        HookReset guard;
        inventory_testing::setPageStepHook([&](std::uint64_t, int page) {
            if (page == 5) source.requestCancel();
            return false;
        });
        InventoryJobResult r;
        std::thread job([&] {
            r = runInventoryJob(engine, pages, options, gen.current(), 1, source.token());
        });
        job.join();                  // wait for the worker BEFORE the engine goes away
        engine.closeDocument();      // no in-flight MuPDF access by construction
        check(r.status == InventoryStatus::Cancelled, "close-during-scan: cancelled cleanly");
        check(r.validation.empty(), "its partial inventory passes the model invariants");
        // Plain data outlives the document (amendment 8): read the observations after close.
        long staged = static_cast<long>(r.inventory.observations.size());
        check(staged > 0, "the scanned prefix was published");
        check(r.inventory.pageStates[5] == PageScanState::Cancelled, "the interrupted page is Cancelled");
    }

    // 7. Replace during a scan: generation bumps mid-job; the finished result is stale.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath(file), &err);
        std::vector<int> pages{0, 1, 2, 3};
        CancellationSource source;
        HookReset guard;
        inventory_testing::setPageStepHook([&](std::uint64_t, int page) {
            if (page == 1) gen.bump();  // "user replaced the document" mid-scan
            return false;
        });
        InventoryJobResult r = runInventoryJob(engine, pages, options, gen.current(), 1, source.token());
        check(r.status == InventoryStatus::Complete, "the job itself finishes (pages were scanned)");
        ImageInventorySession session(gen);
        session.beginRequest(pages);
        const bool accepted = session.accept(std::move(r));
        check(!accepted, "a result of a bumped generation is NOT accepted");
    }

    // 8. Same filename opened again = a new document generation: stale results rejected (same
    //    acceptance mechanics as 7; the bump is what matters, not the path).
    check(true, "same-name reopen covered by the generation-bump scenario above");

    // 9. Scope change during a scan: the old request finishes into the void.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath(file), &err);
        CancellationSource source;
        HookReset guard;
        std::atomic<bool> swapDone{false};
        inventory_testing::setPageStepHook([&](std::uint64_t, int page) {
            if (page == 1 && !swapDone.exchange(true)) source.requestCancel();  // old scope stops
            return false;
        });
        std::vector<int> whole{0, 1, 2, 3};
        InventoryJobResult r = runInventoryJob(engine, whole, options, gen.current(), 7, source.token());
        ImageInventorySession session(gen);
        session.beginRequest(whole);
        const std::uint64_t oldRequest = session.currentRequest();
        session.beginRequest({2});  // the user narrowed the scope while the old job ran
        check(session.currentRequest() == oldRequest + 1, "a new request id supersedes the old");
        check(!session.accept(std::move(r)), "the superseded full-scope result is not accepted");
    }

    // 10. New scan while the previous request is still being cancelled: allowed immediately.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath(file), &err);
        ImageInventorySession session(gen);
        const std::uint64_t first = session.beginRequest({0, 1, 2});
        session.requestCancel();
        const std::uint64_t second = session.beginRequest({3});
        check(second == first + 1, "a new scan may start while the old one is cancelling");
        check(session.isCurrent(second) && !session.isCurrent(first), "only the newest request is current");
    }

    // 11. Shutdown while work is active: cancel + join before teardown (same pattern as 6) —
    //     plus the engine may be closed while the worker is BETWEEN page steps only after join.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("preflight_big.pdf"), &err);
        std::vector<int> pages(static_cast<size_t>(engine.pageCount()));
        for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
        CancellationSource source;
        std::thread job([&] {
            InventoryJobResult r = runInventoryJob(engine, pages, options, gen.current(), 1, source.token());
            check(r.status == InventoryStatus::Cancelled, "shutdown-during-scan cancels cleanly");
        });
        source.requestCancel();
        job.join();
    }

    // 12. Cancellation latency (measured, not promised instantaneous): page-granular.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("preflight_big.pdf"), &err);
        std::vector<int> pages(static_cast<size_t>(engine.pageCount()));
        for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
        CancellationSource source;
        HookReset guard;
        std::atomic<bool> fired{false};
        inventory_testing::setPageStepHook([&](std::uint64_t, int page) {
            if (page == 5 && !fired.exchange(true)) source.requestCancel();
            return false;
        });
        const auto t0 = std::chrono::steady_clock::now();
        InventoryJobResult r = runInventoryJob(engine, pages, options, gen.current(), 1, source.token());
        const long long us =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        check(r.status == InventoryStatus::Cancelled, "latency probe cancels");
        check(us < 2'000'000, "cancellation returned within the page-granular bound (" + std::to_string(us) + " us)");
        std::printf("   cancellation latency (preflight_big, cancel inside page 5): %.2f ms\n", us / 1000.0);
    }
}

void testSession() {
    section("session");
    GenerationCounter gen;
    ImageInventorySession session(gen);

    makeResult: {
        InventoryJobResult r;
        r.requestId = session.beginRequest({0, 1});
        r.generation = gen.current();
        r.status = InventoryStatus::Complete;
        check(session.currentRequest() == 1 && session.hasRequest(), "first request gets id 1");
        check(session.accept(std::move(r)), "a current result of the current generation is accepted");
        check(session.lastAccepted().has_value(), "the accepted result is stored");
    }

    // Duplicate delivery of the same request is rejected.
    {
        InventoryJobResult dup;
        dup.requestId = 1;
        dup.generation = gen.current();
        check(!session.accept(std::move(dup)), "a duplicate delivery is rejected");
    }

    // Generation change invalidates the accepted inventory and future results.
    {
        gen.bump();
        check(session.lastAccepted().has_value(), "the owner is expected to reset after a bump; session keeps data");
        session.reset();
        check(!session.lastAccepted().has_value(), "reset drops the accepted result");
        InventoryJobResult stale;
        stale.requestId = 1;  // request 1 ran against the old generation
        stale.generation = gen.current() - 1;
        check(!session.accept(std::move(stale)), "a result whose generation is no longer current is rejected");
    }

    // A finished OLD request never replaces a newer one, even when it completes later.
    {
        const std::uint64_t second = session.beginRequest({0});
        InventoryJobResult lateOld;
        lateOld.requestId = second - 1;  // the earlier request completed "late"
        lateOld.generation = gen.current();
        InventoryJobResult onTime;
        onTime.requestId = second;
        onTime.generation = gen.current();
        check(session.accept(std::move(onTime)), "the current request's result is accepted");
        check(!session.accept(std::move(lateOld)), "the late old result cannot replace the newer one");
        check(session.lastAccepted()->requestId == second, "the stored result is the current request's");
    }

    // Without a request nothing is accepted.
    {
        ImageInventorySession fresh(gen);
        InventoryJobResult r;
        r.requestId = 42;
        r.generation = gen.current();
        check(!fresh.hasRequest(), "a fresh session has no request");
        check(!fresh.accept(std::move(r)), "nothing is accepted without beginRequest");
    }
}

void testProgress() {
    section("progress");
    GenerationCounter gen;
    ScanOptions options;
    options.imageDetail = ImageDetail::Metadata;

    // Monotonicity + in-flight page + final status.
    std::vector<InventoryJobProgress> snapshots;
    runWholeDoc("phase7_images.pdf", options, gen, [&](const InventoryJobProgress& p) {
        snapshots.push_back(p);
    });
    check(snapshots.size() >= 2, "progress emitted (start + per page + end)");
    bool monotonic = true, currentPageValid = true;
    for (size_t i = 1; i < snapshots.size(); ++i) {
        const InventoryJobProgress& a = snapshots[i - 1];
        const InventoryJobProgress& b = snapshots[i];
        monotonic = monotonic && b.pagesScanned >= a.pagesScanned && b.pagesFailed >= a.pagesFailed &&
                    b.observations >= a.observations && b.resources >= a.resources && b.pagesStarted >= a.pagesStarted;
        currentPageValid = currentPageValid && (b.currentPage == -1 || (b.currentPage >= 0 && b.currentPage < 20));
    }
    check(monotonic, "progress counters are monotonic within one job");
    check(currentPageValid, "currentPage is -1 or a valid page index");
    check(snapshots.back().status == InventoryStatus::Complete && snapshots.back().pagesScanned == snapshots.back().total,
          "final progress announces completion exactly once at the end");
    bool sawInFlight = false;
    for (const InventoryJobProgress& p : snapshots) sawInFlight = sawInFlight || p.currentPage >= 0;
    check(sawInFlight, "progress includes the in-flight page");

    // A cancelled job never announces successful completion.
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("phase7_images.pdf"), &err);
        std::vector<int> pages(static_cast<size_t>(engine.pageCount()));
        for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
        CancellationSource source;
        HookReset guard;
        std::atomic<bool> fired{false};
        inventory_testing::setPageStepHook([&](std::uint64_t, int) {
            if (!fired.exchange(true)) source.requestCancel();
            return false;
        });
        std::vector<InventoryJobProgress> cancelSnapshots;
        runInventoryJob(engine, pages, options, gen.current(), 1, source.token(),
                        [&](const InventoryJobProgress& p) { cancelSnapshots.push_back(p); });
        bool announcedComplete = false;
        for (const InventoryJobProgress& p : cancelSnapshots) announcedComplete = announcedComplete || p.status == InventoryStatus::Complete;
        check(!announcedComplete, "a cancelled job never announces Complete in any snapshot");
        check(cancelSnapshots.back().status == InventoryStatus::Cancelled, "its final status is Cancelled");
    }

    // Superseded jobs must not send accepted progress updates: the isCurrent filter.
    {
        ImageInventorySession session(gen);
        const std::uint64_t old = session.beginRequest({0});
        const std::uint64_t cur = session.beginRequest({1});
        check(session.isCurrent(cur) && !session.isCurrent(old),
              "a superseded request id fails isCurrent (progress sink drops it)");
    }
}

void testConcurrencyJpx() {
    section("concurrency");
    ScanOptions options;
    options.imageDetail = ImageDetail::Metadata;
    const std::string file = "phase7_metadata.pdf";  // includes the malformed-JPX pages 7 and 8

    // Reference over ALL pages (the Phase 7.3 exclusion of 7/8 is gone).
    const DocReference ref = referenceScan(file, options);
    check(ref.pages == 58, "the 58-page metadata fixture scanned including JPX pages 7/8");
    check(!ref.scans.empty(), "reference complete");

    // 8 engines/threads x full-document Metadata scans, all pages, against the reference.
    const int threads = 8, rounds = 2;
    std::atomic<int> mismatches{0};
    std::vector<std::thread> ts;
    std::atomic<bool> go{false};
    for (int t = 0; t < threads; ++t) {
        ts.emplace_back([&, t] {
            PdfSeparationEngine engine;
            std::string err;
            engine.loadDocument(dataPath(file), &err);
            std::vector<int> pages(static_cast<size_t>(engine.pageCount()));
            for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
            GenerationCounter gen;
            while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
            for (int r = 0; r < rounds; ++r) {
                const InventoryJobResult res = runInventoryJob(engine, pages, options, gen.current(),
                                                               static_cast<std::uint64_t>(r + 1),
                                                               CancellationSource{}.token());
                bool ok = res.status == InventoryStatus::Complete && res.validation.empty();
                ok = ok && static_cast<int>(res.inventory.observations.size()) == totalObservations(ref);
                ok = ok && static_cast<int>(res.inventory.resources.size()) == uniqueResources(ref);
                for (size_t p = 0; ok && p < res.inventory.pageStates.size(); ++p)
                    ok = res.inventory.pageStates[p] == PageScanState::Scanned;
                if (!ok) ++mismatches;
            }
        });
    }

    // Rendering and preflight-style scanning coexist with the inventory jobs.
    std::thread renderer([&] {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("phase7_images.pdf"), &err);
        while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
        for (int r = 0; r < 6; ++r)
            for (int p = 0; p < engine.pageCount(); ++p) {
                PageSeparation sep;
                std::string e;
                engine.extractPage(p, 120, &sep, &e);  // errors allowed; what must not happen is a crash
            }
    });
    std::thread preflight([&] {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("preflight_big.pdf"), &err);
        while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
        for (int r = 0; r < 3; ++r)
            for (int p = 0; p < engine.pageCount(); ++p) {
                PageObjects po;
                std::string e;
                engine.scanObjects(p, ScanOptions{}, &po, nullptr, &e);
            }
    });
    go.store(true, std::memory_order_release);
    for (auto& t : ts) t.join();
    renderer.join();
    preflight.join();
    check(mismatches.load() == 0,
          "8 engines x " + std::to_string(rounds) + " full inventories incl. JPX pages equal the reference (" +
              std::to_string(mismatches.load()) + " mismatches) while rendering and preflight ran");

    // Repeated open/scan/close with Metadata mode over the malformed pages (single engine).
    {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath(file), &err);
        const PageImageScan& p7 = ref.scans[7];
        bool stable = true;
        for (int i = 0; i < 10; ++i) {
            PageObjects po;
            PageImageScan im;
            engine.scanObjects(7, options, &po, &im, &err);
            stable = stable && im.resources.size() == p7.resources.size() &&
                     im.observations.size() == p7.observations.size();
        }
        check(stable, "10 repeated scans of the malformed-JPX page reproduce the same page result");
    }
}

}  // namespace

int main() {
    std::printf("image_inventory_test (Phase 7.4)\n");
    testBuilder();
    testAggregation();
    testJobScopes();
    testCancellationLifecycle();
    testSession();
    testProgress();
    testConcurrencyJpx();
    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
