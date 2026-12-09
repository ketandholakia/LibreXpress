// Phase 7.5 Stage B: preflight finding baseline snapshots and comparison (development tool;
// not a CTest target, never packaged).
//
//   phase7_5_preflight_baseline capture <testdataDir> <outCsv>
//   phase7_5_preflight_baseline check   <testdataDir> <expectedCsv> <diffOutTxt>
//
// Captures a field-level baseline of CURRENT preflight findings across the existing fixture
// corpus, before any rule-behaviour change of Phase 7.5:
//   fixture | profile | page | severity | code | objectIds | message
// One row per finding, per page, per profile. Document-level runs are captured as the same
// per-page rows in page order (the document report is derived from them), so ordering inside a
// page is preserved and the file stays comparable.
//
// Profiles: the three built-ins (Label flexo, Offset, Digital) plus deterministic custom
// profiles constructed in code (the 7.1 regression thresholds 300/200/1200, a strict variant,
// and a legacy-limits run through runPreflight(limits)). The legacy mode is captured with its
// own profile tag because it uses the single minImagePpi threshold.
//
// Normalisation: none. Messages are captured verbatim; ids are sorted numerically for stable
// formatting only (the finding's id order is otherwise preserved as a set comparison would hide
// ordering regressions — sorted ids keep the baseline robust to identical-result reordering of
// id collection, while message order still exposes rule-order changes).
//
// Exit codes: 0 ok, 1 differences (check), 2 usage/setup.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <fstream>
#include <string>
#include <vector>

#include "ObjectModel.h"
#include "Preflight.h"
#include "PreflightProfile.h"

namespace pdffix::preflight_testing {
void setLegacyPerAxisPpi(bool on);
}  // namespace preflight_testing

using namespace pdffix;

namespace {

struct ProfileTag {
    std::string tag;
    bool legacyLimits = false;  // true = run through runPreflight(limits) instead of runPreflight(profile)
    PreflightProfile profile;
};

std::vector<ProfileTag> captureProfiles() {
    std::vector<ProfileTag> out;
    for (const PreflightProfile& p : builtInProfiles()) out.push_back({p.name, false, p});

    // The 7.1 regression thresholds: colour 300 / gray 200 / 1-bit 1200.
    PreflightProfile independent = labelFlexoProfile();
    independent.name = "Custom 300-200-1200";
    independent.limits.minColorImagePpi = 300.f;
    independent.limits.minGrayImagePpi = 200.f;
    independent.limits.minBitmapImagePpi = 1200.f;
    out.push_back({independent.name, false, independent});

    // Strict variant with the legacy single threshold deliberately different from the colour one.
    PreflightProfile strict = offsetProfile();
    strict.name = "Custom strict";
    strict.limits.minColorImagePpi = 450.f;
    strict.limits.minGrayImagePpi = 450.f;
    strict.limits.minBitmapImagePpi = 900.f;
    strict.limits.minImagePpi = 72.f;
    out.push_back({strict.name.c_str(), false, strict});

    // Legacy limits mode (no per-rule configs): single minImagePpi.
    PreflightLimits legacy;
    legacy.minImagePpi = 250.f;
    out.push_back({"Legacy-250", true, PreflightProfile{}});  // profile unused; limits carried below
    out.back().profile.limits = legacy;
    (void)legacy;
    return out;
}

std::string csvField(std::string v) {
    if (v.find(',') == std::string::npos && v.find('"') == std::string::npos && v.find('\n') == std::string::npos)
        return v;
    std::string out = "\"";
    for (char c : v) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out += "\"";
    return out;
}

void captureDir(const std::string& dir, std::ostream& out, bool legacyMode) {
    std::vector<std::string> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir))
        if (entry.is_regular_file() && entry.path().extension() == ".pdf")
            files.push_back(entry.path().generic_string());
    std::sort(files.begin(), files.end());

    const std::vector<ProfileTag> profiles = captureProfiles();
    for (const std::string& path : files) {
        const std::string name = path.substr(path.find_last_of('/') + 1);
        PdfSeparationEngine engine;
        std::string err;
        if (!engine.loadDocument(path, &err)) {
            out << csvField(name) << ",OPEN-FAILED,,ERROR,,," << csvField(err) << "\n";
            continue;
        }
        for (const ProfileTag& tag : profiles) {
          for (int p = 0; p < engine.pageCount(); ++p) {
            // capture (production): Geometry observations accompany every page scan, exactly
            // like the activated preflightDocument; capture-legacy forces the retired per-axis
            // evaluation for regression comparison against the pre-activation baseline.
            pdffix::preflight_testing::setLegacyPerAxisPpi(legacyMode);
                PageObjects objects;
                if (!engine.scanObjects(p, &objects, &err)) {
                    out << csvField(name) << "," << tag.tag << "," << (p + 1) << ",ERROR,," << csvField(err) << "\n";
                    continue;
                }
                PageGeometry geometry;
                const bool haveGeometry = engine.pageGeometry(p, &geometry, &err);
                std::vector<PreflightFinding> findings;
                if (!legacyMode) {
                    // Production mirror: observations from a Geometry scan feed the evaluator.
                    PageObjects base = std::move(objects);
                    PageImageScan images;
                    ScanOptions options;
                    options.imageDetail = ImageDetail::Geometry;
                    if (!engine.scanObjects(p, options, &objects, &images, &err)) {
                        pdffix::preflight_testing::setLegacyPerAxisPpi(false);
                        out << csvField(name) << "," << tag.tag << "," << (p + 1) << ",ERROR,," << csvField(err) << "\n";
                        continue;
                    }
                    findings = tag.legacyLimits
                                   ? runPreflight(base, tag.profile.limits, haveGeometry ? &geometry : nullptr,
                                                  nullptr, &images)
                                   : runPreflight(base, tag.profile, haveGeometry ? &geometry : nullptr,
                                                  nullptr, &images);
                } else {
                    findings = tag.legacyLimits
                                   ? runPreflight(objects, tag.profile.limits, haveGeometry ? &geometry : nullptr)
                                   : runPreflight(objects, tag.profile, haveGeometry ? &geometry : nullptr);
                }
                pdffix::preflight_testing::setLegacyPerAxisPpi(false);
                for (const PreflightFinding& f : findings) {
                    std::string ids;
                    std::vector<int> sorted = f.objectIds;
                    std::sort(sorted.begin(), sorted.end());
                    for (size_t i = 0; i < sorted.size(); ++i) ids += (i ? ";" : "") + std::to_string(sorted[i]);
                    out << csvField(name) << "," << csvField(tag.tag) << "," << (p + 1) << ","
                        << severityName(f.severity) << "," << f.code << "," << ids << ","
                        << csvField(f.message) << "\n";
                }
          }
        }
    }
}

