// export_geometry_test: Phase 8.1 export types, validation, page-box geometry, units, raster sizing and page ranges.
// Pure functions only: no PDF is opened and no pixel buffer is allocated.
#include <cmath>
#include <limits>

#include "export/ExportGeometry.h"
#include "export/ExportTypes.h"
#include "export/ExportValidation.h"
#include "export_test_util.h"

using namespace pdffix::pexport;

static PageBoxData a4() {
    PageBoxData p;
    p.media = {0, 0, 595.0, 842.0};
    return p;
}

static void testTypesAndColourIndependence() {
    // ink coverage 255 = solid. Positive + MinIsBlack: solid ink is stored as 0 (dark). Positive + MinIsWhite: stored as 255 (dark).
    CHECK(storedSampleForCoverage(255, Photometric::MinIsBlack, Polarity::Positive) == 0);
    CHECK(storedSampleForCoverage(0, Photometric::MinIsBlack, Polarity::Positive) == 255);
    CHECK(storedSampleForCoverage(255, Photometric::MinIsWhite, Polarity::Positive) == 255);
    CHECK(storedSampleForCoverage(0, Photometric::MinIsWhite, Polarity::Positive) == 0);
    // Negative inverts independently of photometric
    CHECK(storedSampleForCoverage(255, Photometric::MinIsBlack, Polarity::Negative) == 255);
    CHECK(storedSampleForCoverage(255, Photometric::MinIsWhite, Polarity::Negative) == 0);
    // the four combinations round-trip for every value
    for (int p = 0; p < 2; ++p)
        for (int n = 0; n < 2; ++n)
            for (int v = 0; v < 256; ++v) {
                auto ph = p ? Photometric::MinIsWhite : Photometric::MinIsBlack;
                auto po = n ? Polarity::Negative : Polarity::Positive;
                CHECK(coverageForStoredSample(storedSampleForCoverage(static_cast<std::uint8_t>(v), ph, po), ph, po) == v);
            }
    // threshold: integer arithmetic, boundaries exact
    CHECK(thresholdIsInk(128, 50));   // 128*100=12800 >= 50*255=12750
    CHECK(!thresholdIsInk(127, 50));  // 12700 < 12750
    CHECK(thresholdIsInk(255, 100));
    CHECK(!thresholdIsInk(254, 100));
    CHECK(thresholdIsInk(3, 1));      // 300 >= 255
    CHECK(!thresholdIsInk(2, 1));     // 200 < 255
    CHECK(samplesPerPixel(TiffColorMode::CompositeCmyk) == 4 && samplesPerPixel(TiffColorMode::CompositeRgb) == 3 &&
          samplesPerPixel(TiffColorMode::Gray) == 1 && samplesPerPixel(TiffColorMode::Plates) == 1);
    // ink identity: a spot literally named "Cyan" is not the process cyan
    InkIdentity pc; pc.name = "Cyan"; pc.channel = ProcessChannel::Cyan;
    InkIdentity sc; sc.name = "Cyan";
    CHECK(!pc.sameInk(sc) && pc.sameInk(pc) && pc.isProcess() && !sc.isProcess());
    // mirror is independent of everything else and defaults off
    ExportSettings s;
    CHECK(!s.mirror.horizontal && !s.mirror.vertical);
}

