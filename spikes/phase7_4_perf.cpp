// Phase 7.4 performance measurement: document-wide inventory job (development executable; not a
// CTest target, never packaged).
//
//   phase7_4_perf <testdata dir> <generated dir> [repetitions]
//
// Measures, per fixture (median of interleaved repetitions, file cache warm):
//   * a full-document inventory job (ImageDetail::Metadata) end to end on one engine;
//   * the equivalent bare per-page Metadata scan loop (no job/aggregation) — the job's overhead
//     is the difference, all in one thread, so no scheduling noise is folded in;
//   * a None-mode pass as the unchanged-production-baseline reference (7.2/7.3 comparison);
//   * cancellation latency: requestCancel at ~30% of the document, measured request -> job return;
//   * close during a scan: cancel + join + closeDocument wall time;
//   * foreground-render impact: extractPage wall time on the same engine while a second engine
//     runs a whole-document inventory, vs the same renders with no inventory running
//     (engine-level approximation of UI responsiveness; the GUI itself is not automated here);
//   * repeated-job memory on one engine and repeated open/job/close (no monotonic growth).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#define NOMINMAX
#include <windows.h>
#include <psapi.h>

#include "ImageInventory.h"
#include "ImageInspection.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"

using namespace pdffix;

namespace {

double nowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Mem {
    double privateMb = 0, peakWsMb = 0;
};

Mem mem() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof pmc);
    return {pmc.PrivateUsage / 1048576.0, pmc.PeakWorkingSetSize / 1048576.0};
}

std::vector<int> allPages(const PdfSeparationEngine& e) {
    std::vector<int> pages(static_cast<size_t>(e.pageCount()));
    for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
    return pages;
}

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v.empty() ? 0 : v[v.size() / 2];
}

struct JobPass {
    double ms = 0;
    int pages = 0;
    long observations = 0, resources = 0, hits = 0, misses = 0;
    InventoryStatus status = InventoryStatus::NotStarted;
};

JobPass jobPass(const std::string& path) {
    JobPass p;
    PdfSeparationEngine engine;
    std::string err;
    if (!engine.loadDocument(path, &err)) return p;
    GenerationCounter gen;
    const double t0 = nowMs();
    const InventoryJobResult r = runInventoryJob(engine, allPages(engine), ScanOptions{ImageDetail::Metadata},
                                                 gen.current(), 1, CancellationSource{}.token());
    p.ms = nowMs() - t0;
    p.pages = r.progress.total;
    p.observations = static_cast<long>(r.inventory.observations.size());
    p.resources = static_cast<long>(r.inventory.resources.size());
    p.hits = r.progress.metadataCacheHits;
    p.misses = r.progress.metadataCacheMisses;
    p.status = r.status;
    return p;
}

double bareScanPass(const std::string& path) {
    PdfSeparationEngine engine;
    std::string err;
    if (!engine.loadDocument(path, &err)) return 0;
    const double t0 = nowMs();
    for (int i = 0; i < engine.pageCount(); ++i) {
        PageObjects po;
        PageImageScan im;
        engine.scanObjects(i, ScanOptions{ImageDetail::Metadata}, &po, &im, &err);
    }
    return nowMs() - t0;
}

