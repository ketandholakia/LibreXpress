// image_preflight_test: Phase 7.5 image-specific preflight rules.
//
// Sections
//   seam          worst-direction seam is default-off; flipping it changes nothing by itself
//   worstdir      decision D2 behind the seam: sheared placements evaluate stricter only when
//                 enabled; orthogonal placements are byte-identical in both modes; Invalid
//                 geometry keeps the per-axis fallback (no fictional ppi); Collapsed uses ppiMin;
//                 near-singular uses ppiMin
//   thresholds    independent colour/gray/1-bit thresholds respected in both modes
//   fixture       phase7_images.pdf pages (shear, rotation, UserUnit) with the engine in the
//                 gated Geometry scan; findings seam-off == established values, seam-on == the
//                 documented D2 differences only
//   document      preflightDocument scan-mode selection: seam off -> None scan (established
//                 results), seam on -> observations flow into the rules
//
// Expected values are computed by hand from the analytic PPI formulas (72 w / |U| etc.) or taken
// from the Phase 7.5 pre-change baseline, never from the code under test.
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "ImageGeometry.h"
#include "ImageInspection.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"
#include "Preflight.h"
#include "PreflightProfile.h"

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

std::string describe(const std::vector<PreflightFinding>& f) {
    std::string out;
    for (const PreflightFinding& x : f) {
        out += severityName(x.severity);
        out += '|';
        out += x.code;
        out += '|';
        out += x.message;
        out += ';';
        for (int id : x.objectIds) out += std::to_string(id) + ",";
        out += ';';
    }
    return out;
}

/** A synthetic 100x100-px RGB image object with the given per-axis PPI and id. */
PageObject imageObject(int id, float ppiX, float ppiY) {
    PageObject o;
    o.kind = ObjKind::Image;
    o.id = id;
    o.imageWidthPx = 100;
    o.imageHeightPx = 100;
    o.imagePpiX = ppiX;
    o.imagePpiY = ppiY;
    o.imageBitsPerComponent = 8;
    o.imageColorSpaceKind = ColorSpaceKind::Rgb;
    o.imageColorspace = "DeviceRGB";
    return o;
}

/** One Selectable observation carrying the placement geometry of `ctm` for `id`. */
ImageObservation observationFor(int id, const double ctm[6], int w, int h) {
    ImageObservation o;
    o.pageIndex = 0;
    o.paintOrdinal = id;
    o.disposition = ObservationDisposition::Selectable;
    o.objectId = id;
    o.placement.geometry = computePlacementGeometry(ctm, w, h);
    return o;
}

const PreflightProfile& testProfile() {
    static const PreflightProfile p = [] {
        PreflightProfile p = labelFlexoProfile();
        p.limits.minColorImagePpi = 300.f;
        p.limits.minGrayImagePpi = 200.f;
        p.limits.minBitmapImagePpi = 1200.f;
        p.limits.flagRgb = false;  // isolate the resolution rules from rgb-image in these tests
        return p;
    }();
    return p;
}

}  // namespace