static void testValidation() {
    auto good = [] {
        ExportSettings s;
        s.source.path = "a.pdf"; s.source.generation = 1;
        s.destination = {"D:\\out", "job"};
        return s;
    };
    CHECK(!hasErrors(validateSettings(good())));
    { auto s = good(); s.format = ExportFormat::VectorEps; auto v = validateSettings(s); CHECK(hasIssue(v, "format.on_hold")); }
    { auto s = good(); s.format = ExportFormat::VectorPs; CHECK(hasIssue(validateSettings(s), "format.on_hold")); }
    { auto s = good(); s.format = ExportFormat::RasterEps; CHECK(hasIssue(validateSettings(s), "format.unavailable")); }
    { auto s = good(); s.dpi = 0; CHECK(hasIssue(validateSettings(s), "dpi.range") || hasIssue(validateSettings(s), "dpi.invalid")); }
    { auto s = good(); s.dpi = std::nan(""); CHECK(hasIssue(validateSettings(s), "dpi.invalid")); }
    { auto s = good(); s.dpi = std::numeric_limits<double>::infinity(); CHECK(hasIssue(validateSettings(s), "dpi.invalid")); }
    { auto s = good(); s.dpi = 9601; CHECK(hasIssue(validateSettings(s), "dpi.range")); }
    { auto s = good(); s.dpi = 35; CHECK(hasIssue(validateSettings(s), "dpi.range")); }
    { auto s = good(); s.dpi = 9600; CHECK(!hasErrors(validateSettings(s))); }
    { auto s = good(); s.source.kind = SourceKind::AcceptedAfterPreview; CHECK(hasIssue(validateSettings(s), "source.preview_revision")); s.source.previewRevision = 3; CHECK(!hasErrors(validateSettings(s))); }
    { auto s = good(); s.source.generation = 0; CHECK(hasIssue(validateSettings(s), "source.generation")); }
    { auto s = good(); s.source.expectedSha256 = "XYZ"; CHECK(hasIssue(validateSettings(s), "source.sha256")); }
    { auto s = good(); s.source.expectedSha256 = std::string(64, 'a'); CHECK(!hasErrors(validateSettings(s))); }
    { auto s = good(); s.compression = TiffCompression::CcittG4; CHECK(hasIssue(validateSettings(s), "tiff.compression_bitdepth")); }
    { auto s = good(); s.bitDepth = TiffBitDepth::Bits1; CHECK(hasIssue(validateSettings(s), "tiff.bitdepth")); }  // composite CMYK 1-bit
    { auto s = good(); s.colorMode = TiffColorMode::Gray; s.bitDepth = TiffBitDepth::Bits1; s.compression = TiffCompression::CcittG4; CHECK(!hasErrors(validateSettings(s))); }
    { auto s = good(); s.colorMode = TiffColorMode::Gray; s.bitDepth = TiffBitDepth::Bits1; s.compression = TiffCompression::LzwPredictor; CHECK(hasIssue(validateSettings(s), "tiff.predictor_bitdepth")); }
    { auto s = good(); s.colorMode = TiffColorMode::Gray; s.bitDepth = TiffBitDepth::Bits1; s.compression = TiffCompression::CcittG4; s.thresholdPercent = 0; CHECK(hasIssue(validateSettings(s), "threshold.range")); s.thresholdPercent = 101; CHECK(hasIssue(validateSettings(s), "threshold.range")); }
    { auto s = good(); s.colorMode = TiffColorMode::Plates; CHECK(hasIssue(validateSettings(s), "tiff.layout_plates")); s.layout = TiffLayout::FilePerInk; CHECK(!hasErrors(validateSettings(s))); }
    { auto s = good(); s.layout = TiffLayout::FilePerInk; CHECK(hasIssue(validateSettings(s), "tiff.layout_composite")); }
    { auto s = good(); s.color.intent = RenderingIntent::AbsoluteColorimetric; s.color.blackPoint = BlackPointCompensation::On; CHECK(hasIssue(validateSettings(s), "color.bpc_absolute")); s.color.blackPoint = BlackPointCompensation::Off; CHECK(!hasErrors(validateSettings(s))); }
    { auto s = good(); s.color.conversion = IccConversionPolicy::ExplicitProfile; CHECK(hasIssue(validateSettings(s), "color.profile_missing")); s.color.iccProfilePath = "p.icc"; CHECK(!hasErrors(validateSettings(s))); }
    { auto s = good(); s.destination.folder.clear(); CHECK(hasIssue(validateSettings(s), "dest.folder")); }
    { auto s = good(); s.destination.baseName.clear(); CHECK(hasIssue(validateSettings(s), "dest.name")); }
    { auto s = good(); s.pages.kind = PageScopeKind::CustomRange; CHECK(hasIssue(validateSettings(s), "scope.range_empty")); }
    { auto s = good(); s.colorMode = TiffColorMode::Plates; s.layout = TiffLayout::FilePerInk; s.inks.mode = InkSelectionMode::Explicit; CHECK(hasIssue(validateSettings(s), "ink.explicit_empty")); }
    { auto s = good(); s.limits.maxBandBytes = 0; CHECK(hasIssue(validateSettings(s), "limits.invalid")); }
    // there is no overwrite switch anywhere in the settings (D4): compile-time documentation of that fact
    static_assert(sizeof(Destination) == sizeof(std::string) * 2, "Destination must contain only folder and baseName");
}

