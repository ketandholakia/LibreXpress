// Reproducible Qt-free evidence reader. This never writes or modifies a PDF.
// Build against pdffix_core, then: measure input.pdf saved.pdf hairline|black|dieline|merge|rename
#include "PdfSeparationEngine.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "SpotPlateCompare.h"
#include "TextOutline.h"
#include "ObjectModel.h"
#include <cstdio>
#include <map>
#include <string>

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    const std::string mode = argv[3];
    pdffix::PdfSeparationEngine before, after;
    std::string error;
    if (!before.loadDocument(argv[1], &error) || !after.loadDocument(argv[2], &error) ||
        before.pageCount() != after.pageCount()) {
        std::fprintf(stderr, "reopen failed: %s\n", error.c_str());
        return 1;
    }
    for (int p = 0; p < before.pageCount(); ++p) {
        auto profile = pdffix::labelFlexoProfile();
        if (mode == "hairline") profile.limits.minLineWidthPt = 1.5f;
        pdffix::PageObjects oldObjects, newObjects;
        if (!before.scanObjects(p, &oldObjects, &error) ||
            !after.scanObjects(p, &newObjects, &error) ||
            oldObjects.truncated || newObjects.truncated) {
            std::fprintf(stderr, "scan failed: %s\n", error.c_str());
            return 1;
        }
        for (auto* pair : {&oldObjects, &newObjects}) {
            const char* side = pair == &oldObjects ? "before" : "after";
            for (const auto& object : pair->objects)
                std::printf("page=%d %s object=%d kind=%d widthPt=%.3f fill=%s stroke=%s overprint=%d\n",
                    p + 1, side, object.id, static_cast<int>(object.kind), object.strokeWidthPt,
                    pdffix::describeColor(object.fill).c_str(),
                    pdffix::describeColor(object.stroke).c_str(), object.overprint ? 1 : 0);
            const auto findings = pdffix::runPreflight(*pair, profile);
            const char* target = mode == "black" ? "black-text-no-overprint" :
                mode == "dieline" ? "dieline-not-overprint" : "hairline";
            int count = 0;
            for (const auto& f : findings)
                if (f.code == target) count += static_cast<int>(f.objectIds.size());
            std::printf("page=%d %s preflight %s=%d\n", p + 1, side, target, count);
        }
        pdffix::PageSeparation a, b;
        if (!before.extractPage(p, 1200, &a, &error) ||
            !after.extractPage(p, 1200, &b, &error)) {
            std::fprintf(stderr, "render failed: %s\n", error.c_str());
            return 1;
        }
        auto names = [](const pdffix::PageSeparation& sep) {
            std::string result;
            for (const auto& plane : sep.planes) {
                if (!result.empty()) result += ",";
                result += plane.name;
            }
            return result;
        };
        std::printf("page=%d plateNames before=[%s] after=[%s]\n",
            p + 1, names(a).c_str(), names(b).c_str());
        if (mode == "merge" || mode == "rename") {
            const std::map<std::string, std::string> mapping = {{"Pantone 185C",
                mode == "merge" ? "PANTONE 185 C" : "PDFFIX 185"}};
            const auto c = pdffix::compareMappedPlates(a, b, mapping, 0);
            std::printf("page=%d compareMappedPlates comparable=%d worstPlane=%s worstDiffPercent=%.6f note=%s\n",
                p + 1, c.comparable, c.worstPlane.c_str(), c.worstDiffPercent, c.note.c_str());
            if (!c.comparable || c.worstDiffPercent != 0.f) return 1;
        } else {
            const auto c = pdffix::comparePlates(a, b, 0);
            std::printf("page=%d comparePlates comparable=%d worstPlane=%s worstDiffPercent=%.6f note=%s\n",
                p + 1, c.comparable, c.worstPlane.c_str(), c.worstDiffPercent, c.note.c_str());
        }
    }
    return 0;
}
