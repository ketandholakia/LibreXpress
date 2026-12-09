// Phase 7.3 performance measurement (extends the 7.2 spike with the Metadata mode) (development executable; not a CTest target, never packaged).
//
//   phase7_3_perf <testdata dir> <generated dir> [repetitions]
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
    long objects = 0, observations = 0, keyed = 0, resources = 0, hits = 0, misses = 0, inl = 0;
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
        p.hits += im.metadataDiagnostics.cacheHits;
        p.misses += im.metadataDiagnostics.cacheMisses;
        p.inl += im.metadataDiagnostics.inlineResources;
        for (const auto& o : im.observations) p.keyed += o.resourceKey ? 1 : 0;
        if (detail >= ImageDetail::Identity && p.status.empty()) p.status = identityStatusName(im.identity);
        if (detail >= ImageDetail::Identity && im.identity != IdentityStatus::Verified) p.status = identityStatusName(im.identity);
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
    if (argc < 3) {
        std::fprintf(stderr, "usage: phase7_3_perf <testdata dir> <generated dir> [repetitions]\n");
        return 2;
    }
    const std::string dir = argv[1], gen = argv[2];
    const int reps = argc > 3 ? std::max(4, std::atoi(argv[3])) : 12;
    const std::string files[] = {dir + "/clean.pdf",         dir + "/image_icc.pdf",           dir + "/phase5_barcodes.pdf",
                                 dir + "/preflight_big.pdf", dir + "/phase7_images.pdf",       dir + "/phase7_metadata.pdf",
                                 dir + "/phase7_perf_images.pdf", gen + "/phase7_3_high_reuse.pdf",
                                 gen + "/phase7_3_many_distinct.pdf", gen + "/phase7_3_no_images.pdf"};
    const ImageDetail modes[4] = {ImageDetail::None, ImageDetail::Geometry, ImageDetail::Identity, ImageDetail::Metadata};
    const Mem m0 = mem();
    runPass(dir + "/clean.pdf", ImageDetail::Identity);  // pays the one-time capability self-test
    const Mem m1 = mem();
    std::printf("memory: private %.1f MB at start, %.1f MB after the self-test\n\n", m0.privateMb, m1.privateMb);
    std::printf("%-26s %5s %6s | %8s %8s %8s %8s | %7s %7s %7s | %8s %8s %6s\n", "fixture", "pages", "paints", "None ms", "Geom ms",
                "Ident ms", "Meta ms", "G-N us", "I-G us", "M-I us", "hits", "misses", "inline");
    for (const std::string& path : files) {
        if (std::getenv("LX_LEAK_ONLY")) break;
        std::vector<double> t[4];
        Pass p[4];
        runPass(path, ImageDetail::None);
        for (int r = 0; r < reps; ++r)
            for (int k = 0; k < 4; ++k) {
                const int m = (r + k) % 4;
                p[m] = runPass(path, modes[m]);
                t[m].push_back(p[m].ms);
            }
        const std::string name = path.substr(path.find_last_of('/') + 1);
        if (!p[0].ok || !p[3].ok) std::printf("%-26s scan failure\n", name.c_str());
        const double n = median(t[0]), g = median(t[1]), i = median(t[2]), m = median(t[3]);
        const double paints = static_cast<double>(std::max(1L, p[3].observations));
        std::printf("%-26s %5d %6ld | %8.2f %8.2f %8.2f %8.2f | %7.3f %7.3f %7.3f | %8ld %8ld %6ld\n", name.c_str(), p[0].pages,
                    p[3].observations, n, g, i, m, 1000 * (g - n) / paints, 1000 * (i - g) / paints, 1000 * (m - i) / paints,
                    p[3].hits, p[3].misses, p[3].inl);
        std::printf("%-26s        per page ms: None %.3f Geom %.3f Ident %.3f Meta %.3f; metadata over identity %+.1f%%; status %s\n", "",
                    n / std::max(1, p[0].pages), g / std::max(1, p[0].pages), i / std::max(1, p[0].pages), m / std::max(1, p[0].pages),
                    i > 0 ? 100.0 * (m - i) / i : 0.0, p[3].status.c_str());
    }
    {  // repeated scans on one engine (memory growth), then repeated open/scan/close
        const std::string path = gen + "/phase7_3_many_distinct.pdf";
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(path, &err);
        const Mem a = mem();
        for (int rep = 0; rep < 5; ++rep) {
            for (int i = 0; i < engine.pageCount(); ++i) {
                PageObjects po;
                PageImageScan im;
                ScanOptions opt;
                opt.imageDetail = ImageDetail::Metadata;
                engine.scanObjects(i, opt, &po, &im, &err);
            }
            const Mem b = mem();
            std::printf("many_distinct: engine scan %d, private %.1f MB (%+.1f), cache entries %zu\n", rep + 1, b.privateMb,
                        b.privateMb - a.privateMb, engine.imageMetadataCacheEntries());
        }
        engine.closeDocument();
        std::printf("many_distinct: after close, private %.1f MB, cache entries %zu\n", mem().privateMb, engine.imageMetadataCacheEntries());
        const Mem d0 = mem();
        for (int block = 0; block < 4; ++block) {
            for (int rep = 0; rep < 30; ++rep) runPass(path, ImageDetail::Metadata);
            std::printf("  after %d open/scan/close rounds: private %.1f MB\n", (block + 1) * 30, mem().privateMb);
        }
        const Mem d1 = mem();
        std::printf("30 open/scan/close rounds of many_distinct: private %.1f -> %.1f MB (%+.1f)\n", d0.privateMb, d1.privateMb,
                    d1.privateMb - d0.privateMb);
    }
    const Mem m2 = mem();
    std::printf("\nmemory: private %.1f MB at the end, peak working set %.1f MB; registry entries %zu\n", m2.privateMb, m2.peakWsMb,
                imgid::testing::registrySize());
    return 0;
}