static void testArithmetic() {
    std::uint64_t r = 0;
    CHECK(checkedMul(0, ~0ULL, &r) && r == 0);
    CHECK(checkedMul(1ULL << 32, 1ULL << 31, &r) && r == (1ULL << 63));
    CHECK(!checkedMul(1ULL << 32, 1ULL << 32, &r));
    CHECK(!checkedMul(~0ULL, 2, &r));
    CHECK(checkedAdd(~0ULL - 5, 5, &r) && r == ~0ULL);
    CHECK(!checkedAdd(~0ULL, 1, &r));
}

static void testRotationAndUnits() {
    int r = 0;
    CHECK(normalizeRotation(0, &r) && r == 0);
    CHECK(normalizeRotation(90, &r) && r == 90);
    CHECK(normalizeRotation(-90, &r) && r == 270);
    CHECK(normalizeRotation(450, &r) && r == 90);
    CHECK(normalizeRotation(-360, &r) && r == 0);
    CHECK(!normalizeRotation(45, &r));
    CHECK(!normalizeRotation(1, &r));

    std::vector<ExportIssue> iss;
    EffectivePageBox b;
    // plain A4 media only
    CHECK(selectPageBox(a4(), PageBoxKind::Crop, &b, &iss));
    CHECK(std::fabs(b.widthPt - 595) < 1e-9 && std::fabs(b.heightPt - 842) < 1e-9);
    CHECK(std::fabs(b.widthMm - 595 * 25.4 / 72) < 1e-9 && std::fabs(b.heightMm - 842 * 25.4 / 72) < 1e-9);
    CHECK(b.fellBack && b.actual == PageBoxKind::Media && hasIssue(iss, "geometry.crop_absent"));  // reported
    CHECK(!b.requiresAdjustedCropBox);
    // 612 pt = 8.5 in = 215.9 mm
    PageBoxData lt; lt.media = {0, 0, 612, 792};
    iss.clear();
    CHECK(selectPageBox(lt, PageBoxKind::Media, &b, &iss) && std::fabs(b.widthMm - 215.9) < 1e-9 && std::fabs(b.heightMm - 279.4) < 1e-9);

    // non-zero origin, all boxes; rotation 90; boxes keep their own origin and dimensions
    PageBoxData p;
    p.media = {100, 200, 500, 700};
    p.hasCrop = true; p.crop = {110, 210, 470, 670};
    p.hasBleed = true; p.bleed = {120, 220, 460, 660};
    p.hasTrim = true; p.trim = {130, 230, 450, 650};
    p.hasArt = true; p.art = {150, 250, 430, 630};
    iss.clear();
    CHECK(selectPageBox(p, PageBoxKind::Media, &b, &iss) && b.widthPt == 400 && b.heightPt == 500 && b.requiresAdjustedCropBox);
    CHECK(selectPageBox(p, PageBoxKind::Crop, &b, &iss) && b.widthPt == 360 && b.heightPt == 460 && !b.requiresAdjustedCropBox && !b.fellBack);
    CHECK(selectPageBox(p, PageBoxKind::Bleed, &b, &iss) && b.widthPt == 340 && b.heightPt == 440 && !b.requiresAdjustedCropBox);
    CHECK(selectPageBox(p, PageBoxKind::Trim, &b, &iss) && b.widthPt == 320 && b.heightPt == 420);
    CHECK(selectPageBox(p, PageBoxKind::Art, &b, &iss) && b.widthPt == 280 && b.heightPt == 380);
    CHECK(b.rect.x0 == 150 && b.rect.y0 == 250);  // origin preserved, not re-based
    CHECK(!hasErrors(iss) && iss.empty());
    p.rotate = 90;
    CHECK(selectPageBox(p, PageBoxKind::Trim, &b, &iss) && b.widthPt == 420 && b.heightPt == 320 && b.rotation == 90);
    p.rotate = -90;
    CHECK(selectPageBox(p, PageBoxKind::Trim, &b, &iss) && b.widthPt == 420 && b.rotation == 270);
    p.rotate = 180;
    CHECK(selectPageBox(p, PageBoxKind::Trim, &b, &iss) && b.widthPt == 320 && b.heightPt == 420);

    // UserUnit applied once; rotation + UserUnit together (200x300 units, UserUnit 2, rotate 90 -> 600 x 400 pt)
    PageBoxData u; u.media = {0, 0, 200, 300}; u.userUnit = 2; u.hasCrop = true; u.crop = u.media;
    iss.clear();
    CHECK(selectPageBox(u, PageBoxKind::Crop, &b, &iss) && b.widthPt == 400 && b.heightPt == 600);
    u.rotate = 90;
    CHECK(selectPageBox(u, PageBoxKind::Crop, &b, &iss) && b.widthPt == 600 && b.heightPt == 400);
    CHECK(std::fabs(b.widthMm - 600 * 25.4 / 72) < 1e-9);
    u.userUnit = 0; CHECK(!selectPageBox(u, PageBoxKind::Crop, &b, &iss) && hasIssue(iss, "geometry.userunit_invalid"));
    u.userUnit = std::nan(""); CHECK(!selectPageBox(u, PageBoxKind::Crop, &b, &iss));
    u.userUnit = -1; CHECK(!selectPageBox(u, PageBoxKind::Crop, &b, &iss));
    u.userUnit = 1; u.rotate = 45; CHECK(!selectPageBox(u, PageBoxKind::Crop, &b, &iss) && hasIssue(iss, "geometry.rotate_invalid"));

    // missing Trim/Bleed/Art fall back to the CropBox and say so
    PageBoxData m; m.media = {0, 0, 300, 400}; m.hasCrop = true; m.crop = {10, 10, 290, 390};
    iss.clear();
    CHECK(selectPageBox(m, PageBoxKind::Trim, &b, &iss) && b.fellBack && b.actual == PageBoxKind::Crop && b.requested == PageBoxKind::Trim && b.widthPt == 280);
    CHECK(hasIssue(iss, "geometry.box_fallback"));
    iss.clear();
    CHECK(selectPageBox(m, PageBoxKind::Bleed, &b, &iss) && b.fellBack && hasIssue(iss, "geometry.box_fallback"));
    iss.clear();
    CHECK(selectPageBox(m, PageBoxKind::Art, &b, &iss) && b.fellBack);

    // a box beyond the MediaBox is refused
    PageBoxData o; o.media = {0, 0, 300, 400}; o.hasBleed = true; o.bleed = {-10, 0, 300, 400};
    iss.clear();
    CHECK(!selectPageBox(o, PageBoxKind::Bleed, &b, &iss) && hasIssue(iss, "geometry.box_outside_media"));
    // CropBox beyond media is clipped (PDF semantics) and flagged
    PageBoxData c; c.media = {0, 0, 300, 400}; c.hasCrop = true; c.crop = {-50, -50, 350, 450};
    iss.clear();
    CHECK(selectPageBox(c, PageBoxKind::Crop, &b, &iss) && b.cropWasClippedToMedia && b.widthPt == 300 && b.heightPt == 400);
    // reversed corners are normalised; degenerate and non-finite rejected
    PageBoxData rv; rv.media = {300, 400, 0, 0};
    iss.clear();
    CHECK(selectPageBox(rv, PageBoxKind::Media, &b, &iss) && b.widthPt == 300);
    PageBoxData dg; dg.media = {0, 0, 0, 400};
    CHECK(!selectPageBox(dg, PageBoxKind::Media, &b, &iss) && hasIssue(iss, "geometry.media_invalid"));
    PageBoxData nf; nf.media = {0, 0, std::nan(""), 10};
    CHECK(!selectPageBox(nf, PageBoxKind::Media, &b, &iss));
    PageBoxData bad; bad.media = {0, 0, 300, 400}; bad.hasTrim = true; bad.trim = {5, 5, 5, 50};
    CHECK(!selectPageBox(bad, PageBoxKind::Trim, &b, &iss) && hasIssue(iss, "geometry.box_invalid"));
    // an adjusted CropBox is needed when the bleed exceeds the crop but stays inside the media
    PageBoxData adj; adj.media = {0, 0, 400, 500}; adj.hasCrop = true; adj.crop = {20, 20, 380, 480}; adj.hasBleed = true; adj.bleed = {10, 10, 390, 490};
    iss.clear();
    CHECK(selectPageBox(adj, PageBoxKind::Bleed, &b, &iss) && b.requiresAdjustedCropBox);
}

