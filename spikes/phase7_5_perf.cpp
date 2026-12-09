// Phase 7.5 Stage H: preflight performance with the image-rule scan modes (development
// executable; not a CTest target, never packaged).
//
//   phase7_5_perf <testdata dir> [repetitions]
//
// Median wall time of a whole-document preflightDocument(profile) per configuration (post-D2
// activation, 2026-12-10):
//   production : default profile (optional rules off) -> Geometry scans, worst-direction rules
//   legacy     : the retired per-axis evaluation via the test control (comparison only)
//   mask rule  : image-mask-low-res enabled           -> ImageDetail::Metadata scans
// Reports the additional cost of each stage separately from the Phase 7.4 locking overhead.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ImageInventory.h"
#include "Preflight.h"
#include "PreflightProfile.h"

using namespace pdffix;

namespace {

double nowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v.empty() ? 0 : v[v.size() / 2];
}

double runConfig(const std::string& path, const PreflightProfile& profile, int reps, bool legacy,
                 bool maskRule) {
    PreflightProfile p = profile;
    if (maskRule) p.rules["image-mask-low-res"] = {true, Severity::Warning};
    std::vector<double> times;
    for (int r = 0; r < reps; ++r) {
        PdfSeparationEngine engine;
        std::string err;
        if (!engine.loadDocument(path, &err)) return -1;
        std::atomic<bool> cancel{false};
        preflight_testing::setLegacyPerAxisPpi(legacy);
        const double t0 = nowMs();
        const std::vector<PageReport> reports = preflightDocument(engine, p, &cancel, {});
        times.push_back(nowMs() - t0);
        preflight_testing::setLegacyPerAxisPpi(false);
        long findings = 0;
        for (const PageReport& rep : reports) findings += static_cast<long>(rep.findings.size());
        if (r == 0) std::printf("    (%ld findings)", findings);
    }
    return median(times);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: phase7_5_perf <testdata dir> [repetitions]\n");
        return 2;
    }
    const std::string dir = argv[1];
    const int reps = argc > 2 ? std::max(5, std::atoi(argv[2])) : 9;
    const std::string files[] = {dir + "/clean.pdf",
                                 dir + "/preflight_big.pdf",
                                 dir + "/phase7_images.pdf",
                                 dir + "/phase7_metadata.pdf",
                                 dir + "/phase7_perf_images.pdf",
                                 dir + "/phase5_barcodes.pdf"};
    PreflightProfile profile = labelFlexoProfile();

    std::printf("%-24s %9s %9s %9s | %8s %8s\n", "fixture", "default", "geometry", "mask-rule", "geom+", "mask+");
    for (const std::string& path : files) {
        const double def = runConfig(path, profile, reps, false, false);
        const double geo = runConfig(path, profile, reps, true, false);
        const double mask = runConfig(path, profile, reps, false, true);
        const std::string name = path.substr(path.find_last_of('/') + 1);
        std::printf("%-24s %8.2fms %8.2fms %8.2fms | %+7.1f%% %+7.1f%%\n", name.c_str(), def, geo, mask,
                    def > 0 ? 100.0 * (geo - def) / def : 0.0, def > 0 ? 100.0 * (mask - def) / def : 0.0);
    }
    return 0;
}