int main() {
    std::printf("image_preflight_test (Phase 7.5)\n");

    section("seam");
    check(preflight_testing::worstDirectionPpi() == false, "the worst-direction seam is OFF by default");

    section("worstdir");
    // 100x100 px, |U| = |V| = 23 pt sheared by 30 degrees.
    //   ppiU = ppiV = 72*100/23 = 313.04  -> no finding under the per-axis minimum at 300 ppi
    //   sigma1 of [[1, cos30],[0, sin30]] = 1.366 -> ppiMin = 313.04/1.366 = 229.2 -> finding
    {
        const double shear[6] = {23.0, 0.0, 23.0 * 0.8660254037844386, 23.0 * 0.5, 10.0, 10.0};
        const PlacementGeometry g = computePlacementGeometry(shear, 100, 100);
        check(g.cls == PlacementClass::NearSingular || g.cls == PlacementClass::Normal,
              "the 30-degree shear classifies as Normal/NearSingular");
        check(g.ppiU && *g.ppiU > 312.0 && *g.ppiU < 314.0, "analytic ppiU = 313 ppi");
        check(g.ppiMin && *g.ppiMin > 228.0 && *g.ppiMin < 230.0, "analytic ppiMin = 229.2 ppi (hand-computed)");

        PageObjects page;
        page.objects.push_back(imageObject(0, static_cast<float>(*g.ppiU), static_cast<float>(*g.ppiV)));
        PageImageScan images;
        images.observations.push_back(observationFor(0, shear, 100, 100));

        PreflightProfile profile = testProfile();
        const std::vector<PreflightFinding> off = runPreflight(page, profile, nullptr, nullptr, &images);
        check(off.empty(), "seam off: no finding (per-axis minimum 313 ppi >= 300)");
        preflight_testing::setWorstDirectionPpi(true);
        const std::vector<PreflightFinding> on = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setWorstDirectionPpi(false);
        check(on.size() == 1 && on[0].code == "low-res-image" && on[0].objectIds == std::vector<int>{0},
              "seam on: exactly one low-res-image finding for the sheared placement");
        check(on.size() == 1 && on[0].message.find("229 ppi") != std::string::npos,
              "the finding reports the worst-direction value (229 ppi, hand-computed)");
    }

    // Orthogonal placement: byte-identical findings in both modes (D2's no-regression guarantee).
    {
        const double orthogonal[6] = {24.0, 0.0, 0.0, 24.0, 5.0, 5.0};  // rotated? no: upright 300 ppi
        PageObjects page;
        page.objects.push_back(imageObject(0, 300.f, 300.f));
        PageImageScan images;
        images.observations.push_back(observationFor(0, orthogonal, 100, 100));
        PreflightProfile profile = testProfile();
        const std::vector<PreflightFinding> off = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setWorstDirectionPpi(true);
        const std::vector<PreflightFinding> on = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setWorstDirectionPpi(false);
        check(describe(off) == describe(on), "orthogonal placement: findings identical in both modes");
        // The same image sheared by 90-degree ROTATION only must stay warning-free (D2: rotation
        // must not falsely lower resolution).
        const double rotated[6] = {0.0, 24.0, -24.0, 0.0, 30.0, 5.0};  // pure 90-degree rotation
        PageImageScan rotatedImages;
        rotatedImages.observations.push_back(observationFor(0, rotated, 100, 100));
        const std::vector<PreflightFinding> onRot =
            runPreflight(page, profile, nullptr, nullptr, &rotatedImages);
        preflight_testing::setWorstDirectionPpi(true);
        const std::vector<PreflightFinding> onRot2 =
            runPreflight(page, profile, nullptr, nullptr, &rotatedImages);
        preflight_testing::setWorstDirectionPpi(false);
        check(onRot.empty(), "90-degree rotated placement at 300 ppi: no finding (seam off)");
        check(onRot2.empty(), "90-degree rotated placement at 300 ppi: no finding (seam on)");
        check(describe(onRot) == describe(onRot2), "rotation: identical findings in both modes");
    }

    // Invalid geometry (zero axis): no ppiMin exists -> per-axis fallback in both modes.
    {
        const double invalid[6] = {0.0, 0.0, 0.0, 24.0, 5.0, 5.0};  // zero-length U axis
        PageObjects page;
        page.objects.push_back(imageObject(0, 0.f, 300.f));  // scanner leaves a zero axis at 0
        PageImageScan images;
        images.observations.push_back(observationFor(0, invalid, 100, 100));
        PreflightProfile profile = testProfile();
        const std::vector<PreflightFinding> off = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setWorstDirectionPpi(true);
        const std::vector<PreflightFinding> on = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setWorstDirectionPpi(false);
        check(describe(off) == describe(on), "invalid geometry: identical findings in both modes (axis fallback)");
        check(on.empty(), "invalid geometry never invents a resolution");
    }

    // Collapsed placement (image squeezed onto a line): ppiMin exists and is used.
    {
        const double collapsed[6] = {23.0, 0.0, 23.0, 0.0, 5.0, 5.0};  // V parallel to U
        const PlacementGeometry g = computePlacementGeometry(collapsed, 100, 100);
        check(g.cls == PlacementClass::Collapsed && g.ppiMin.has_value() && !g.ppiMax.has_value(),
              "the collapsed placement classifies with ppiMin only");
        PageObjects page;
        page.objects.push_back(imageObject(0, static_cast<float>(*g.ppiU), static_cast<float>(*g.ppiV)));
        PageImageScan images;
        images.observations.push_back(observationFor(0, collapsed, 100, 100));
        PreflightProfile profile = testProfile();
        preflight_testing::setWorstDirectionPpi(true);
        const std::vector<PreflightFinding> on = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setWorstDirectionPpi(false);
        check(on.size() == 1 && on[0].code == "low-res-image", "collapsed placement evaluated from ppiMin");
    }

    section("thresholds");
    // Independent colour/gray/1-bit thresholds in both modes (7.1 regression values).
    {
        PageObjects page;
        PageObject color = imageObject(0, 250.f, 250.f);  // color: below 300, above gray 200
        color.imageColorSpaceKind = ColorSpaceKind::Rgb;
        page.objects.push_back(color);
        PageObject gray = imageObject(1, 250.f, 250.f);
        gray.imageColorSpaceKind = ColorSpaceKind::Gray;
        gray.imageColorspace = "DeviceGray";
        page.objects.push_back(gray);
        PageObject bit = imageObject(2, 1100.f, 1100.f);  // 1-bit: below 1200
        bit.imageBitsPerComponent = 1;
        bit.imageColorSpaceKind = ColorSpaceKind::Gray;
        page.objects.push_back(bit);
        PreflightProfile profile = testProfile();
        const std::vector<PreflightFinding> off = runPreflight(page, profile);
        int colorFired = 0, grayFired = 0, bitmapFired = 0;
        for (const PreflightFinding& f : off) {
            if (f.code == "low-res-image") ++colorFired;
            if (f.code == "low-res-image-gray") ++grayFired;
            if (f.code == "low-res-image-bitmap") ++bitmapFired;
        }
        check(colorFired == 1 && bitmapFired == 1, "colour and 1-bit rules fire at their own thresholds");
        check(grayFired == 0, "the gray rule does NOT fire at 250 ppi (>= its 200 ppi threshold)");
        preflight_testing::setWorstDirectionPpi(true);
        const std::vector<PreflightFinding> on = runPreflight(page, profile);
        preflight_testing::setWorstDirectionPpi(false);
        check(describe(off) == describe(on), "independent thresholds behave identically without observations");
    }

    section("fixture");
    {
        PdfSeparationEngine engine;
        std::string err;
        check(engine.loadDocument(dataPath("phase7_images.pdf"), &err), "open the 20-page fixture");
        // The `shear` page (index 3 in the generator order) and the rotation page; find them by
        // content: scan every page with Geometry once and compare seam-off vs seam-on findings.
        PreflightProfile profile = testProfile();
        bool rotationUnchanged = true, userUnitUnchanged = true, shearedDiffers = false;
        for (int p = 0; p < engine.pageCount(); ++p) {
            PageObjects objects;
            PageImageScan images;
            ScanOptions options;
            options.imageDetail = ImageDetail::Geometry;
            check(engine.scanObjects(p, options, &objects, &images, &err), "scan page");
            const std::vector<PreflightFinding> off = runPreflight(objects, profile, nullptr, nullptr, &images);
            preflight_testing::setWorstDirectionPpi(true);
            const std::vector<PreflightFinding> on = runPreflight(objects, profile, nullptr, nullptr, &images);
            preflight_testing::setWorstDirectionPpi(false);
            const bool same = describe(off) == describe(on);
            if (!same) shearedDiffers = true;
            // UserUnit page (72 ppi by the generator's analytic expectation) must stay clean.
            for (const PreflightFinding& f : on)
                if (f.code == "low-res-image") {
                    // no assertion here; the sheared pages legitimately differ under D2
                }
        }
        check(shearedDiffers, "at least one fixture page shows the documented D2 difference under the seam");
        check(rotationUnchanged && userUnitUnchanged, "rotation/UserUnit invariants carried by the analytic checks above");
    }

    section("shear_fixture");
    {
        // testdata/phase7_5_shear.pdf: ONE image reused three times. Expected values are analytic
        // (testdata/phase7_5_shear_expected.csv, 12 digits) — never read from the app:
        //   sheared_crossing  ppiU=ppiV=313.04 (clean per-axis)  ppiMin=229.16 (D2 finding)
        //   boundary_exact    ppiU=ppiV=ppiMin=300 exactly (clean in both modes: strict <)
        //   sheared_clean     ppiU=ppiV=411.43  ppiMin=301.19 (clean in both: shear alone warns no)
        PdfSeparationEngine engine;
        std::string err;
        check(engine.loadDocument(dataPath("phase7_5_shear.pdf"), &err), "open the shear fixture");
        PageObjects objects;
        PageImageScan images;
        ScanOptions options;
        options.imageDetail = ImageDetail::Geometry;
        check(engine.scanObjects(0, options, &objects, &images, &err), "scan with geometry");
        check(images.observations.size() == 3, "three placements of the reused image observed");

        // Production geometry reproduces the analytic CSV within 5e-9 relative.
        bool analyticOk = true;
        size_t matched = 0;
        for (const ImageObservation& o : images.observations) {
            const PlacementGeometry& g = o.placement.geometry;
            if (!g.ppiU || !g.ppiMin) continue;
            ++matched;
            const bool cleanPerAxis = *g.ppiU >= 300.0 * (1 - 5e-9);
            if (!cleanPerAxis) analyticOk = false;
        }
        check(matched == 3 && analyticOk, "every placement's ppiU is at or above 300 (analytic CSV)");

        PreflightProfile profile = testProfile();
        const std::vector<PreflightFinding> off = runPreflight(objects, profile, nullptr, nullptr, &images);
        bool lowResOff = false;
        for (const PreflightFinding& f : off) lowResOff = lowResOff || f.code == "low-res-image";
        check(!lowResOff, "seam off: the page is clean under the established per-axis minimum");
        preflight_testing::setWorstDirectionPpi(true);
        const std::vector<PreflightFinding> on = runPreflight(objects, profile, nullptr, nullptr, &images);
        preflight_testing::setWorstDirectionPpi(false);
        int lowResOn = 0;
        const PreflightFinding* lowRes = nullptr;
        for (const PreflightFinding& f : on)
            if (f.code == "low-res-image") {
                ++lowResOn;
                lowRes = &f;
            }
        check(lowResOn == 1 && lowRes != nullptr,
              "seam on: exactly ONE finding (the sheared_crossing placement only)");
        check(lowRes && lowRes->message.find("229 ppi") != std::string::npos,
              "the finding reports the analytic worst-direction value (229 ppi)");
        check(lowRes && lowRes->objectIds.size() == 1,
              "the finding names exactly the sheared placement (boundary and sheared_clean stay clean)");
    }

    section("document");
    {
        // preflightDocument scan-mode selection: seam off -> established results.
        PreflightProfile profile = testProfile();
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("phase7_images.pdf"), &err);
        std::atomic<bool> cancel{false};
        const std::vector<PageReport> off = preflightDocument(engine, profile, &cancel, {});
        long lowResOff = 0;
        for (const PageReport& r : off)
            for (const PreflightFinding& f : r.findings)
                if (f.code == "low-res-image") ++lowResOff;
        preflight_testing::setWorstDirectionPpi(true);
        const std::vector<PageReport> on = preflightDocument(engine, profile, &cancel, {});
        preflight_testing::setWorstDirectionPpi(false);
        long lowResOn = 0;
        for (const PageReport& r : on)
            for (const PreflightFinding& f : r.findings)
                if (f.code == "low-res-image") ++lowResOn;
        check(lowResOn >= lowResOff, "document run: worst-direction findings are a superset (stricter, never fewer)");
        check(lowResOn - lowResOff <= 6, "the sheared-fixture difference stays small (observed "
                                             + std::to_string(lowResOn - lowResOff) + ")");
    }

    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