static void testRasterSize() {
    ExportLimits L;
    RasterSize r;
    std::vector<ExportIssue> iss;
    // A4 at 300 dpi: 595.276 pt = 2480.32 px rounds OUTWARD to 2481 (841.89 pt = 3507.9 px -> 3508)
    CHECK(computeRasterSize(595.276, 841.89, 300, L, &r, &iss) && r.widthPx == 2481 && r.heightPx == 3508);
    CHECK(computeRasterSize(612, 792, 72, L, &r, &iss) && r.widthPx == 612 && r.heightPx == 792);
    // exact-multiple: 72 pt at 300 dpi is exactly 300 px; floating-point noise must not add a pixel
    CHECK(computeRasterSize(72.0 * (1 + 1e-15), 72, 300, L, &r, &iss) && r.widthPx == 300);
    CHECK(computeRasterSize(72.0, 72.0, 300, L, &r, &iss) && r.widthPx == 300 && r.heightPx == 300);
    // a real fractional pixel rounds outward
    CHECK(computeRasterSize(72.01, 72, 300, L, &r, &iss) && r.widthPx == 301);
    CHECK(computeRasterSize(0.5, 0.5, 72, L, &r, &iss) && r.widthPx == 1 && r.heightPx == 1);
    // dpi is carried unchanged; scale is uniform (same rule on both axes)
    CHECK(computeRasterSize(100, 200, 144, L, &r, &iss) && r.widthPx == 200 && r.heightPx == 400 && r.dpi == 144);
    // independent of any viewer state: calling twice yields the same
    RasterSize r2;
    computeRasterSize(100, 200, 144, L, &r2, &iss);
    CHECK(r2.widthPx == r.widthPx && r2.heightPx == r.heightPx);

    CHECK(!computeRasterSize(0, 100, 300, L, &r, &iss));
    CHECK(!computeRasterSize(100, 100, 0, L, &r, &iss));
    CHECK(!computeRasterSize(std::nan(""), 100, 300, L, &r, &iss));
    CHECK(!computeRasterSize(100, 100, std::numeric_limits<double>::infinity(), L, &r, &iss));
    iss.clear();
    // per-side limit (default 400000 px)
    CHECK(!computeRasterSize(72.0 * 500000, 72, 72, L, &r, &iss) && hasIssue(iss, "geometry.raster_side"));
    // pixel-count limit
    iss.clear();
    ExportLimits L2; L2.maxPixelsPerPage = 1000000;
    CHECK(!computeRasterSize(1001, 1000, 72, L2, &r, &iss) && hasIssue(iss, "geometry.raster_pixels"));
    CHECK(computeRasterSize(1000, 1000, 72, L2, &r, &iss));
    // 32-bit TIFF dimension overflow, detected without allocating anything
    ExportLimits big; big.maxPixelsPerSide = ~0ULL; big.maxPixelsPerPage = ~0ULL; big.maxDpi = 1e12;
    iss.clear();
    CHECK(!computeRasterSize(1.0e9, 100, 9600, big, &r, &iss) && hasIssue(iss, "geometry.raster_overflow"));
    iss.clear();
    CHECK(!computeRasterSize(100, 100, 1e12, big, &r, &iss) && hasIssue(iss, "geometry.raster_overflow"));
    // exactly the largest TIFF dimension is representable; one more is not
    iss.clear();
    CHECK(computeRasterSize(4294967295.0, 1, 72, big, &r, &iss) && r.widthPx == 4294967295u);
    CHECK(computeRasterSize(4294967295.0, 4294967295.0, 72, big, &r, &iss) && r.heightPx == 4294967295u);  // 1.8e19 px, product still fits uint64
    CHECK(!computeRasterSize(4294967296.0, 1, 72, big, &r, &iss));
}