double nonePass(const std::string& path) {
    PdfSeparationEngine engine;
    std::string err;
    if (!engine.loadDocument(path, &err)) return 0;
    const double t0 = nowMs();
    for (int i = 0; i < engine.pageCount(); ++i) {
        PageObjects po;
        engine.scanObjects(i, &po, &err);
    }
    return nowMs() - t0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: phase7_4_perf <testdata dir> <generated dir> [repetitions]\n");
        return 2;
    }
    const std::string dir = argv[1], gen = argv[2];
    const int reps = argc > 3 ? std::max(5, std::atoi(argv[3])) : 10;
    const std::string files[] = {dir + "/clean.pdf",
                                 dir + "/preflight_big.pdf",
                                 dir + "/phase7_images.pdf",
                                 dir + "/phase7_metadata.pdf",
                                 dir + "/phase7_perf_images.pdf",
                                 gen + "/phase7_3_high_reuse.pdf",
                                 gen + "/phase7_3_many_distinct.pdf",
                                 gen + "/phase7_3_no_images.pdf"};

    std::printf("first Identity pass pays the one-time capability self-test:\n");
    jobPass(dir + "/clean.pdf");
    std::printf("self-test done\n\n");
    std::printf("%-26s %5s %7s | %9s %9s %9s | %6s %6s | %7s\n", "fixture", "pages", "paints", "None ms", "BareMeta ms",
                "Job ms", "paint/us", "res", "hits/miss");
    for (const std::string& path : files) {
        std::vector<double> jobs, bares, nones;
        JobPass p;
        for (int r = 0; r < reps; ++r) {
            const int kind = r % 3;
            if (kind == 0) {
                p = jobPass(path);
                jobs.push_back(p.ms);
            } else if (kind == 1) {
                bares.push_back(bareScanPass(path));
            } else {
                nones.push_back(nonePass(path));
            }
        }
        const std::string name = path.substr(path.find_last_of('/') + 1);
        const double j = median(jobs), b = median(bares), n = median(nones);
        std::string perPaint = "-";
        if (p.observations > 0 && p.ms > 0) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "%.3f", (j - b) * 1000.0 / p.observations);
            perPaint = buf;
        }
        std::printf("%-26s %5d %7ld | %9.2f %9.2f %9.2f | %6s %6ld | %d/%d %s\n", name.c_str(), p.pages, p.observations, n,
                    b, j, perPaint.c_str(), p.resources, static_cast<int>(p.hits),
                    static_cast<int>(p.misses), p.status == InventoryStatus::Complete ? "" : "NOT-COMPLETE");
    }

    // ---- cancellation latency -----------------------------------------------------------------
    std::printf("\ncancellation (ImageDetail::Metadata, cancel requested while a page step runs):\n");
    for (const std::string& path : {dir + "/preflight_big.pdf", dir + "/phase7_perf_images.pdf"}) {
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(path, &err);
        CancellationSource source;
        const int cut = std::max(1, static_cast<int>(engine.pageCount() * 0.3));
        inventory_testing::PageStepHook hook = [&](std::uint64_t, int page) {
            if (page == cut) source.requestCancel();
            return false;
        };
        inventory_testing::setPageStepHook(hook);
        GenerationCounter g;
        const double t0 = nowMs();
        const InventoryJobResult r = runInventoryJob(engine, allPages(engine), ScanOptions{ImageDetail::Metadata}, g.current(), 1, source.token());
        const double cancelMs = nowMs() - t0;
        inventory_testing::setPageStepHook(nullptr);
        std::printf("  %-24s cancel inside page %d -> status %s after %.2f ms (%.1f pages started)\n",
                    path.substr(path.find_last_of('/') + 1).c_str(), cut, inventoryStatusName(r.status), cancelMs,
                    static_cast<double>(r.progress.pagesStarted));
    }

    // ---- close during a scan ------------------------------------------------------------------
    {
        const std::string path = dir + "/preflight_big.pdf";
        double worst = 0;
        for (int r = 0; r < 5; ++r) {
            CancellationSource source;
            InventoryJobResult res;
            PdfSeparationEngine engine;
            std::string err;
            engine.loadDocument(path, &err);
            inventory_testing::setPageStepHook([&](std::uint64_t, int page) {
                if (page == 40) source.requestCancel();
                return false;
            });
            std::thread job([&] {
                GenerationCounter g;
                res = runInventoryJob(engine, allPages(engine), ScanOptions{}, g.current(), 1, source.token());
            });
            const double t0 = nowMs();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            source.requestCancel();
            job.join();
            engine.closeDocument();
            const double closeMs = nowMs() - t0;
            worst = std::max(worst, closeMs);
            inventory_testing::setPageStepHook(nullptr);
            (void)res;
        }
        std::printf("  close during scan (cancel+join+closeDocument): worst %.2f ms over 5 runs\n", worst);
    }

    // ---- foreground-render impact -------------------------------------------------------------
    {
        const std::string scanPath = dir + "/phase7_perf_images.pdf";
        const std::string renderPath = dir + "/phase5_barcodes.pdf";  // 20 pages, 15k objects: a heavy render
        PdfSeparationEngine renderEngine;
        std::string err;
        renderEngine.loadDocument(renderPath, &err);
        auto renderAll = [&] {
            const double t0 = nowMs();
            for (int p = 0; p < renderEngine.pageCount(); ++p) {
                PageSeparation sep;
                std::string e;
                renderEngine.extractPage(p, 200, &sep, &e);
            }
            return nowMs() - t0;
        };
        const double quiet = renderAll();
        // Same renders while a second engine runs one whole-document inventory.
        PdfSeparationEngine scanEngine;
        scanEngine.loadDocument(scanPath, &err);
        GenerationCounter g;
        CancellationSource source;
        std::thread job([&] {
            runInventoryJob(scanEngine, allPages(scanEngine), ScanOptions{}, g.current(), 1, source.token());
        });
        const double busy = renderAll();
        source.requestCancel();
        job.join();
        std::printf("  render pass (20 barcode pages @200px): quiet %.1f ms, while an inventory runs %.1f ms (%+.1f%%)\n",
                    quiet, busy, 100.0 * (busy - quiet) / quiet);
    }

    // ---- repeated-job memory ------------------------------------------------------------------
    {
        const std::string path = gen + "/phase7_3_many_distinct.pdf";
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(path, &err);
        const Mem a = mem();
        for (int r = 0; r < 5; ++r) {
            GenerationCounter g;
            const InventoryJobResult res = runInventoryJob(engine, allPages(engine), ScanOptions{ImageDetail::Metadata}, g.current(),
                                                           static_cast<std::uint64_t>(r + 1), CancellationSource{}.token());
            const Mem b = mem();
            std::printf("  many_distinct job %d: obs=%ld res=%ld private %.1f MB (%+.1f)\n", r + 1,
                        static_cast<long>(res.inventory.observations.size()),
                        static_cast<long>(res.inventory.resources.size()), b.privateMb, b.privateMb - a.privateMb);
        }
        engine.closeDocument();
        std::printf("  after close: private %.1f MB\n", mem().privateMb);
        const Mem d0 = mem();
        for (int block = 0; block < 3; ++block) {
            for (int rep = 0; rep < 20; ++rep) jobPass(path);
            std::printf("  after %d open/job/close rounds: private %.1f MB\n", (block + 1) * 20, mem().privateMb);
        }
        const Mem d1 = mem();
        std::printf("  60 open/job/close rounds: private %.1f -> %.1f MB (%+.1f)\n", d0.privateMb, d1.privateMb,
                    d1.privateMb - d0.privateMb);
    }

    const Mem m2 = mem();
    std::printf("\nmemory: private %.1f MB at the end, peak working set %.1f MB\n", m2.privateMb, m2.peakWsMb);
    return 0;
}