int compareFiles(const std::string& expectedPath, const std::string& actualCsv, const std::string& diffOut) {
    std::ifstream expected(expectedPath);
    std::istringstream actualStream(actualCsv);
    std::ofstream diff(diffOut);
    long line = 0, diffs = 0;
    std::string e, a;
    while (true) {
        const bool hasE = static_cast<bool>(std::getline(expected, e));
        const bool hasA = static_cast<bool>(std::getline(actualStream, a));
        if (!hasE && !hasA) break;
        ++line;
        if (hasE && hasA && e == a) continue;
        ++diffs;
        if (diffs <= 400) {
            if (!hasE) diff << "line " << line << " EXTRA:   " << a << "\n";
            else if (!hasA) diff << "line " << line << " MISSING: " << e << "\n";
            else {
                diff << "line " << line << " EXPECTED: " << e << "\n";
                diff << "line " << line << " ACTUAL:   " << a << "\n";
            }
        }
    }
    if (diffs > 400) diff << "... (" << diffs << " differing lines total)\n";
    if (diffs == 0) diff << "identical\n";
    return diffs == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: %s capture <testdataDir> <outCsv> | check <testdataDir> <expectedCsv> <diffOut>\n",
                     argv[0]);
        return 2;
    }
    const std::string mode = argv[1], dir = argv[2];
    if (!std::filesystem::is_directory(dir)) {
        std::fprintf(stderr, "not a directory: %s\n", dir.c_str());
        return 2;
    }
    bool legacyMode = false;
    std::ostringstream csv;
    if (mode == "capture-legacy") legacyMode = true;
    captureDir(dir, csv, legacyMode);
    if (mode == "capture" || mode == "capture-worstdir") {
        std::ofstream out(argv[3], std::ios::binary | std::ios::trunc);
        out << csv.str();
        std::printf("captured %s\n", argv[3]);
        return 0;
    }
    if (mode == "check") {
        if (argc != 5) return 2;
        const int rc = compareFiles(argv[3], csv.str(), argv[4]);
        std::printf("%s\n", rc == 0 ? "baseline identical" : "BASELINE DIFFERS");
        return rc;
    }
    return 2;
}