static std::vector<int> pages(const std::string& t, int n, bool* ok, std::vector<ExportIssue>* iss) {
    std::vector<int> v;
    *ok = parsePageRange(t, n, &v, iss);
    return v;
}

static void testPageRanges() {
    bool ok;
    std::vector<ExportIssue> iss;
    using V = std::vector<int>;
    CHECK((pages("1", 10, &ok, &iss) == V{0}) && ok);
    CHECK((pages("3", 10, &ok, &iss) == V{2}) && ok);
    CHECK((pages("2-4", 10, &ok, &iss) == V{1, 2, 3}) && ok);
    CHECK((pages("1,3,5", 10, &ok, &iss) == V{0, 2, 4}) && ok);
    CHECK((pages("1-3,7,9-10", 10, &ok, &iss) == V{0, 1, 2, 6, 8, 9}) && ok);
    CHECK((pages(" 1 - 3 , 5 ", 10, &ok, &iss) == V{0, 1, 2, 4}) && ok);
    CHECK((pages("8-", 10, &ok, &iss) == V{7, 8, 9}) && ok);          // open-ended
    CHECK((pages("10-", 10, &ok, &iss) == V{9}) && ok);
    CHECK((pages("1-", 3, &ok, &iss) == V{0, 1, 2}) && ok);
    CHECK((pages("2-3,7-", 9, &ok, &iss) == V{1, 2, 6, 7, 8}) && ok);
    CHECK((pages("5-5", 10, &ok, &iss) == V{4}) && ok);
    // ordering and duplicates: ascending document order, each page once, with a warning
    iss.clear();
    CHECK((pages("3,1,3,2-3", 10, &ok, &iss) == V{0, 1, 2}) && ok && hasIssue(iss, "scope.range_normalized") && !hasErrors(iss));
    iss.clear();
    CHECK((pages("5,4", 10, &ok, &iss) == V{3, 4}) && ok && hasIssue(iss, "scope.range_normalized"));
    iss.clear();
    CHECK((pages("1,2,3", 10, &ok, &iss) == V{0, 1, 2}) && ok && !hasIssue(iss, "scope.range_normalized"));
    iss.clear();
    CHECK((pages("1-5,3-7", 10, &ok, &iss) == V{0, 1, 2, 3, 4, 5, 6}) && ok && hasIssue(iss, "scope.range_normalized"));
    // errors
    const char* bad[] = {"", " ", ",", "1,", ",1", "1,,2", "a", "1a", "1-2-3", "-3", "1 2", "1;2", "5-3", "0", "0-3", "1-0", "--", "1--3", "1-,", "x-3"};
    for (auto t : bad) {
        iss.clear();
        V v = pages(t, 10, &ok, &iss);
        CHECK_MSG(!ok && v.empty() && hasErrors(iss), t);
    }
    iss.clear(); pages("11", 10, &ok, &iss); CHECK(!ok && hasIssue(iss, "scope.range_out_of_bounds"));
    iss.clear(); pages("1-11", 10, &ok, &iss); CHECK(!ok && hasIssue(iss, "scope.range_out_of_bounds"));
    iss.clear(); pages("11-", 10, &ok, &iss); CHECK(!ok && hasIssue(iss, "scope.range_out_of_bounds"));
    iss.clear(); pages("5-3", 10, &ok, &iss); CHECK(!ok && hasIssue(iss, "scope.range_reversed"));
    iss.clear(); pages("1", 0, &ok, &iss); CHECK(!ok && hasIssue(iss, "scope.no_pages"));
    iss.clear(); pages("1234567890", 10, &ok, &iss); CHECK(!ok);  // > 9 digits
    iss.clear(); pages("999999999", 10, &ok, &iss); CHECK(!ok && hasIssue(iss, "scope.range_out_of_bounds"));
    // a huge request is rejected before any expansion (no allocation proportional to the number)
    iss.clear(); pages("1-999999999", 10, &ok, &iss); CHECK(!ok);

    // resolvePages
    ExportLimits L;
    V out;
    iss.clear();
    PageScope all; all.kind = PageScopeKind::AllPages;
    CHECK(resolvePages(all, 4, L, &out, &iss) && out == V({0, 1, 2, 3}));
    PageScope cur; cur.kind = PageScopeKind::CurrentPage; cur.currentPageIndex = 2;
    CHECK(resolvePages(cur, 4, L, &out, &iss) && out == V({2}));
    cur.currentPageIndex = 4;
    CHECK(!resolvePages(cur, 4, L, &out, &iss) && hasIssue(iss, "scope.page_out_of_range") && out.empty());
    cur.currentPageIndex = -1;
    CHECK(!resolvePages(cur, 4, L, &out, &iss));
    PageScope one; one.kind = PageScopeKind::SinglePage; one.singlePageIndex = 3;
    CHECK(resolvePages(one, 4, L, &out, &iss) && out == V({3}));
    one.singlePageIndex = 4;
    CHECK(!resolvePages(one, 4, L, &out, &iss));
    PageScope cus; cus.kind = PageScopeKind::CustomRange; cus.rangeText = "2-3";
    CHECK(resolvePages(cus, 4, L, &out, &iss) && out == V({1, 2}));
    CHECK(!resolvePages(all, 0, L, &out, &iss));
    ExportLimits few; few.maxPages = 3;
    iss.clear();
    CHECK(!resolvePages(all, 4, few, &out, &iss) && hasIssue(iss, "scope.too_many_pages") && out.empty());
}

int main() {
    testTypesAndColourIndependence();
    testValidation();
    testArithmetic();
    testRotationAndUnits();
    testRasterSize();
    testPageRanges();
    return finishTest("export_geometry_test");
}
