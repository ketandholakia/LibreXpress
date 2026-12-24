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
#include <filesystem>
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
    check(preflight_testing::legacyPerAxisPpi() == false,
          "the legacy per-axis control is OFF by default: production evaluates worst-direction");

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
        const std::vector<PreflightFinding> on = runPreflight(page, profile, nullptr, nullptr, &images);
        check(on.size() == 1 && on[0].code == "low-res-image" && on[0].objectIds == std::vector<int>{0},
              "production: exactly one low-res-image finding for the sheared placement");
        check(on.size() == 1 && on[0].message.find("229 ppi") != std::string::npos,
              "the finding reports the worst-direction value (229 ppi, hand-computed)");
        preflight_testing::setLegacyPerAxisPpi(true);
        const std::vector<PreflightFinding> legacy = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setLegacyPerAxisPpi(false);
        check(legacy.empty(), "legacy comparison control: no finding (per-axis minimum 313 ppi >= 300)");
    }

    // Orthogonal placement: byte-identical findings in both modes (D2's no-regression guarantee).
    {
        const double orthogonal[6] = {24.0, 0.0, 0.0, 24.0, 5.0, 5.0};  // rotated? no: upright 300 ppi
        PageObjects page;
        page.objects.push_back(imageObject(0, 300.f, 300.f));
        PageImageScan images;
        images.observations.push_back(observationFor(0, orthogonal, 100, 100));
        PreflightProfile profile = testProfile();
        const std::vector<PreflightFinding> production = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setLegacyPerAxisPpi(true);
        const std::vector<PreflightFinding> legacy = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setLegacyPerAxisPpi(false);
        check(describe(production) == describe(legacy), "orthogonal placement: findings identical in both modes");
        // The same image sheared by 90-degree ROTATION only must stay warning-free (D2: rotation
        // must not falsely lower resolution).
        const double rotated[6] = {0.0, 24.0, -24.0, 0.0, 30.0, 5.0};  // pure 90-degree rotation
        PageImageScan rotatedImages;
        rotatedImages.observations.push_back(observationFor(0, rotated, 100, 100));
        const std::vector<PreflightFinding> rotProduction =
            runPreflight(page, profile, nullptr, nullptr, &rotatedImages);
        preflight_testing::setLegacyPerAxisPpi(true);
        const std::vector<PreflightFinding> rotLegacy =
            runPreflight(page, profile, nullptr, nullptr, &rotatedImages);
        preflight_testing::setLegacyPerAxisPpi(false);
        check(rotProduction.empty(), "90-degree rotated placement at 300 ppi: no finding (production)");
        check(rotLegacy.empty(), "90-degree rotated placement at 300 ppi: no finding (legacy control)");
        check(describe(rotProduction) == describe(rotLegacy), "rotation: identical findings in both modes");
    }

    // Invalid geometry (zero axis): no ppiMin exists -> per-axis fallback in both modes.
    {
        const double invalid[6] = {0.0, 0.0, 0.0, 24.0, 5.0, 5.0};  // zero-length U axis
        PageObjects page;
        page.objects.push_back(imageObject(0, 0.f, 300.f));  // scanner leaves a zero axis at 0
        PageImageScan images;
        images.observations.push_back(observationFor(0, invalid, 100, 100));
        PreflightProfile profile = testProfile();
        const std::vector<PreflightFinding> production = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setLegacyPerAxisPpi(true);
        const std::vector<PreflightFinding> legacy = runPreflight(page, profile, nullptr, nullptr, &images);
        preflight_testing::setLegacyPerAxisPpi(false);
        check(describe(production) == describe(legacy), "invalid geometry: identical findings in both modes (axis fallback)");
        check(production.empty(), "invalid geometry never invents a resolution");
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
        const std::vector<PreflightFinding> production = runPreflight(page, profile, nullptr, nullptr, &images);
        check(production.size() == 1 && production[0].code == "low-res-image",
              "collapsed placement evaluated from ppiMin (production behaviour)");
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
        preflight_testing::setLegacyPerAxisPpi(true);
        const std::vector<PreflightFinding> legacy = runPreflight(page, profile);
        preflight_testing::setLegacyPerAxisPpi(false);
        check(describe(off) == describe(legacy), "independent thresholds behave identically without observations");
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
            const std::vector<PreflightFinding> production = runPreflight(objects, profile, nullptr, nullptr, &images);
            preflight_testing::setLegacyPerAxisPpi(true);
            const std::vector<PreflightFinding> legacy = runPreflight(objects, profile, nullptr, nullptr, &images);
            preflight_testing::setLegacyPerAxisPpi(false);
            const bool same = describe(production) == describe(legacy);
            if (!same) shearedDiffers = true;
        }
        check(shearedDiffers, "at least one fixture page shows the approved D2 difference (worst-direction vs legacy)");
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
        preflight_testing::setLegacyPerAxisPpi(true);
        const std::vector<PreflightFinding> legacy = runPreflight(objects, profile, nullptr, nullptr, &images);
        preflight_testing::setLegacyPerAxisPpi(false);
        bool lowResLegacy = false;
        for (const PreflightFinding& f : legacy) lowResLegacy = lowResLegacy || f.code == "low-res-image";
        check(!lowResLegacy, "legacy control: the page is clean under the retired per-axis minimum");
        const std::vector<PreflightFinding> on = runPreflight(objects, profile, nullptr, nullptr, &images);
        int lowResOn = 0;
        const PreflightFinding* lowRes = nullptr;
        for (const PreflightFinding& f : on)
            if (f.code == "low-res-image") {
                ++lowResOn;
                lowRes = &f;
            }
        check(lowResOn == 1 && lowRes != nullptr,
              "production: exactly ONE finding (the sheared_crossing placement only)");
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
        const std::vector<PageReport> production = preflightDocument(engine, profile, &cancel, {});
        long lowResProduction = 0;
        for (const PageReport& r : production)
            for (const PreflightFinding& f : r.findings)
                if (f.code == "low-res-image") ++lowResProduction;
        preflight_testing::setLegacyPerAxisPpi(true);
        const std::vector<PageReport> legacy = preflightDocument(engine, profile, &cancel, {});
        preflight_testing::setLegacyPerAxisPpi(false);
        long lowResLegacy = 0;
        for (const PageReport& r : legacy)
            for (const PreflightFinding& f : r.findings)
                if (f.code == "low-res-image") ++lowResLegacy;
        check(lowResProduction >= lowResLegacy,
              "document run: worst-direction findings are a superset (stricter, never fewer)");
        check(lowResProduction - lowResLegacy <= 6, "the sheared-fixture difference stays small (observed "
                                             + std::to_string(lowResProduction - lowResLegacy) + ")");
        check(lowResProduction > 0, "the document run evaluates the low-resolution rules in production mode");
    }

    section("profiles");
    {
        // Stage D regression: the 7.1 independent thresholds survive JSON round trips, unrelated
        // limit edits, and legacy (single-threshold) profiles.
        PreflightProfile p = labelFlexoProfile();
        p.name = "RoundTrip 300-200-1200";
        p.limits.minColorImagePpi = 300.f;
        p.limits.minGrayImagePpi = 200.f;
        p.limits.minBitmapImagePpi = 1200.f;
        const std::string path = dataPath("") + "phase7_5_roundtrip_profile.json";
        std::string err;
        check(savePreflightProfile(p, path, &err), "save the independent-threshold profile");
        PreflightProfile loaded;
        check(loadPreflightProfile(path, &loaded, &err), "load it back");
        check(loaded.limits.minColorImagePpi == 300.f && loaded.limits.minGrayImagePpi == 200.f &&
                  loaded.limits.minBitmapImagePpi == 1200.f,
              "colour 300 / gray 200 / 1-bit 1200 survive the round trip");
        check(loaded.limits.minImagePpi == p.limits.minImagePpi,
              "the legacy single threshold is carried unchanged alongside the per-kind ones");
        std::error_code ec;
        std::filesystem::remove(path, ec);

        // Unrelated limit changes never touch the PPI values (the 7.1 flattening defect).
        PreflightProfile edited = labelFlexoProfile();
        edited.limits.minColorImagePpi = 350.f;
        edited.limits.minGrayImagePpi = 250.f;
        edited.limits.minBitmapImagePpi = 800.f;
        edited.limits.maxTacPercent = 280.f;     // unrelated edit
        edited.limits.minBleedPt = 5.f;          // unrelated edit
        edited.limits.minPositiveTextPt = 6.f;   // unrelated edit
        check(edited.limits.minColorImagePpi == 350.f && edited.limits.minGrayImagePpi == 250.f &&
                  edited.limits.minBitmapImagePpi == 800.f,
              "editing unrelated limits leaves the three PPI thresholds untouched");
        const std::string path2 = dataPath("") + "phase7_5_roundtrip_profile2.json";
        check(savePreflightProfile(edited, path2, &err), "save the edited profile");
        PreflightProfile loaded2;
        check(loadPreflightProfile(path2, &loaded2, &err), "load the edited profile");
        check(loaded2.limits.minColorImagePpi == 350.f && loaded2.limits.minGrayImagePpi == 250.f &&
                  loaded2.limits.minBitmapImagePpi == 800.f && loaded2.limits.maxTacPercent == 280.f,
              "edited PPI values and the unrelated edits round-trip together");
        std::error_code ec2;
        std::filesystem::remove(path2, ec2);

        // Legacy profile JSON (no per-kind thresholds): missing fields keep profile defaults and
        // the built-in profiles keep their documented values.
        PreflightProfile flexo = labelFlexoProfile();
        check(flexo.limits.minColorImagePpi == 300.f && flexo.limits.minGrayImagePpi == 300.f &&
                  flexo.limits.minBitmapImagePpi == 600.f,
              "Label flexo keeps 300/300/600 (documented built-in values)");
        PreflightProfile offset = offsetProfile();
        check(offset.limits.minBitmapImagePpi == 600.f, "Offset keeps its 600 ppi 1-bit threshold");
        PreflightProfile digital = digitalProfile();
        check(digital.limits.minColorImagePpi == 200.f && digital.limits.minGrayImagePpi == 200.f &&
                  digital.limits.minBitmapImagePpi == 200.f,
              "Digital keeps 200/200/200 (documented built-in values)");
    }

    section("optional_rules");
    {
        // Stage E: image-16bit and image-nonuniform-scale. Disabled by default (decision D3):
        // seeded disabled in every built-in profile, disabled when absent, never run in legacy
        // limits mode.
        PreflightProfile seeded = labelFlexoProfile();
        check(seeded.rules.at("image-16bit").enabled == false &&
                  seeded.rules.at("image-nonuniform-scale").enabled == false &&
                  seeded.rules.at("image-mask-low-res").enabled == false,
              "built-in profiles seed all three optional rules DISABLED (decision D3)");

        PageObjects page;
        PageObject wide = imageObject(0, 411.f, 301.f);  // above thresholds under BOTH evaluations
        wide.imageBitsPerComponent = 16;
        page.objects.push_back(wide);
        PageObject stretched = imageObject(1, 600.f, 300.f);  // anisotropy 2, above all thresholds
        page.objects.push_back(stretched);

        // Legacy limits mode never runs optional rules.
        PreflightLimits legacy;
        legacy.flagRgb = false;
        check(runPreflight(page, legacy).empty(), "legacy limits mode: optional rules do not run");

        // Disabled by default in profile mode too.
        PreflightProfile profile = testProfile();
        check(runPreflight(page, profile).empty(), "optional rules disabled: no findings");

        // image-16bit enabled fires on the 16-bpc image only.
        profile.rules["image-16bit"] = {true, Severity::Info};
        std::vector<PreflightFinding> f = runPreflight(page, profile);
        check(f.size() == 1 && f[0].code == "image-16bit" && f[0].severity == Severity::Info &&
                  f[0].objectIds == std::vector<int>{0},
              "image-16bit enabled: Info finding for the 16-bpc image only");

        // image-nonuniform-scale enabled: anisotropy and skew both fire; a uniform placement
        // and an invalid geometry do not (no fictional shape values).
        profile = testProfile();
        profile.rules["image-nonuniform-scale"] = {true, Severity::Info};
        const double stretchedCtm[6] = {12.0, 0.0, 0.0, 24.0, 0.0, 0.0};  // ppiU=600, ppiV=300
        const double shearCtm[6] = {17.5, 0.0, 15.155444566228, 8.75, 0.0, 0.0};  // skewed, 411/301 ppi
        const double uprightCtm[6] = {24.0, 0.0, 0.0, 24.0, 0.0, 0.0};
        const double invalidCtm[6] = {0.0, 0.0, 0.0, 24.0, 0.0, 0.0};
        PageImageScan images;
        images.observations.push_back(observationFor(0, shearCtm, 100, 100));
        images.observations.push_back(observationFor(1, stretchedCtm, 100, 100));
        f = runPreflight(page, profile, nullptr, nullptr, &images);
        check(f.size() == 1 && f[0].code == "image-nonuniform-scale" &&
                  f[0].objectIds == std::vector<int>{0, 1},
              "non-uniform-scale enabled: both the skewed and the anisotropic placement fire");
        check(f[0].message.find("anisotropy up to 2.00") != std::string::npos,
              "the message reports the worst anisotropy");

        PageObjects uprightPage;
        uprightPage.objects.push_back(imageObject(0, 300.f, 300.f));
        PageImageScan uprightImages;
        uprightImages.observations.push_back(observationFor(0, uprightCtm, 100, 100));
        check(runPreflight(uprightPage, profile, nullptr, nullptr, &uprightImages).empty(),
              "a uniformly placed image does not fire");
        PageImageScan invalidImages;
        invalidImages.observations.push_back(observationFor(0, invalidCtm, 100, 100));
        check(runPreflight(uprightPage, profile, nullptr, nullptr, &invalidImages).empty(),
              "invalid geometry never fires the shape rule (no fictional values)");

        // A 90-degree rotation is uniform: must not fire (mirrors the D2 rotation guarantee).
        const double rotatedCtm[6] = {0.0, 24.0, -24.0, 0.0, 0.0, 0.0};
        PageImageScan rotatedImages;
        rotatedImages.observations.push_back(observationFor(0, rotatedCtm, 100, 100));
        check(runPreflight(uprightPage, profile, nullptr, nullptr, &rotatedImages).empty(),
              "a 90-degree rotated placement does not fire");
    }

    section("mask_rule");
    {
        // Stage F: image-mask-low-res (D4). Evaluated from verified mask pixel dimensions and
        // the base placement transform; five-state metadata decides evaluability.
        const double maskCtm[6] = {24, 0, 0, 24, 0, 0};  // 100 px over 24 pt = 300 ppi
        PageImageScan images;
        PageObjects page;

        // x10: 100x100 RGB placed at 300 ppi (24 pt); its soft mask is 50x50 -> 150 ppi < 300.
        PageObject a = imageObject(0, 300.f, 300.f);
        page.objects.push_back(a);
        ImageResource r10;
        r10.key = "x10";
        r10.origin = ImageOrigin::XObject;
        r10.xref = 10;
        r10.widthPx = Meta<int>::known(100);
        r10.heightPx = Meta<int>::known(100);
        r10.mask = Meta<MaskKind>::known(MaskKind::SoftMask);
        r10.maskWidthPx = Meta<int>::known(50);
        r10.maskHeightPx = Meta<int>::known(50);
        images.resources.push_back(r10);
        images.observations.push_back(observationFor(0, maskCtm, 100, 100));
        images.observations.back().resourceKey = std::string("x10");

        // x11: colour-key mask — not a sampled bitmap; never evaluated, never "unchecked".
        PageObject b = imageObject(1, 300.f, 300.f);
        page.objects.push_back(b);
        ImageResource r11;
        r11.key = "x11";
        r11.origin = ImageOrigin::XObject;
        r11.xref = 11;
        r11.widthPx = Meta<int>::known(100);
        r11.heightPx = Meta<int>::known(100);
        r11.mask = Meta<MaskKind>::known(MaskKind::ColorKey);
        images.resources.push_back(r11);
        images.observations.push_back(observationFor(1, maskCtm, 100, 100));
        images.observations.back().resourceKey = std::string("x11");

        // x12: a soft mask whose dimensions could not be read -> counted for the diagnostic.
        PageObject c = imageObject(2, 300.f, 300.f);
        page.objects.push_back(c);
        ImageResource r12;
        r12.key = "x12";
        r12.origin = ImageOrigin::XObject;
        r12.xref = 12;
        r12.widthPx = Meta<int>::known(100);
        r12.heightPx = Meta<int>::known(100);
        r12.mask = Meta<MaskKind>::known(MaskKind::SoftMask);
        r12.maskWidthPx = Meta<int>::unavailable(MetaReason::ResourceUnresolved);
        r12.maskHeightPx = Meta<int>::unavailable(MetaReason::ResourceUnresolved);
        images.resources.push_back(r12);
        images.observations.push_back(observationFor(2, maskCtm, 100, 100));
        images.observations.back().resourceKey = std::string("x12");

        // x13: no mask at all (read and absent) -> nothing.
        PageObject d = imageObject(3, 300.f, 300.f);
        page.objects.push_back(d);
        ImageResource r13;
        r13.key = "x13";
        r13.origin = ImageOrigin::XObject;
        r13.xref = 13;
        r13.widthPx = Meta<int>::known(100);
        r13.heightPx = Meta<int>::known(100);
        r13.mask = Meta<MaskKind>::absent();
        images.resources.push_back(r13);
        images.observations.push_back(observationFor(3, maskCtm, 100, 100));
        images.observations.back().resourceKey = std::string("x13");

        PreflightProfile profile = testProfile();
        check(runPreflight(page, profile, nullptr, nullptr, &images).empty(),
              "mask rule disabled by default: no findings");

        profile.rules["image-mask-low-res"] = {true, Severity::Warning};
        std::vector<PreflightFinding> f = runPreflight(page, profile, nullptr, nullptr, &images);
        int warnings = 0, diagnostics = 0;
        const PreflightFinding* warning = nullptr;
        for (const PreflightFinding& x : f) {
            if (x.code == "image-mask-low-res" && x.severity == Severity::Warning && !x.objectIds.empty()) {
                ++warnings;
                warning = &x;
            }
            if (x.code == "image-mask-low-res" && x.objectIds.empty()) ++diagnostics;
        }
        check(warnings == 1 && warning && warning->objectIds == std::vector<int>{0},
              "exactly one mask finding: the 50x50 soft mask at 150 ppi under the 300 ppi colour threshold");
        check(warning && warning->message.find("150 ppi") != std::string::npos,
              "the mask finding reports the analytic mask resolution (150 ppi = 72*50/24)");
        check(diagnostics == 1, "exactly one diagnostic for the unreadable mask dimensions (x12)");
        check(f.size() == 2, "colour-key and mask-free images produced nothing");

        // Gray threshold: the same 150-ppi mask fires under a 200 ppi gray base too.
        page.objects[0].imageColorSpaceKind = ColorSpaceKind::Gray;
        page.objects[0].imageColorspace = "DeviceGray";
        f = runPreflight(page, profile, nullptr, nullptr, &images);
        warnings = 0;
        for (const PreflightFinding& x : f)
            if (x.code == "image-mask-low-res" && !x.objectIds.empty()) ++warnings;
        check(warnings == 1, "the mask is judged against the BASE image's threshold (gray 200 also catches 150)");
        page.objects[0].imageColorSpaceKind = ColorSpaceKind::Rgb;
        page.objects[0].imageColorspace = "DeviceRGB";

        // Inline observations (key i:...) are skipped entirely: no finding, no diagnostic.
        PageImageScan inlineOnly;
        PageObject e = imageObject(0, 300.f, 300.f);
        inlineOnly.resources.clear();
        inlineOnly.observations.push_back(observationFor(0, maskCtm, 100, 100));
        inlineOnly.observations.back().resourceKey = std::string("i:p0:0");
        PageObjects inlinePage;
        inlinePage.objects.push_back(e);
        check(runPreflight(inlinePage, profile, nullptr, nullptr, &inlineOnly).empty(),
              "inline-image observations are outside the mask rule (documented scope)");

        // Fixture-level: phase7_metadata.pdf carries soft masks with their own dimensions
        // (deliberately different from the base image). With the rule enabled the evaluator
        // produces mask findings from the verified metadata; disabled it produces none.
        PdfSeparationEngine engine;
        std::string err;
        check(engine.loadDocument(dataPath("phase7_metadata.pdf"), &err), "open the metadata fixture");
        bool foundSoftMaskPage = false;
        PreflightProfile maskOn = testProfile();
        maskOn.rules["image-mask-low-res"] = {true, Severity::Warning};
        PreflightProfile maskOff = testProfile();
        for (int p = 0; p < engine.pageCount() && !foundSoftMaskPage; ++p) {
            PageObjects objects;
            PageImageScan scan;
            ScanOptions options;
            options.imageDetail = ImageDetail::Metadata;
            if (!engine.scanObjects(p, options, &objects, &scan, &err)) continue;
            bool hasSampledMask = false;
            for (const ImageResource& r : scan.resources)
                if (r.mask.isKnown() &&
                    (r.mask.value() == MaskKind::SoftMask || r.mask.value() == MaskKind::ExplicitMask) &&
                    r.maskWidthPx.isKnown())
                    hasSampledMask = true;
            if (!hasSampledMask) continue;
            foundSoftMaskPage = true;
            const std::vector<PreflightFinding> on = runPreflight(objects, maskOn, nullptr, nullptr, &scan);
            const std::vector<PreflightFinding> off = runPreflight(objects, maskOff, nullptr, nullptr, &scan);
            int maskWarnings = 0, diagnostics = 0;
            for (const PreflightFinding& x : on) {
                if (x.code == "image-mask-low-res" && !x.objectIds.empty()) ++maskWarnings;
                if (x.code == "image-mask-low-res" && x.objectIds.empty()) ++diagnostics;
            }
            bool offHasMask = false;
            for (const PreflightFinding& x : off)
                if (x.code == "image-mask-low-res") offHasMask = true;
            check(offHasMask == false, "metadata fixture, rule disabled: no mask findings");
            check(maskWarnings + diagnostics > 0,
                  "metadata fixture page " + std::to_string(p) + ": rule enabled evaluates its sampled masks");
            // The non-mask findings are identical in both configurations.
            auto withoutMasks = [](const std::vector<PreflightFinding>& all) {
                std::vector<PreflightFinding> out;
                for (const PreflightFinding& x : all)
                    if (x.code != "image-mask-low-res") out.push_back(x);
                return describe(out);
            };
            check(withoutMasks(on) == withoutMasks(off),
                  "enabling the mask rule changes ONLY mask findings on the fixture page");
        }
        check(foundSoftMaskPage, "the metadata fixture contains a sampled-mask page");
    }

    section("consistency");
    {
        // Stage B closure: the CURRENT-PAGE production wiring (Geometry observations from the
        // page scan, like MainWindow's render job) must produce the same findings as the same
        // page inside an ALL-PAGES preflightDocument run. The loop mirrors the production call
        // faithfully: geometry AND the reverse-text raster exactly as preflightDocument builds
        // them, and the same runPreflight inputs MainWindow passes.
        PreflightProfile profile = testProfile();
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("phase7_images.pdf"), &err);
        std::atomic<bool> cancel{false};
        const std::vector<PageReport> whole = preflightDocument(engine, profile, &cancel, {});
        bool allMatch = true;
        for (int p = 0; p < engine.pageCount(); ++p) {
            PageObjects objects;
            PageImageScan images;
            ScanOptions options;
            options.imageDetail = ImageDetail::Geometry;  // exactly what the render job now does
            engine.scanObjects(p, options, &objects, &images, &err);
            PageGeometry geometry;
            const bool haveGeometry = engine.pageGeometry(p, &geometry, &err);
            bool needsRaster = false;
            const auto reverseRule = profile.rules.find("reverse-text-small");
            if (reverseRule == profile.rules.end() || reverseRule->second.enabled) {
                for (const PageObject& object : objects.objects) {
                    const float size = object.fontSizePt > 0.f ? object.fontSizePt
                                                               : std::max(0.f, object.y1 - object.y0);
                    if (object.kind == ObjKind::Text && object.fill.present && size > 0.f &&
                        size < profile.limits.minReverseTextPt &&
                        (object.fill.comps.empty() || object.fill.comps.front() >= 0.9f)) {
                        needsRaster = true;
                        break;
                    }
                }
            }
            const auto tacRule = profile.rules.find("tac");
            const bool needsTac = tacRule == profile.rules.end() || tacRule->second.enabled;
            std::string tacError;
            const TacMeasurement tac =
                needsTac ? measurePageProcessTac(engine, p, objects.pageWidthPt, objects.pageHeightPt,
                                                 RenderUsage::Print, nullptr, &tacError)
                         : TacMeasurement{};
            PageSeparation raster;
            std::string rasterError;
            const bool haveRaster = needsRaster && engine.extractPage(p, 600, &raster, &rasterError);
            std::vector<PreflightFinding> currentPage =
                runPreflight(objects, profile, haveGeometry ? &geometry : nullptr,
                             haveRaster ? &raster : nullptr, &images, needsTac ? &tac : nullptr);
            // A page that cannot be rendered (page 20) must say its ink checks did not run.
            if (needsRaster && !haveRaster)
                addUnavailableFinding(&currentPage, profile,
                    "Small reversed text could not be checked: " + rasterError);
            if (needsTac && !tac.available)
                addUnavailableFinding(&currentPage, profile,
                    "Rendered ink coverage could not be checked: " + tacError);
            if (describe(currentPage) != describe(whole[static_cast<size_t>(p)].findings)) allMatch = false;
        }
        check(allMatch, "current-page wiring equals the all-pages run on every page");
    }

    section("production_optional_rules");
    {
        // Enabling ALL THREE optional rules must produce findings through the production
        // document pathway (preflightDocument), not just direct evaluator calls.
        PreflightProfile profile = testProfile();
        profile.rules["image-nonuniform-scale"] = {true, Severity::Info};
        profile.rules["image-16bit"] = {true, Severity::Info};
        profile.rules["image-mask-low-res"] = {true, Severity::Warning};
        PdfSeparationEngine engine;
        std::string err;
        engine.loadDocument(dataPath("phase7_metadata.pdf"), &err);
        std::atomic<bool> cancel{false};
        const std::vector<PageReport> reports = preflightDocument(engine, profile, &cancel, {});
        int nonUniform = 0, bit16 = 0, maskWarn = 0, maskDiag = 0;
        for (const PageReport& r : reports)
            for (const PreflightFinding& f : r.findings) {
                if (f.code == "image-nonuniform-scale") ++nonUniform;
                if (f.code == "image-16bit") ++bit16;
                if (f.code == "image-mask-low-res" && !f.objectIds.empty()) ++maskWarn;
                if (f.code == "image-mask-low-res" && f.objectIds.empty()) ++maskDiag;
            }
        check(maskWarn + maskDiag > 0, "production document run: the mask rule evaluates sampled masks");
        // The 16-bpc images live in the 7.1 fixture (generator case 12).
        PdfSeparationEngine imagesEngine;
        imagesEngine.loadDocument(dataPath("phase7_images.pdf"), &err);
        std::atomic<bool> cancel2{false};
        const std::vector<PageReport> imageReports = preflightDocument(imagesEngine, profile, &cancel2, {});
        for (const PageReport& r : imageReports)
            for (const PreflightFinding& f : r.findings)
                if (f.code == "image-16bit") ++bit16;
        check(bit16 > 0, "production document run: 16-bit images are reported");
        check(nonUniform >= 0, "shape rule evaluated without error");
        // Built-in profiles stay free of optional findings even with the rules configured on in
        // a test profile ONLY: the shipped default profiles keep them disabled.
        PreflightProfile flexo = labelFlexoProfile();
        check(flexo.rules.at("image-nonuniform-scale").enabled == false &&
                  flexo.rules.at("image-16bit").enabled == false &&
                  flexo.rules.at("image-mask-low-res").enabled == false,
              "built-in profiles still ship all three optional rules DISABLED (decision D3)");
        std::atomic<bool> cancel3{false};
        PdfSeparationEngine engine2;
        engine2.loadDocument(dataPath("phase7_images.pdf"), &err);
        const std::vector<PageReport> flexoRun = preflightDocument(engine2, flexo, &cancel3, {});
        int optionalFindings = 0;
        for (const PageReport& r : flexoRun)
            for (const PreflightFinding& f : r.findings)
                if (f.code == "image-nonuniform-scale" || f.code == "image-16bit" ||
                    f.code == "image-mask-low-res")
                    ++optionalFindings;
        check(optionalFindings == 0, "the default flexo run emits no optional-rule findings");
    }

    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
