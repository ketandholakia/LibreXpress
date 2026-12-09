// Phase 7.2 performance measurement (development executable; not a CTest target, never packaged).
//
//   phase7_2_perf <testdata dir> [repetitions]
//
// For each fixture: open once per measured pass, scan every page in each mode (None = the existing scanner,
// Geometry, Identity), interleaving the modes per repetition so drift affects all of them alike. Reports the
// median wall time of a full-document pass, per-page cost, overhead vs None, observations, and memory.
// The first Identity scan of the process pays the one-time capability self-test; it is reported separately.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define NOMINMAX
#include <windows.h>
#include <psapi.h>

#include "ImageIdentityAdapter.h"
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

struct Pass {
    double ms = 0;
    int pages = 0;
    long objects = 0, observations = 0, keyed = 0, resources = 0;
    bool ok = true;
    std::string status;
};

Pass runPass(const std::string& path, ImageDetail detail) {
    Pass p;
    PdfSeparationEngine engine;
    std::string err;
    if (!engine.loadDocument(path, &err)) {
        p.ok = false;
        return p;
    }
    const double t0 = nowMs();
    for (int i = 0; i < engine.pageCount(); ++i) {
        PageObjects po;
        PageImageScan im;
        ScanOptions opt;
        opt.imageDetail = detail;
        const bool ok = detail == ImageDetail::None ? engine.scanObjects(i, &po, &err)
                                                    : engine.scanObjects(i, opt, &po, &im, &err);
        p.ok = p.ok && ok;
        p.objects += static_cast<long>(po.objects.size());
        p.observations += static_cast<long>(im.observations.size());
        p.resources += static_cast<long>(im.resources.size());
        for (const auto& o : im.observations) p.keyed += o.resourceKey ? 1 : 0;
        if (detail == ImageDetail::Identity && p.status.empty()) p.status = identityStatusName(im.identity);
        if (detail == ImageDetail::Identity && im.identity != IdentityStatus::Verified) p.status = identityStatusName(im.identity);
    }
    p.ms = nowMs() - t0;
    p.pages = engine.pageCount();
    return p;
}

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v.empty() ? 0 : v[v.size() / 2];
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: phase7_2_perf <testdata dir> [repetitions]\n");
        return 2;
    }
    const std::string dir = argv[1];
    const int reps = argc > 2 ? std::max(3, std::atoi(argv[2])) : 9;
    const char* files[] = {"clean.pdf",        "text_embedded.pdf",  "image_icc.pdf",        "phase5_barcodes.pdf",
                           "preflight_big.pdf", "phase7_images.pdf", "phase7_perf_images.pdf"};

    const Mem m0 = mem();
    // One-time capability cost, measured cold in this process.
    {
        const double t0 = nowMs();
        const Pass first = runPass(dir + "/clean.pdf", ImageDetail::Identity);
        const double firstMs = nowMs() - t0;
        const imgid::Capability cap = imgid::currentCapability();
        std::printf("MuPDF %s (%s), capability %s, self-test %.3f ms; first Identity pass incl. self-test %.2f ms (%s)\n",
                    cap.version.c_str(), imgid::qualificationName(cap.qualification), imgid::capabilityStateName(cap.state),
                    cap.selfTestMs, firstMs, first.ok ? "ok" : "failed");
    }
    const Mem m1 = mem();
    std::printf("memory: private %.1f MB at start, %.1f MB after the self-test\n\n", m0.privateMb, m1.privateMb);
    std::printf("%-24s %5s %7s %6s | %10s %10s %10s | %8s %8s | %6s %6s %5s %s\n", "fixture", "pages", "objects", "obs",
                "None ms", "Geom ms", "Ident ms", "Geom +%", "Ident +%", "keyed", "res", "reps", "identity");
    for (const char* f : files) {
        const std::string path = dir + "/" + f;
        std::vector<double> tn, tg, ti;
        Pass pn, pg, pi;
        runPass(path, ImageDetail::None);  // warm the file cache
        for (int r = 0; r < reps; ++r) {
            // Rotate the order each repetition.
            for (int k = 0; k < 3; ++k) {
                const int mode = (r + k) % 3;
                if (mode == 0) {
                    pn = runPass(path, ImageDetail::None);
                    tn.push_back(pn.ms);
                } else if (mode == 1) {
                    pg = runPass(path, ImageDetail::Geometry);
                    tg.push_back(pg.ms);
                } else {
                    pi = runPass(path, ImageDetail::Identity);
                    ti.push_back(pi.ms);
                }
            }
        }
        if (!pn.ok || !pg.ok || !pi.ok) std::printf("%-24s scan failure\n", f);
        const double n = median(tn), g = median(tg), i = median(ti);
        std::printf("%-24s %5d %7ld %6ld | %10.2f %10.2f %10.2f | %+7.1f%% %+7.1f%% | %6ld %6ld %5d %s\n", f, pn.pages,
                    pn.objects, pi.observations, n, g, i, n > 0 ? 100.0 * (g - n) / n : 0.0, n > 0 ? 100.0 * (i - n) / n : 0.0,
                    pi.keyed, pi.resources, reps, pi.status.c_str());
        std::printf("%-24s       per page: None %.3f ms, Geometry %.3f ms, Identity %.3f ms; spread (max-min) None %.2f / Geom %.2f / Ident %.2f ms\n",
                    "", n / std::max(1, pn.pages), g / std::max(1, pn.pages), i / std::max(1, pn.pages),
                    *std::max_element(tn.begin(), tn.end()) - *std::min_element(tn.begin(), tn.end()),
                    *std::max_element(tg.begin(), tg.end()) - *std::min_element(tg.begin(), tg.end()),
                    *std::max_element(ti.begin(), ti.end()) - *std::min_element(ti.begin(), ti.end()));
    }
    const Mem m2 = mem();
    std::printf("\nmemory: private %.1f MB at the end (%.1f MB after the self-test), peak working set %.1f MB; registry entries %zu\n",
                m2.privateMb, m1.privateMb, m2.peakWsMb, imgid::testing::registrySize());
    return 0;
}
