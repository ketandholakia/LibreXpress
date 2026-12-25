// White plate acceptance tests WP-01 to WP-21 and section 11 mutation tests.
// Specification: docs/prepress/WHITE_PLATE_SPEC.md.
// Built again with a deliberate mistake: WHITE_MUTANT names the test that must notice it, WHITE_PART the part that runs.
#include "BarcodeCheck.h"
#include "PlateShape.h"
#include "StepRepeat.h"
#include "WhitePlate.h"
#include "export/ExportFileOps.h"
#include "export_tiff_test_support.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

namespace {
using namespace pdffix;
namespace fs = std::filesystem;

constexpr double kMm = 72.0 / 25.4;
constexpr double kMmPerPt = 25.4 / 72.0;

std::string test = "setup";
int failures = 0;
std::map<std::string, int> failuresOf;

void failed(int line, const std::string& what) {
    ++failures;
    ++failuresOf[test];
    std::fprintf(stderr, "FAIL %s, line %d: %s\n", test.c_str(), line, what.c_str());
}
#define CHECK(x) do { if (!(x)) failed(__LINE__, #x); } while (0)
#define REQUIRE(x) do { if (!(x)) { failed(__LINE__, #x); std::exit(1); } } while (0)

struct Folder {
    fs::path path = fs::temp_directory_path() / ("white_plate_test_" + std::to_string(pexport::currentProcessId()));
    Folder() { fs::remove_all(path); REQUIRE(fs::create_directory(path)); }
    ~Folder() { std::error_code ignored; fs::remove_all(path, ignored); }
};

const fs::path& testFolder() {
    static const Folder folder;
    return folder.path;
}

std::string writeFile(const std::string& bytes) {
    static int number = 0;
    const auto path = testFolder() / ("wp_" + std::to_string(++number) + ".pdf");
    std::ofstream(path, std::ios::binary) << bytes;
    return path.u8string();
}

std::string nextOut(const std::string& tag = "out") {
    static int number = 0;
    return (testFolder() / (tag + "_" + std::to_string(++number) + ".pdf")).u8string();
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

bool closeTo(double a, double b, double tol) { return std::abs(a - b) <= tol; }

std::string num(double v) {
    char out[40];
    std::snprintf(out, sizeof(out), "%.4f ", v);
    return out;
}

std::string rectPdf(double x, double y, double w, double h) {
    return num(x) + num(y) + num(w) + num(h) + "re ";
}

std::string pdfPage(const std::string& content, double w = 120, double h = 100,
                    const std::string& resources = "", const std::string& extra = "") {
    tt::MiniPdf file;
    const std::string defaultRes =
        "/ColorSpace << /Cut " + tt::sepCs("Die Cut", "0 1 0 0") +
        " /Brand " + tt::sepCs("Brand Blue", "1 0.5 0 0") + " >> "
        "/ExtGState << /OP << /OP true /op true /OPM 1 >> /NO << /OP false /op false /OPM 0 >> >> "
        "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
    file.page(content, resources.empty() ? defaultRes : resources,
              "/MediaBox [0 0 " + num(w) + num(h) + "]", extra);
    return writeFile(file.build());
}

/** Measures bounding box of a named ink plate in view points at `ppi`. */
bool plateBoundsPt(const std::string& path, int pageIndex, const std::string& inkName, double ppi,
                   uint8_t minVal, double outRect[4], uint64_t* outCount = nullptr) {
    PdfSeparationEngine eng;
    std::string err;
    if (!eng.loadDocument(path, &err)) return false;
    PageSeparation page;
    // Use extractRegionKeepingPage for exact requested scale.
    PageSeparation tiny;
    if (!eng.extractPage(pageIndex, 64, &tiny, &err, false, RenderUsage::Print)) return false;
    const double scale = ppi / 72.0;
    if (!eng.extractRegionKeepingPage(pageIndex, 0, 0, tiny.pageWidthPt, tiny.pageHeightPt,
                                      static_cast<float>(scale), &page, &err, RenderUsage::Print))
        return false;
    int idx = -1;
    for (size_t i = 0; i < page.planes.size(); ++i) {
        if (layoutInkTitle({page.planes[i].kind, page.planes[i].name, page.planes[i].rgb}) == inkName ||
            page.planes[i].name == inkName) {
            idx = static_cast<int>(i);
            break;
        }
    }
    if (idx < 0) return false;
    const auto& pix = page.planes[idx].pixels;
    int x0 = page.widthPx, y0 = page.heightPx, x1 = -1, y1 = -1;
    uint64_t count = 0;
    for (int y = 0; y < page.heightPx; ++y) {
        for (int x = 0; x < page.widthPx; ++x) {
            if (pix[static_cast<size_t>(y) * page.widthPx + x] >= minVal) {
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
                ++count;
            }
        }
    }
    if (outCount) *outCount = count;
    if (count == 0) return false;
    outRect[0] = x0 / scale;
    outRect[1] = y0 / scale;
    outRect[2] = (x1 + 1) / scale;
    outRect[3] = (y1 + 1) / scale;
    return true;
}

uint8_t sampleInkAtPt(const std::string& path, int pageIndex, const std::string& inkName, double px, double py, double ppi = 600.0) {
    PdfSeparationEngine eng;
    std::string err;
    if (!eng.loadDocument(path, &err)) return 0;
    const double scale = ppi / 72.0;
    PageSeparation page;
    if (!eng.extractRegionKeepingPage(pageIndex, static_cast<float>(std::max(0.0, px - 2.0)),
                                      static_cast<float>(std::max(0.0, py - 2.0)),
                                      static_cast<float>(px + 2.0), static_cast<float>(py + 2.0),
                                      static_cast<float>(scale), &page, &err, RenderUsage::Print))
        return 0;
    int idx = -1;
    for (size_t i = 0; i < page.planes.size(); ++i) {
        if (layoutInkTitle({page.planes[i].kind, page.planes[i].name, page.planes[i].rgb}) == inkName ||
            page.planes[i].name == inkName) {
            idx = static_cast<int>(i);
            break;
        }
    }
    if (idx < 0) return 0;
    const int sx = std::clamp(static_cast<int>((px - std::max(0.0, px - 2.0)) * scale), 0, page.widthPx - 1);
    const int sy = std::clamp(static_cast<int>((py - std::max(0.0, py - 2.0)) * scale), 0, page.heightPx - 1);
    return page.planes[idx].pixels[static_cast<size_t>(sy) * page.widthPx + sx];
}

void shapeTests() {
    test = "WP-03";
    // Circle shrunk isotropically in all directions by 4 px.
    const int s = 120;
    BitMask circle(s, s, false);
    const double cx = 60.0, cy = 60.0, r = 40.0;
    for (int y = 0; y < s; ++y)
        for (int x = 0; x < s; ++x)
            if (std::hypot(x + 0.5 - cx, y + 0.5 - cy) <= r) circle.set(x, y, true);
    const BitMask shrunk = shrinkMask(circle, 4.0);
    for (int deg = 0; deg < 360; deg += 30) {
        const double rad = deg * 3.14159265358979 / 180.0;
        double maxDist = 0;
        for (double d = 25; d < 42; d += 0.25) {
            const int x = static_cast<int>(cx + std::cos(rad) * d);
            const int y = static_cast<int>(cy + std::sin(rad) * d);
            if (shrunk.get(x, y)) maxDist = d;
        }
        CHECK(closeTo(maxDist, r - 4.0, 1.2));
    }
    // Slanted 45-degree edge check via contours.
    const auto loops = traceMaskContours(shrunk, 0.71);
    CHECK(loops.size() == 1 && loops[0].points.size() >= 8);
}

void coreBoxAndShrink() {
    test = "WP-01";
    // Red box: 30 x 20 mm at (10, 10) mm inside a 50 x 40 mm page.
    const double pw = 50 * kMm, ph = 40 * kMm;
    const std::string input = pdfPage("0 1 1 0 k " + rectPdf(10 * kMm, 10 * kMm, 30 * kMm, 20 * kMm) + "f", pw, ph);
    WhitePlateOptions o;
    o.labelPt[0] = 0; o.labelPt[1] = 0; o.labelPt[2] = pw; o.labelPt[3] = ph;
    o.shrinkMm = 0.1;
    o.inkName = "White";
    WhitePlatePlan plan;
    std::string err;
    CHECK(planWhitePlate(input, o, {}, {}, &plan, &err));
    if (!err.empty()) std::fprintf(stderr, "  err: %s\n", err.c_str());
    const std::string out = nextOut("wp01");
    CHECK(writeWhitePlate(input, out, o, plan, nullptr, {}, {}, nullptr, &err));
    if (!err.empty()) std::fprintf(stderr, "  WP-01 write err: %s\n", err.c_str());
    double b[4] = {};
    CHECK(plateBoundsPt(out, 0, "White", 1200.0, 128, b));
    // Expected: 0.1 mm smaller on each side (10.1..39.9 mm, 10.1..29.9 mm).
    CHECK(closeTo(b[0] * kMmPerPt, 10.1, 0.03));
    CHECK(closeTo(b[1] * kMmPerPt, 10.1, 0.03));
    CHECK(closeTo(b[2] * kMmPerPt, 39.9, 0.03));
    CHECK(closeTo(b[3] * kMmPerPt, 29.9, 0.03));

    test = "WP-02";
    o.shrinkMm = 0.0;
    CHECK(planWhitePlate(input, o, {}, {}, &plan, &err));
    if (!err.empty()) std::fprintf(stderr, "  WP-02 plan err: %s\n", err.c_str());
    const std::string out0 = nextOut("wp02");
    CHECK(writeWhitePlate(input, out0, o, plan, nullptr, {}, {}, nullptr, &err));
    if (!err.empty()) std::fprintf(stderr, "  WP-02 write err: %s\n", err.c_str());
    CHECK(plateBoundsPt(out0, 0, "White", 1200.0, 128, b));
    CHECK(closeTo(b[0] * kMmPerPt, 10.0, 0.03) && closeTo(b[2] * kMmPerPt, 40.0, 0.03));
    CHECK(closeTo(b[1] * kMmPerPt, 10.0, 0.03) && closeTo(b[3] * kMmPerPt, 30.0, 0.03));

    test = "WP-12";
    // Artwork goes right up to the edge of the bleed (left edge of labelPt is 5 mm, bleed is 3 mm -> area left edge is 2 mm).
    const std::string bleedPdf = pdfPage("0 1 1 0 k " + rectPdf(0, 10 * kMm, 30 * kMm, 20 * kMm) + "f", 50 * kMm, 40 * kMm);
    WhitePlateOptions ob;
    ob.labelPt[0] = 5 * kMm; ob.labelPt[1] = 5 * kMm; ob.labelPt[2] = 45 * kMm; ob.labelPt[3] = 35 * kMm;
    ob.bleedPt = 3 * kMm;  // area left edge = 2 mm
    ob.shrinkMm = 0.2;
    CHECK(planWhitePlate(bleedPdf, ob, {}, {}, &plan, &err));
    const std::string outBleed = nextOut("wp12");
    CHECK(writeWhitePlate(bleedPdf, outBleed, ob, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(plateBoundsPt(outBleed, 0, "White", 1200.0, 128, b));
    // Left edge touches bleed (2.0 mm): NO shrink! Right edge is interior (30.0 mm): shrunk by 0.2 mm -> 29.8 mm.
    CHECK(closeTo(b[0] * kMmPerPt, 2.0, 0.03));
    CHECK(closeTo(b[2] * kMmPerPt, 29.8, 0.03));

    test = "WP-13";
    // Text and patch outside label area get no white.
    const std::string outArea = pdfPage(
        "0 1 1 0 k " + rectPdf(15 * kMm, 15 * kMm, 20 * kMm, 10 * kMm) + "f "
        "1 0 0 0 k " + rectPdf(2 * kMm, 2 * kMm, 8 * kMm, 8 * kMm) + "f "
        "BT /F 10 Tf " + num(2 * kMm) + num(35 * kMm) + "Td (JOB) Tj ET",
        50 * kMm, 40 * kMm);
    WhitePlateOptions oa;
    oa.labelPt[0] = 12 * kMm; oa.labelPt[1] = 12 * kMm; oa.labelPt[2] = 38 * kMm; oa.labelPt[3] = 28 * kMm;
    oa.shrinkMm = 0.1;
    CHECK(planWhitePlate(outArea, oa, {}, {}, &plan, &err));
    const std::string out13 = nextOut("wp13");
    CHECK(writeWhitePlate(outArea, out13, oa, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(sampleInkAtPt(out13, 0, "White", 5 * kMm, 35 * kMm) == 0);
    CHECK(sampleInkAtPt(out13, 0, "White", 25 * kMm, 20 * kMm) > 200);
}

void inksAndWhiteObjects() {
    const double pw = 50 * kMm, ph = 40 * kMm;
    test = "WP-04";
    // Artwork that knocks out and artwork that overprints.
    const std::string knockOver = pdfPage(
        "1 0 0 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 20 * kMm) + "f "
        "0 1 0 0 k " + rectPdf(15 * kMm, 10 * kMm, 20 * kMm, 20 * kMm) + "f "
        "/OP gs 0 0 1 0 k " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 20 * kMm) + "f",
        pw, ph);
    WhitePlateOptions o;
    o.labelPt[2] = pw; o.labelPt[3] = ph;
    o.shrinkMm = 0.1;
    WhitePlatePlan plan;
    std::string err;
    CHECK(planWhitePlate(knockOver, o, {}, {}, &plan, &err));
    const std::string out04 = nextOut("wp04");
    CHECK(writeWhitePlate(knockOver, out04, o, plan, nullptr, {}, {}, nullptr, &err));
    if (!err.empty()) std::fprintf(stderr, "  WP-04 err: %s\n", err.c_str());
    CHECK(sampleInkAtPt(out04, 0, "White", 10 * kMm, 25 * kMm) > 200);
    CHECK(sampleInkAtPt(out04, 0, "White", 35 * kMm, 25 * kMm) > 200);

    test = "WP-05";
    // Tint (5% cyan), low tint (2% cyan), inline image, and axial shading gradient.
    const std::string tints = pdfPage(
        "0.05 0 0 0 k " + rectPdf(5 * kMm, 10 * kMm, 12 * kMm, 15 * kMm) + "f "
        "0.02 0 0 0 k " + rectPdf(20 * kMm, 10 * kMm, 10 * kMm, 15 * kMm) + "f "
        "q " + num(8 * kMm) + "0 0 " + num(15 * kMm) + num(32 * kMm) + num(10 * kMm) +
        "cm BI /W 2 /H 1 /CS /DeviceCMYK /BPC 8 /F /AHx ID FF00000000FF0000> EI Q "
        "q " + rectPdf(41 * kMm, 10 * kMm, 8 * kMm, 15 * kMm) + "W n /Sh sh Q",
        pw, ph,
        "/ColorSpace << /Cut " + tt::sepCs("Die Cut", "0 1 0 0") +
            " /Brand " + tt::sepCs("Brand Blue", "1 0.5 0 0") + " >> "
            "/Shading << /Sh << /ShadingType 2 /ColorSpace /DeviceCMYK /Coords [116 28 139 28] "
            "/Extend [true true] /Function << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0 0 0] /N 1 >> >> >>");
    CHECK(planWhitePlate(tints, o, {}, {}, &plan, &err));
    const std::string out05 = nextOut("wp05");
    CHECK(writeWhitePlate(tints, out05, o, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(sampleInkAtPt(out05, 0, "White", 11 * kMm, 22 * kMm) > 200);  // 5% gets solid white
    CHECK(sampleInkAtPt(out05, 0, "White", 25 * kMm, 22 * kMm) == 0);   // 2% gets no white
    CHECK(sampleInkAtPt(out05, 0, "White", 36 * kMm, 22 * kMm) > 200);  // image gets solid white
    CHECK(sampleInkAtPt(out05, 0, "White", 47 * kMm, 22 * kMm) > 200);  // dark end of gradient gets white
    CHECK(sampleInkAtPt(out05, 0, "White", 41.2 * kMm, 22 * kMm) == 0); // <5% end of gradient gets no white

    test = "WP-06";
    // Cut line in technical ink (Die Cut) switched off.
    const std::string cut = pdfPage(
        "1 0 0 0 k " + rectPdf(10 * kMm, 10 * kMm, 20 * kMm, 20 * kMm) + "f "
        "/Cut CS 1 SCN 1 w " + rectPdf(5 * kMm, 5 * kMm, 40 * kMm, 30 * kMm) + "S",
        pw, ph);
    o.disabledInks = {"Die Cut"};
    CHECK(planWhitePlate(cut, o, {}, {}, &plan, &err));
    const std::string out06 = nextOut("wp06");
    CHECK(writeWhitePlate(cut, out06, o, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(sampleInkAtPt(out06, 0, "White", 5 * kMm, 20 * kMm) == 0);    // cut line has no white
    CHECK(sampleInkAtPt(out06, 0, "White", 20 * kMm, 20 * kMm) > 200);  // artwork has white

    test = "WP-07";
    // Ink switched off alone (no white) and on top of another ink (gets white).
    const std::string twoInk = pdfPage(
        "1 0 0 0 k " + rectPdf(5 * kMm, 10 * kMm, 15 * kMm, 20 * kMm) + "f "
        "/Brand cs 1 scn " + rectPdf(15 * kMm, 10 * kMm, 20 * kMm, 20 * kMm) + "f",
        pw, ph);
    o.disabledInks = {"Brand Blue"};
    CHECK(planWhitePlate(twoInk, o, {}, {}, &plan, &err));
    const std::string out07 = nextOut("wp07");
    CHECK(writeWhitePlate(twoInk, out07, o, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(sampleInkAtPt(out07, 0, "White", 10 * kMm, 20 * kMm) > 200);  // Cyan alone -> white
    CHECK(sampleInkAtPt(out07, 0, "White", 30 * kMm, 20 * kMm) == 0);   // Brand Blue alone -> no white
    o.disabledInks.clear();

    test = "WP-08";
    // White box AND small white text knocking out red: must get solid white with NO gap at the edge!
    const std::string whiteText = pdfPage(
        "0 1 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 40 * kMm, 30 * kMm) + "f "
        "0 0 0 0 k " + rectPdf(15 * kMm, 15 * kMm, 15 * kMm, 10 * kMm) + "f "
        "BT /F 6 Tf " + num(8 * kMm) + num(28 * kMm) + "Td (AB) Tj ET",
        pw, ph);
    o.includeWhiteObjects = true;
    o.includeEdgeWhiteObjects = false;
    CHECK(planWhitePlate(whiteText, o, {}, {}, &plan, &err));
    CHECK(!plan.whiteObjects.empty());
    const std::string out08 = nextOut("wp08");
    CHECK(writeWhitePlate(whiteText, out08, o, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(sampleInkAtPt(out08, 0, "White", 22 * kMm, 20 * kMm) > 200);  // inside white object
    CHECK(sampleInkAtPt(out08, 0, "White", 15 * kMm, 20 * kMm) > 200);  // right at edge: no gap!

    test = "WP-09";
    // White page background touching the edge: found, touchesEdge == true, off by default.
    const std::string bgWhite = pdfPage(
        "0 0 0 0 k " + rectPdf(0, 0, pw, ph) + "f "
        "0 1 1 0 k " + rectPdf(15 * kMm, 10 * kMm, 20 * kMm, 20 * kMm) + "f",
        pw, ph);
    CHECK(planWhitePlate(bgWhite, o, {}, {}, &plan, &err));
    bool foundEdge = false;
    for (const auto& wo : plan.whiteObjects) if (wo.touchesEdge) foundEdge = true;
    CHECK(foundEdge);
    const std::string out09 = nextOut("wp09");
    CHECK(writeWhitePlate(bgWhite, out09, o, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(sampleInkAtPt(out09, 0, "White", 3 * kMm, 3 * kMm) == 0);  // background stays empty by default

    test = "WP-10";
    // Thin line narrower than 2 * shrink (0.12 mm wide, shrink 0.1 mm).
    const std::string thin = pdfPage(
        "1 0 0 0 k " + rectPdf(5 * kMm, 5 * kMm, 15 * kMm, 15 * kMm) + "f " +
        rectPdf(30 * kMm, 5 * kMm, 0.12 * kMm, 15 * kMm) + "f",
        pw, ph);
    o.shrinkMm = 0.1;
    o.smallParts = WhitePlateOptions::SmallParts::NoWhite;
    CHECK(planWhitePlate(thin, o, {}, {}, &plan, &err));
    CHECK(plan.lostParts.size() == 1);
    CHECK(!plan.warnings.empty() && contains(plan.warnings.front(), "small parts get no white"));
    const std::string out10a = nextOut("wp10a");
    CHECK(writeWhitePlate(thin, out10a, o, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(sampleInkAtPt(out10a, 0, "White", 30.06 * kMm, 25 * kMm) == 0);
    // KeepWithoutShrink keeps it.
    o.smallParts = WhitePlateOptions::SmallParts::KeepWithoutShrink;
    CHECK(planWhitePlate(thin, o, {}, {}, &plan, &err));
    const std::string out10b = nextOut("wp10b");
    CHECK(writeWhitePlate(thin, out10b, o, plan, nullptr, {}, {}, nullptr, &err));
    const uint8_t kept = sampleInkAtPt(out10b, 0, "White", 30.06 * kMm, 25 * kMm, 1200.0);
    if (kept <= 200) std::fprintf(stderr, "  WP-10 kept value=%u\n", kept);
    CHECK(kept > 200);
    o.smallParts = WhitePlateOptions::SmallParts::NoWhite;
}

void barcodesRefusalsAndGeometry() {
    test = "WP-11";
    // EAN-13 barcode: without box warns; with box fills space between bars.
    const std::string pattern = barcodePattern(FoundBarcode::Kind::Ean13, "5901234123457");
    std::string bc = "0 0 0 1 k ";
    const double mod = 0.33 * kMm;
    for (size_t i = 0, end; i < pattern.size(); i = end) {
        for (end = i; end < pattern.size() && pattern[end] == pattern[i]; ++end) {}
        if (pattern[i] == '1') bc += rectPdf(15 * kMm + i * mod, 10 * kMm, (end - i) * mod, 22.85 * kMm);
    }
    bc += "f";
    const double pw = 65 * kMm, ph = 45 * kMm;
    const std::string bcPdf = pdfPage(bc, pw, ph);
    WhitePlateOptions o;
    o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1;
    WhitePlatePlan plan;
    std::string err;
    CHECK(planWhitePlate(bcPdf, o, {}, {}, &plan, &err));
    CHECK(!plan.suggestedBarcodeBoxes.empty());
    bool hasBcWarn = false;
    for (const auto& w : plan.warnings) if (contains(w, "barcode has no white box")) hasBcWarn = true;
    CHECK(hasBcWarn);
    // Add the suggested box -> white between bars!
    o.boxesPt = plan.suggestedBarcodeBoxes;
    CHECK(planWhitePlate(bcPdf, o, {}, {}, &plan, &err));
    const std::string out11 = nextOut("wp11");
    CHECK(writeWhitePlate(bcPdf, out11, o, plan, nullptr, {}, {}, nullptr, &err));
    // Space between first and second guard bar (module 1..2).
    CHECK(sampleInkAtPt(out11, 0, "White", 15 * kMm + 1.5 * mod, ph - 20 * kMm) > 200);
    o.boxesPt.clear();

    test = "WP-14";
    // Page with non-CMYK transparency group must be refused.
    const std::string rgbGroup = pdfPage("1 0 0 0 k 10 10 50 50 re f", pw, ph, "", "/Group << /S /Transparency /CS /DeviceRGB >>");
    CHECK(!planWhitePlate(rgbGroup, o, {}, {}, &plan, &err) && contains(err, "CMYK"));
    const std::string grayGroup = pdfPage("1 0 0 0 k 10 10 50 50 re f", pw, ph, "", "/Group << /S /Transparency /CS /DeviceGray >>");
    CHECK(!planWhitePlate(grayGroup, o, {}, {}, &plan, &err) && contains(err, "CMYK"));
    // Real test file from section 6 if present.
    const fs::path realGroup = fs::path(PDFFIX_TESTDATA_DIR) / "bleed_skip_pagegroup.pdf";
    if (fs::exists(realGroup)) {
        WhitePlateOptions og;
        og.labelPt[2] = 200; og.labelPt[3] = 200;
        CHECK(!planWhitePlate(realGroup.u8string(), og, {}, {}, &plan, &err));
    }

    test = "WP-15";
    // Existing ink named White refused; already-marked page refused.
    const std::string hasWhiteInk = pdfPage("/ExistingW cs 1 scn 10 10 40 40 re f", pw, ph,
                                            "/ColorSpace << /ExistingW " + tt::sepCs("White", "0.1 0 0 0") + " >>");
    CHECK(!planWhitePlate(hasWhiteInk, o, {}, {}, &plan, &err) && contains(err, "White"));
    const std::string plain = pdfPage("1 0 0 0 k 10 10 40 40 re f", pw, ph);
    CHECK(planWhitePlate(plain, o, {}, {}, &plan, &err));
    const std::string marked = nextOut("wp15");
    CHECK(writeWhitePlate(plain, marked, o, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(!recordedWhitePlateInk(marked, 0).empty());
    CHECK(!planWhitePlate(marked, o, {}, {}, &plan, &err) && contains(err, "already has a white plate"));

    test = "WP-16";
    // All four rotations with moved CropBox + UserUnit 2.
    for (const int rotDeg : {0, 90, 180, 270}) {
        tt::MiniPdf rot;
        rot.page("0 1 1 0 k 30 30 60 40 re f", "",
                 "/MediaBox [0 0 200 160] /CropBox [10 10 170 130] /Rotate " + std::to_string(rotDeg));
        const std::string rotPdf = writeFile(rot.build());
        const bool swapped = (rotDeg % 180) != 0;
        WhitePlateOptions orot;
        orot.labelPt[0] = 0; orot.labelPt[1] = 0;
        orot.labelPt[2] = swapped ? 120 : 160;
        orot.labelPt[3] = swapped ? 160 : 120;
        orot.shrinkMm = 0.1;
        CHECK(planWhitePlate(rotPdf, orot, {}, {}, &plan, &err));
        const std::string out16 = nextOut("wp16");
        CHECK(writeWhitePlate(rotPdf, out16, orot, plan, nullptr, {}, {}, nullptr, &err));
        double b[4] = {};
        CHECK(plateBoundsPt(out16, 0, "White", 300.0, 128, b));
        CHECK(b[2] > b[0] + 10 && b[3] > b[1] + 10);
        // White must stay strictly inside the visible page bounds.
        CHECK(b[0] >= 0 && b[1] >= 0 && b[2] <= orot.labelPt[2] + 0.5 && b[3] <= orot.labelPt[3] + 0.5);
    }
    // UserUnit 2 (doubles physical size).
    {
        tt::MiniPdf uu;
        uu.page("0 1 1 0 k 20 20 60 40 re f", "", "/MediaBox [0 0 120 100] /UserUnit 2");
        const std::string uuPdf = writeFile(uu.build());
        WhitePlateOptions ouu;
        ouu.labelPt[0] = 0; ouu.labelPt[1] = 0; ouu.labelPt[2] = 240; ouu.labelPt[3] = 200;
        ouu.shrinkMm = 0.1;
        CHECK(planWhitePlate(uuPdf, ouu, {}, {}, &plan, &err));
        const std::string outUu = nextOut("wp16_uu");
        CHECK(writeWhitePlate(uuPdf, outUu, ouu, plan, nullptr, {}, {}, nullptr, &err));
        double b[4] = {};
        CHECK(plateBoundsPt(outUu, 0, "White", 300.0, 128, b));
        CHECK(closeTo(b[0], 40.0, 1.5) && closeTo(b[2], 160.0, 1.5));
    }

    test = "WP-17";
    // Page content that scales/translates and forgets to restore its graphics state.
    const std::string dirtyGs = pdfPage("0.5 0 0 0.5 10 10 cm 0 1 1 0 k 20 20 80 60 re f", 100, 100);
    WhitePlateOptions od;
    od.labelPt[2] = 100; od.labelPt[3] = 100; od.shrinkMm = 0.1;
    CHECK(planWhitePlate(dirtyGs, od, {}, {}, &plan, &err));
    const std::string out17 = nextOut("wp17");
    CHECK(writeWhitePlate(dirtyGs, out17, od, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(sampleInkAtPt(out17, 0, "White", 40, 100 - 35) > 200);

    test = "WP-18";
    // Real Form XObject, real tiling pattern, real OC layer, and real Type 3 font.
    tt::MiniPdf complexPdf;
    const int formId = complexPdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 40 30]", "1 0 0 0 k 0 0 40 30 re f");
    const int patId = complexPdf.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 10 10] /XStep 10 /YStep 10",
                                        "0 1 0 0 k 0 0 5 5 re f");
    const int glyphId = complexPdf.stream("", "1000 0 100 100 900 900 d1 100 100 800 800 re f");
    const std::string type3Font =
        "<< /Type /Font /Subtype /Type3 /FontBBox [0 0 1000 1000] "
        "/FontMatrix [0.001 0 0 0.001 0 0] /FirstChar 65 /LastChar 65 /Widths [1000] "
        "/Encoding << /Type /Encoding /Differences [65 /A] >> "
        "/CharProcs << /A " + std::to_string(glyphId) + " 0 R >> >>";
    complexPdf.page(
        "q 1 0 0 1 10 20 cm /Fm Do Q "
        "/Pattern cs /Pat scn 60 20 35 30 re f "
        "/OC /L1 BDC 0 0 1 0 k 20 60 60 20 re f EMC "
        "0 0 0 1 k BT /T3 16 Tf 100 60 Td (A) Tj ET",
        "/XObject << /Fm " + std::to_string(formId) + " 0 R >> "
        "/Pattern << /Pat " + std::to_string(patId) + " 0 R >> "
        "/Font << /T3 " + type3Font + " >> "
        "/Properties << /L1 << /Type /OCG /Name (Layer1) >> >>",
        "/MediaBox [0 0 120 100]");
    const std::string formPdf = writeFile(complexPdf.build());
    WhitePlateOptions of;
    of.labelPt[2] = 120; of.labelPt[3] = 100; of.shrinkMm = 0.1;
    CHECK(planWhitePlate(formPdf, of, {}, {}, &plan, &err));
    const std::string out18 = nextOut("wp18");
    CHECK(writeWhitePlate(formPdf, out18, of, plan, nullptr, {}, {}, nullptr, &err));
    CHECK(sampleInkAtPt(out18, 0, "White", 108, 100 - 68) > 200);  // Type 3 glyph gets white

    test = "WP-19";
    // Preview contour bounds must match the written White plate bounds.
    CHECK(!plan.contours.empty());
    CHECK(plan.coveragePercent > 0 && plan.coveragePercent < 100);
    {
        double px0 = 1e9, py0 = 1e9, px1 = -1e9, py1 = -1e9;
        for (const auto& loop : plan.contours) {
            for (const auto& pt : loop.points) {
                px0 = std::min(px0, pt.x); py0 = std::min(py0, pt.y);
                px1 = std::max(px1, pt.x); py1 = std::max(py1, pt.y);
            }
        }
        double fb[4] = {};
        CHECK(plateBoundsPt(out18, 0, "White", 300.0, 128, fb));
        CHECK(closeTo(px0, fb[0], 0.5) && closeTo(py0, fb[1], 0.5));
        CHECK(closeTo(px1, fb[2], 0.5) && closeTo(py1, fb[3], 0.5));
    }

    test = "WP-20";
    // White plate, then step and repeat: every copy gets the white plate (use plain label without tiling pattern).
    const std::string srBase = pdfPage("0 1 1 0 k 10 10 80 60 re f", 120, 100);
    WhitePlateOptions osr;
    osr.labelPt[2] = 120; osr.labelPt[3] = 100; osr.shrinkMm = 0.1;
    WhitePlatePlan srPlan;
    CHECK(planWhitePlate(srBase, osr, {}, {}, &srPlan, &err));
    const std::string srWithWhite = nextOut("wp20_in");
    CHECK(writeWhitePlate(srBase, srWithWhite, osr, srPlan, nullptr, {}, {}, nullptr, &err));
    StepRepeatOptions sr;
    sr.labelPt[0] = 0; sr.labelPt[1] = 0; sr.labelPt[2] = 120; sr.labelPt[3] = 100;
    sr.columns = 2; sr.rows = 1; sr.gapAcrossPt = 10;
    const std::string out20 = nextOut("wp20");
    CHECK(writeStepRepeat(srWithWhite, out20, sr, nullptr, {}, {}, nullptr, &err));
    CHECK(sampleInkAtPt(out20, 0, "White", 50, 50) > 200);
    CHECK(sampleInkAtPt(out20, 0, "White", 180, 50) > 200);

    test = "WP-21";
    // Cancel leaves no file (both during plan and during write); area > 400 x 400 mm refused.
    CancellationSource src;
    src.requestCancel();
    CHECK(!planWhitePlate(plain, o, src.token(), {}, &plan, &err) && contains(err, "cancel"));
    {
        WhitePlatePlan okPlan;
        CHECK(planWhitePlate(plain, o, {}, {}, &okPlan, &err));
        const std::string cancelledOut = nextOut("wp21_cancelled");
        CHECK(!writeWhitePlate(plain, cancelledOut, o, okPlan, nullptr, src.token(), {}, nullptr, &err));
        CHECK(!fs::exists(fs::u8path(cancelledOut)));
    }
    const std::string huge = pdfPage("1 0 0 0 k 10 10 100 100 re f", 500 * kMm, 500 * kMm);
    WhitePlateOptions oh;
    oh.labelPt[2] = 450 * kMm; oh.labelPt[3] = 450 * kMm;
    CHECK(!planWhitePlate(huge, oh, {}, {}, &plan, &err) && contains(err, "too large"));
}

void benchmark200x150() {
    test = "bench";
    const double pw = 200 * kMm, ph = 150 * kMm;
    const std::string pdf = pdfPage(
        "0 1 1 0 k " + rectPdf(10 * kMm, 10 * kMm, 180 * kMm, 130 * kMm) + "f "
        "1 0 0 0 k " + rectPdf(30 * kMm, 30 * kMm, 60 * kMm, 40 * kMm) + "f "
        "0 0 0 0 k " + rectPdf(110 * kMm, 50 * kMm, 50 * kMm, 20 * kMm) + "f",
        pw, ph);
    WhitePlateOptions o;
    o.labelPt[2] = pw; o.labelPt[3] = ph;
    o.shrinkMm = 0.1;
    const auto t0 = std::chrono::steady_clock::now();
    WhitePlatePlan plan;
    std::string err;
    CHECK(planWhitePlate(pdf, o, {}, {}, &plan, &err));
    const std::string out = nextOut("bench200x150");
    CHECK(writeWhitePlate(pdf, out, o, plan, nullptr, {}, {}, nullptr, &err));
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    double peakMb = 0;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) peakMb = pmc.PeakWorkingSetSize / (1024.0 * 1024.0);
#endif
    std::printf("200 x 150 mm label @ 1200 ppi (plan + write + check): %.2f s, peak RSS %.1f MB\n", secs, peakMb);
}

void tamperCheckTests() {
    test = "WP-check-tamper";
    const double pw = 50 * kMm, ph = 40 * kMm;
    const std::string input = pdfPage(
        "0 1 1 0 k " + rectPdf(10 * kMm, 10 * kMm, 20 * kMm, 20 * kMm) + "f " +
        rectPdf(36 * kMm, 10 * kMm, 0.4, 20 * kMm) + "f",
        pw, ph);
    WhitePlateOptions o;
    o.labelPt[2] = pw; o.labelPt[3] = ph;
    o.shrinkMm = 0.1;
    o.smallParts = WhitePlateOptions::SmallParts::KeepWithoutShrink;
    WhitePlatePlan plan;
    std::string err;
    CHECK(planWhitePlate(input, o, {}, {}, &plan, &err));

    // Helper: write a tampered white PDF with a modified plan (bypassing internal check via shrinkMm=0 mode).
    const auto writeWithPlan = [&](const WhitePlatePlan& p, const std::string& tag) {
        const std::string out = nextOut(tag);
        WhitePlateOptions bypass = o;
        bypass.mode = WhitePlateOptions::Mode::WholeLabelArea;
        CHECK(writeWhitePlate(input, out, bypass, p, nullptr, {}, {}, nullptr, &err));
        return out;
    };

    // (1) Missing thin line: remove its contour loop from the written file.
    if (plan.contours.size() >= 2) {
        WhitePlatePlan missingLine = plan;
        // Keep only the largest loop (the 20x20 mm box), drop the 0.4 pt line loop.
        size_t bestIdx = 0;
        for (size_t i = 1; i < missingLine.contours.size(); ++i)
            if (missingLine.contours[i].points.size() >= missingLine.contours[bestIdx].points.size()) bestIdx = i;
        // Find widest bounding box.
        double bestW = 0;
        for (size_t i = 0; i < missingLine.contours.size(); ++i) {
            double x0 = 1e9, x1 = -1e9;
            for (const auto& pt : missingLine.contours[i].points) { x0 = std::min(x0, pt.x); x1 = std::max(x1, pt.x); }
            if (x1 - x0 > bestW) { bestW = x1 - x0; bestIdx = i; }
        }
        missingLine.contours = {missingLine.contours[bestIdx]};
        missingLine.mask = {};  // bypass internal writer check so we hand the tampered file directly to checkWhitePlate
        const std::string tampered = writeWithPlan(missingLine, "tamper_missing_line");
        CHECK(!checkWhitePlate(input, tampered, o, plan, {}, {}, &err));
    }

    // (2) Shrink 0.15 mm instead of 0.10 mm.
    {
        WhitePlateOptions o15 = o; o15.shrinkMm = 0.15;
        WhitePlatePlan p15;
        CHECK(planWhitePlate(input, o15, {}, {}, &p15, &err));
        const std::string out15 = nextOut("tamper_s15");
        CHECK(writeWhitePlate(input, out15, o15, p15, nullptr, {}, {}, nullptr, &err));
        CHECK(!checkWhitePlate(input, out15, o, plan, {}, {}, &err));
    }

    // (3) Shrink 0.05 mm instead of 0.10 mm.
    {
        WhitePlateOptions o05 = o; o05.shrinkMm = 0.05;
        WhitePlatePlan p05;
        CHECK(planWhitePlate(input, o05, {}, {}, &p05, &err));
        const std::string out05 = nextOut("tamper_s05");
        CHECK(writeWhitePlate(input, out05, o05, p05, nullptr, {}, {}, nullptr, &err));
        CHECK(!checkWhitePlate(input, out05, o, plan, {}, {}, &err));
    }

    // (4) White moved by 0.1 mm.
    {
        WhitePlatePlan moved = plan;
        for (auto& loop : moved.contours)
            for (auto& pt : loop.points) pt.x += 0.1 * kMm;
        moved.mask = {};
        const std::string outMoved = writeWithPlan(moved, "tamper_moved");
        CHECK(!checkWhitePlate(input, outMoved, o, plan, {}, {}, &err));
    }

    // (5) Extra white spot.
    {
        WhitePlatePlan extra = plan;
        extra.contours.push_back({{{2 * kMm, 2 * kMm}, {6 * kMm, 2 * kMm}, {6 * kMm, 6 * kMm}, {2 * kMm, 6 * kMm}}});
        extra.mask = {};
        const std::string outExtra = writeWithPlan(extra, "tamper_extra");
        CHECK(!checkWhitePlate(input, outExtra, o, plan, {}, {}, &err));
    }
}

void barcodeOrientationTests() {
    test = "WP-barcode-dir";
    const std::string pattern = barcodePattern(FoundBarcode::Kind::Ean13, "5901234123457");
    const double mod = 0.33 * kMm;
    // Center the 95-module barcode around (0, 0) in local coords.
    const double halfW = 47.5 * mod;
    const double barH = 22.85 * kMm;
    const double halfH = barH * 0.5;
    std::string rawBars;
    for (size_t i = 0, end; i < pattern.size(); i = end) {
        for (end = i; end < pattern.size() && pattern[end] == pattern[i]; ++end) {}
        if (pattern[i] == '1') rawBars += rectPdf(-halfW + i * mod, -halfH, (end - i) * mod, barH);
    }
    rawBars += "f";

    const double pw = 80 * kMm, ph = 80 * kMm;
    const double cx = pw * 0.5, cy = ph * 0.5;
    const auto makeRot = [&](double a, double b, double c, double d) {
        return pdfPage("q " + num(a) + num(b) + num(c) + num(d) + num(cx) + num(cy) + "cm 0 0 0 1 k " + rawBars + " Q", pw, ph);
    };

    // Expected quiet zones: EAN-13 left = 11 mod, right = 7 mod.
    const double qL = 11.0 * mod;
    const double qR = 7.0 * mod;
    const double qDiff = (qL - qR) * 0.8;  // wide side extends noticeably further from center

    // 0 degrees: wide quiet zone is on the LEFT (cx - b[0] > b[2] - cx).
    {
        WhitePlateOptions o;
        o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1;
        WhitePlatePlan plan;
        std::string err;
        CHECK(planWhitePlate(makeRot(1, 0, 0, 1), o, {}, {}, &plan, &err));
        CHECK(!plan.suggestedBarcodeBoxes.empty());
        if (!plan.suggestedBarcodeBoxes.empty()) {
            const auto& b = plan.suggestedBarcodeBoxes[0];
            CHECK((b[2] - b[0]) > (b[3] - b[1]));
            const double leftExt = cx - b[0], rightExt = b[2] - cx;
            if (!(leftExt > rightExt + qDiff * 0.4))
                std::fprintf(stderr, "  0 deg EAN-13 quiet zone: leftExt=%.2f rightExt=%.2f\n", leftExt, rightExt);
            CHECK(leftExt > rightExt + qDiff * 0.4);
        }
    }

    // 90 degrees (CCW in PDF y-up -> reading direction is UP in view y-down):
    // quiet zones extend vertically, wide quiet zone on the BOTTOM (b[3] - cy > cy - b[1]).
    {
        WhitePlateOptions o;
        o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1;
        WhitePlatePlan plan;
        std::string err;
        CHECK(planWhitePlate(makeRot(0, 1, -1, 0), o, {}, {}, &plan, &err));
        CHECK(!plan.suggestedBarcodeBoxes.empty());
        if (!plan.suggestedBarcodeBoxes.empty()) {
            const auto& b = plan.suggestedBarcodeBoxes[0];
            CHECK((b[3] - b[1]) > (b[2] - b[0]));
            const double topExt = cy - b[1], botExt = b[3] - cy;
            if (!(botExt > topExt + qDiff * 0.4))
                std::fprintf(stderr, "  90 deg EAN-13 quiet zone: topExt=%.2f botExt=%.2f\n", topExt, botExt);
            CHECK(botExt > topExt + qDiff * 0.4);
            // Box covering only inner half (missing quiet zones) must still warn!
            o.boxesPt = {{b[0], b[1] + 5 * kMm, b[2], b[3] - 5 * kMm}};
            CHECK(planWhitePlate(makeRot(0, 1, -1, 0), o, {}, {}, &plan, &err));
            bool warned = false;
            for (const auto& w : plan.warnings) if (contains(w, "quiet zones")) warned = true;
            CHECK(warned);
        }
    }

    // 180 degrees: wide quiet zone is on the RIGHT (b[2] - cx > cx - b[0]).
    {
        WhitePlateOptions o;
        o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1;
        WhitePlatePlan plan;
        std::string err;
        CHECK(planWhitePlate(makeRot(-1, 0, 0, -1), o, {}, {}, &plan, &err));
        CHECK(!plan.suggestedBarcodeBoxes.empty());
        if (!plan.suggestedBarcodeBoxes.empty()) {
            const auto& b = plan.suggestedBarcodeBoxes[0];
            CHECK((b[2] - b[0]) > (b[3] - b[1]));
            const double leftExt = cx - b[0], rightExt = b[2] - cx;
            if (!(rightExt > leftExt + qDiff * 0.4))
                std::fprintf(stderr, "  180 deg EAN-13 quiet zone: leftExt=%.2f rightExt=%.2f\n", leftExt, rightExt);
            CHECK(rightExt > leftExt + qDiff * 0.4);
        }
    }

    // 270 degrees (CW in PDF y-up -> reading direction is DOWN in view y-down):
    // wide quiet zone is on the TOP (cy - b[1] > b[3] - cy).
    {
        WhitePlateOptions o;
        o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1;
        WhitePlatePlan plan;
        std::string err;
        CHECK(planWhitePlate(makeRot(0, -1, 1, 0), o, {}, {}, &plan, &err));
        CHECK(!plan.suggestedBarcodeBoxes.empty());
        if (!plan.suggestedBarcodeBoxes.empty()) {
            const auto& b = plan.suggestedBarcodeBoxes[0];
            CHECK((b[3] - b[1]) > (b[2] - b[0]));
            const double topExt = cy - b[1], botExt = b[3] - cy;
            if (!(topExt > botExt + qDiff * 0.4))
                std::fprintf(stderr, "  270 deg EAN-13 quiet zone: topExt=%.2f botExt=%.2f\n", topExt, botExt);
            CHECK(topExt > botExt + qDiff * 0.4);
        }
    }

    // 2D QR code (ISO/IEC 18004 Version 1-L, byte mode "HELLO", mask 0):
    // MUST be read and suggest a white box with at least 2 mm quiet zone on all 4 sides.
    {
        static const char* const kQr[21] = {
            "111111100101101111111",
            "100000100111001000001",
            "101110101101101011101",
            "101110100101001011101",
            "101110100010101011101",
            "100000100000101000001",
            "111111101010101111111",
            "000000001101100000000",
            "111011111111011000100",
            "000100001000001000010",
            "101000100010100011111",
            "110010001010001000010",
            "101001100110101010100",
            "000000001101010100110",
            "111111101001011100111",
            "100000101111110110000",
            "101110101001011100111",
            "101110100010001100110",
            "101110101110100010101",
            "100000101100001010010",
            "111111101100101100111",
        };
        std::string qrOps = "0 0 0 1 k ";
        const double qMod = 0.8 * kMm;
        const double qrX0 = 25 * kMm, qrY0 = 25 * kMm;
        for (int r = 0; r < 21; ++r) {
            for (int c = 0; c < 21; ++c) {
                if (kQr[r][c] == '1') qrOps += rectPdf(qrX0 + c * qMod, qrY0 + (20 - r) * qMod, qMod, qMod);
            }
        }
        qrOps += "f";
        const std::string qrPdf = pdfPage(qrOps, pw, ph);
        BarcodeSearch bs;
        bs.pageIndex = 0;
        BarcodeReport rep;
        std::string err;
        const bool readOk = findBarcodes(qrPdf, bs, {}, {}, &rep, &err);
        CHECK(readOk);
        CHECK(!rep.codes.empty());
        WhitePlateOptions o;
        o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1;
        WhitePlatePlan plan;
        CHECK(planWhitePlate(qrPdf, o, {}, {}, &plan, &err));
        CHECK(!plan.suggestedBarcodeBoxes.empty());
        if (!plan.suggestedBarcodeBoxes.empty()) {
            const auto& b = plan.suggestedBarcodeBoxes[0];
            const double qrSize = 21 * qMod;
            CHECK(b[0] <= qrX0 - 1.5 * kMm && b[2] >= qrX0 + qrSize + 1.5 * kMm);
            CHECK(b[1] <= ph - qrY0 - qrSize - 1.5 * kMm && b[3] >= ph - qrY0 + 1.5 * kMm);
        }
    }
}

void stepRepeatRefusalTests() {
    test = "WP-sr-refuse";
    const double pw = 50 * kMm, ph = 40 * kMm;
    const std::string label = pdfPage("0 1 1 0 k " + rectPdf(10 * kMm, 10 * kMm, 30 * kMm, 20 * kMm) + "f", pw, ph);
    StepRepeatOptions sr;
    sr.labelPt[2] = pw; sr.labelPt[3] = ph; sr.gapAcrossPt = 5;
    std::string err;
    // 2x1 unmarked layout must be refused.
    sr.columns = 2; sr.rows = 1;
    const std::string sr2 = nextOut("sr2x1");
    CHECK(writeStepRepeat(label, sr2, sr, nullptr, {}, {}, nullptr, &err));
    WhitePlateOptions o;
    o.labelPt[2] = 2 * pw + 5; o.labelPt[3] = ph;
    WhitePlatePlan plan;
    CHECK(!planWhitePlate(sr2, o, {}, {}, &plan, &err) && contains(err, "step and repeat"));
    // 1x1 layout is allowed.
    sr.columns = 1; sr.rows = 1;
    const std::string sr1 = nextOut("sr1x1");
    CHECK(writeStepRepeat(label, sr1, sr, nullptr, {}, {}, nullptr, &err));
    o.labelPt[2] = pw;
    CHECK(planWhitePlate(sr1, o, {}, {}, &plan, &err));
}

void falseWhiteObjectTests() {
    test = "WP-false-white";
    const double pw = 50 * kMm, ph = 40 * kMm;
    WhitePlateOptions o;
    o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1; o.includeWhiteObjects = true;
    WhitePlatePlan plan;
    std::string err;

    // Plain black bars must not produce false white object slivers.
    std::string barsPdf = "0 0 0 1 k ";
    for (int i = 0; i < 6; ++i) barsPdf += rectPdf((5 + i * 5) * kMm, 10 * kMm, 2 * kMm, 20 * kMm);
    CHECK(planWhitePlate(pdfPage(barsPdf + "f", pw, ph), o, {}, {}, &plan, &err));
    CHECK(plan.whiteObjects.empty());

    // Light cyan tints must not produce false white object slivers.
    std::string lightTints = "0.08 0 0 0 k ";
    for (int i = 0; i < 6; ++i) lightTints += rectPdf((5 + i * 6) * kMm, 10 * kMm, 3 * kMm, 20 * kMm);
    CHECK(planWhitePlate(pdfPage(lightTints + "f", pw, ph), o, {}, {}, &plan, &err));
    CHECK(plan.whiteObjects.empty());

    // Radial shading without Extend must NOT paint white over the whole page.
    const std::string radPdf = pdfPage(
        "0 1 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 10 * kMm, 10 * kMm) + "f "
        "/Rad sh",
        pw, ph,
        "/Shading << /Rad << /ShadingType 3 /ColorSpace /DeviceCMYK /Coords [70 55 2 70 55 15] "
        "/Extend [false false] /Function << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0 0 0] /N 1 >> >> >>");
    CHECK(planWhitePlate(radPdf, o, {}, {}, &plan, &err));
    for (const auto& wo : plan.whiteObjects) {
        // Must not cover the whole page area.
        CHECK((wo.rectPt[2] - wo.rectPt[0]) < pw * 0.8 && (wo.rectPt[3] - wo.rectPt[1]) < ph * 0.8);
    }

    // White painted in Multiply blend group hides white -> not reported.
    const std::string multPdf = pdfPage(
        "0 1 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 40 * kMm, 30 * kMm) + "f "
        "/Mul gs 0 0 0 0 k " + rectPdf(15 * kMm, 15 * kMm, 15 * kMm, 10 * kMm) + "f",
        pw, ph,
        "/ExtGState << /Mul << /BM /Multiply >> >>");
    CHECK(planWhitePlate(multPdf, o, {}, {}, &plan, &err));
    CHECK(plan.whiteObjects.empty());

    // Real thin white line of 0.1 mm on red IS detected.
    const std::string realLine = pdfPage(
        "0 1 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 40 * kMm, 30 * kMm) + "f "
        "0 0 0 0 k " + rectPdf(15 * kMm, 10 * kMm, 0.1 * kMm, 20 * kMm) + "f",
        pw, ph);
    CHECK(planWhitePlate(realLine, o, {}, {}, &plan, &err));
    CHECK(!plan.whiteObjects.empty());
}

void sharedResourceTests() {
    test = "WP-shared-res";
    const auto checkPage2Clean = [](const std::string& pdfBytes, const std::string& label) {
        const std::string inPath = writeFile(pdfBytes);
        WhitePlateOptions o;
        o.pageIndex = 0; o.labelPt[2] = 120; o.labelPt[3] = 100; o.shrinkMm = 0.1;
        WhitePlatePlan plan;
        std::string err;
        CHECK(planWhitePlate(inPath, o, {}, {}, &plan, &err));
        const std::string out = nextOut(label);
        CHECK(writeWhitePlate(inPath, out, o, plan, nullptr, {}, {}, nullptr, &err));
        PdfSeparationEngine eng;
        CHECK(eng.loadDocument(out, &err));
        PageSeparation p2;
        CHECK(eng.extractPage(1, 64, &p2, &err, false, RenderUsage::Print));
        bool page2HasWhite = false;
        for (const auto& pl : p2.planes)
            if (pl.name == "White") page2HasWhite = true;
        CHECK(!page2HasWhite);
    };

    // 1. Two-page PDF sharing an indirect Resources object.
    checkPage2Clean(
        "%PDF-1.4\n"
        "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
        "2 0 obj << /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >> endobj\n"
        "3 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 120 100] /Resources 5 0 R /Contents 6 0 R >> endobj\n"
        "4 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 120 100] /Resources 5 0 R /Contents 7 0 R >> endobj\n"
        "5 0 obj << /ColorSpace << /S [/Separation /Brand#20Blue /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0.5 0 0] /N 1 >>] >> >> endobj\n"
        "6 0 obj << /Length 27 >> stream\n0 1 1 0 k 20 20 60 50 re f\nendstream endobj\n"
        "7 0 obj << /Length 27 >> stream\n1 0 0 0 k 20 20 60 50 re f\nendstream endobj\n"
        "trailer << /Root 1 0 R >>\n%%EOF\n",
        "shared_indirect");

    // 2. Two-page PDF with DIRECT Resources on each page sharing an indirect ColorSpace dict.
    checkPage2Clean(
        "%PDF-1.4\n"
        "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
        "2 0 obj << /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >> endobj\n"
        "3 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 120 100] /Resources << /ColorSpace 5 0 R >> /Contents 6 0 R >> endobj\n"
        "4 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 120 100] /Resources << /ColorSpace 5 0 R >> /Contents 7 0 R >> endobj\n"
        "5 0 obj << /S [/Separation /Brand#20Blue /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0.5 0 0] /N 1 >>] >> endobj\n"
        "6 0 obj << /Length 27 >> stream\n0 1 1 0 k 20 20 60 50 re f\nendstream endobj\n"
        "7 0 obj << /Length 27 >> stream\n1 0 0 0 k 20 20 60 50 re f\nendstream endobj\n"
        "trailer << /Root 1 0 R >>\n%%EOF\n",
        "shared_direct");

    // 3. Two-page PDF with INHERITED Resources on the parent /Pages node.
    checkPage2Clean(
        "%PDF-1.4\n"
        "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
        "2 0 obj << /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 /Resources 5 0 R >> endobj\n"
        "3 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 120 100] /Contents 6 0 R >> endobj\n"
        "4 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 120 100] /Contents 7 0 R >> endobj\n"
        "5 0 obj << /ColorSpace << /S [/Separation /Brand#20Blue /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0.5 0 0] /N 1 >>] >> >> endobj\n"
        "6 0 obj << /Length 27 >> stream\n0 1 1 0 k 20 20 60 50 re f\nendstream endobj\n"
        "7 0 obj << /Length 27 >> stream\n1 0 0 0 k 20 20 60 50 re f\nendstream endobj\n"
        "trailer << /Root 1 0 R >>\n%%EOF\n",
        "shared_inherited");
}

void reservedInkNameTests() {
    test = "WP-ink-names";
    const std::string input = pdfPage("0 1 1 0 k 10 10 40 40 re f", 80, 80);
    WhitePlatePlan plan;
    std::string err;
    for (const char* bad : {"All", "None", "Cyan", "Magenta", "Yellow", "Black", "cyan"}) {
        WhitePlateOptions o;
        o.labelPt[2] = 80; o.labelPt[3] = 80;
        o.inkName = bad;
        CHECK(!planWhitePlate(input, o, {}, {}, &plan, &err) && contains(err, "reserved"));
    }
}

void benchmark400x400() {
    test = "bench400";
    const double pw = 400 * kMm, ph = 400 * kMm;
    const std::string pdf = pdfPage(
        "0 1 1 0 k " + rectPdf(20 * kMm, 20 * kMm, 360 * kMm, 360 * kMm) + "f "
        "0 0 0 0 k " + rectPdf(100 * kMm, 100 * kMm, 100 * kMm, 60 * kMm) + "f",
        pw, ph);
    WhitePlateOptions o;
    o.labelPt[2] = pw; o.labelPt[3] = ph;
    o.shrinkMm = 0.1;
    const auto t0 = std::chrono::steady_clock::now();
    WhitePlatePlan plan;
    std::string err;
    CHECK(planWhitePlate(pdf, o, {}, {}, &plan, &err));
    const double planSecs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const std::string out = nextOut("bench400x400");
    CHECK(writeWhitePlate(pdf, out, o, plan, nullptr, {}, {}, nullptr, &err));
    const double totalSecs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    double peakMb = 0;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) peakMb = pmc.PeakWorkingSetSize / (1024.0 * 1024.0);
#endif
    std::printf("400 x 400 mm label @ 1200 ppi (plan: %.2f s, plan + write + check: %.2f s), peak RSS %.1f MB\n",
                planSecs, totalSecs, peakMb);
}

std::string circlePath(double cx, double cy, double r) {
    const double k = 0.5522847498 * r;
    return num(cx + r) + num(cy) + "m " +
           num(cx + r) + num(cy + k) + num(cx + k) + num(cy + r) + num(cx) + num(cy + r) + "c " +
           num(cx - k) + num(cy + r) + num(cx - r) + num(cy + k) + num(cx - r) + num(cy) + "c " +
           num(cx - r) + num(cy - k) + num(cx - k) + num(cy - r) + num(cx) + num(cy - r) + "c " +
           num(cx + k) + num(cy - r) + num(cx + r) + num(cy - k) + num(cx + r) + num(cy) + "c h ";
}

void shrink2DTests() {
    test = "WP-shrink-2d";
    std::string err;
    const auto mustWrite = [&](const std::string& label, const std::string& pdf, double pw, double ph) {
        WhitePlateOptions o;
        o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1; o.includeWhiteObjects = true;
        WhitePlatePlan plan;
        const bool planned = planWhitePlate(pdf, o, {}, {}, &plan, &err);
        if (!planned) std::fprintf(stderr, "  shrink2D %s plan FAIL: %s\n", label.c_str(), err.c_str());
        CHECK(planned);
        if (!planned) return;
        const std::string out = nextOut("s2d_" + label);
        const bool written = writeWhitePlate(pdf, out, o, plan, nullptr, {}, {}, nullptr, &err);
        if (!written) std::fprintf(stderr, "  shrink2D %s write FAIL: %s\n", label.c_str(), err.c_str());
        CHECK(written);
    };

    // Two circles
    mustWrite("circles", pdfPage("0 1 1 0 k " + circlePath(15 * kMm, 18 * kMm, 10 * kMm) + "f "
                                  "1 0 0 0 k " + circlePath(38 * kMm, 18 * kMm, 8 * kMm) + "f",
                                  55 * kMm, 36 * kMm), 55 * kMm, 36 * kMm);

    // Triangles with slanted edges
    mustWrite("triangles", pdfPage("0 1 1 0 k " +
                                    num(5 * kMm) + num(5 * kMm) + "m " + num(22 * kMm) + num(5 * kMm) + "l " +
                                    num(13.5 * kMm) + num(25 * kMm) + "l h f " +
                                    "1 0 0 0 k " +
                                    num(26 * kMm) + num(25 * kMm) + "m " + num(46 * kMm) + num(25 * kMm) + "l " +
                                    num(32 * kMm) + num(5 * kMm) + "l h f",
                                    52 * kMm, 32 * kMm), 52 * kMm, 32 * kMm);

    // Large and small letters
    mustWrite("letters", pdfPage("0 1 1 0 k BT /F 32 Tf " + num(5 * kMm) + num(14 * kMm) + "Td (ABg) Tj ET "
                                  "0 0 0 1 k BT /F 6 Tf " + num(5 * kMm) + num(6 * kMm) + "Td (Hello World 123) Tj ET",
                                  55 * kMm, 34 * kMm), 55 * kMm, 34 * kMm);

    // Radial shading
    mustWrite("radial", pdfPage("/Rad sh", 50 * kMm, 40 * kMm,
                                "/Shading << /Rad << /ShadingType 3 /ColorSpace /DeviceCMYK /Coords [70 55 2 70 55 30] "
                                "/Extend [false false] /Function << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0 1 0] /N 1 >> >> >>"),
              50 * kMm, 40 * kMm);

    // Light tints 5% to 20%
    mustWrite("tints", pdfPage("0.05 0 0 0 k " + circlePath(10 * kMm, 15 * kMm, 6 * kMm) + "f "
                                "0.08 0 0 0 k " + circlePath(24 * kMm, 15 * kMm, 6 * kMm) + "f "
                                "0.10 0 0 0 k " + circlePath(38 * kMm, 15 * kMm, 6 * kMm) + "f "
                                "0.20 0 0 0 k " + circlePath(52 * kMm, 15 * kMm, 6 * kMm) + "f",
                                62 * kMm, 30 * kMm), 62 * kMm, 30 * kMm);

    // Artwork wider than 3800 px at 1200 ppi (90 mm = 4252 px)
    const double wideW = 100 * kMm, wideH = 25 * kMm;
    mustWrite("wide", pdfPage("0 1 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 90 * kMm, 15 * kMm) + "f", wideW, wideH),
              wideW, wideH);

    // MUST BE REFUSED: call checkWhitePlate with plan.mask = {} so Check 3 is bypassed and the shrink check
    // itself must catch the fault!
    const std::string circleIn = pdfPage("0 1 1 0 k " + circlePath(20 * kMm, 20 * kMm, 12 * kMm) + "f", 40 * kMm, 40 * kMm);
    WhitePlateOptions o10;
    o10.labelPt[2] = 40 * kMm; o10.labelPt[3] = 40 * kMm; o10.shrinkMm = 0.10;
    WhitePlatePlan pEmpty;
    std::copy_n(o10.labelPt, 4, pEmpty.areaPt);
    for (const double badShrink : {0.15, 0.05}) {
        WhitePlateOptions ob = o10; ob.shrinkMm = badShrink;
        WhitePlatePlan pb;
        CHECK(planWhitePlate(circleIn, ob, {}, {}, &pb, &err));
        const std::string outBad = nextOut("s2d_bad");
        CHECK(writeWhitePlate(circleIn, outBad, ob, pb, nullptr, {}, {}, nullptr, &err));
        const bool accepted = checkWhitePlate(circleIn, outBad, o10, pEmpty, {}, {}, &err);
        if (accepted) std::fprintf(stderr, "  shrink2D FAILED to refuse circle shrink %.2f instead of 0.10\n", badShrink);
        CHECK(!accepted);
    }

    // Fault ONLY on the right side of a 200 mm wide label (beyond 3800 px at 1200 ppi).
    const double lw = 200 * kMm, lh = 30 * kMm;
    const std::string wideLabel = pdfPage(
        "0 1 1 0 k " + rectPdf(10 * kMm, 5 * kMm, 25 * kMm, 20 * kMm) + "f " +
        rectPdf(165 * kMm, 5 * kMm, 25 * kMm, 20 * kMm) + "f", lw, lh);
    WhitePlateOptions ow;
    ow.labelPt[2] = lw; ow.labelPt[3] = lh; ow.shrinkMm = 0.10;
    WhitePlatePlan pwPlan;
    CHECK(planWhitePlate(wideLabel, ow, {}, {}, &pwPlan, &err));
    // Shift ONLY the right box's white contour by +0.1 mm (wrong shrink on right side only).
    WhitePlatePlan tamperedRight = pwPlan;
    for (auto& loop : tamperedRight.contours) {
        double maxX = 0;
        for (const auto& pt : loop.points) maxX = std::max(maxX, pt.x);
        if (maxX > 100 * kMm) {
            for (auto& pt : loop.points) pt.x += 0.1 * kMm;
        }
    }
    tamperedRight.mask = {};
    const std::string outRight = nextOut("s2d_right_fault");
    WhitePlateOptions bypass = ow; bypass.mode = WhitePlateOptions::Mode::WholeLabelArea;
    CHECK(writeWhitePlate(wideLabel, outRight, bypass, tamperedRight, nullptr, {}, {}, nullptr, &err));
    WhitePlatePlan pEmptyW;
    std::copy_n(ow.labelPt, 4, pEmptyW.areaPt);
    const bool rightAccepted = checkWhitePlate(wideLabel, outRight, ow, pEmptyW, {}, {}, &err);
    if (rightAccepted) std::fprintf(stderr, "  shrink2D FAILED to refuse fault on right side of 200 mm label\n");
    CHECK(!rightAccepted);
}

void whiteTextHolesAndFalseSliversTests() {
    test = "WP-holes-slivers";
    std::string err;

    // (a) White 5 pt text + 0.1 mm vertical & horizontal white lines on a solid red box:
    // NO pixel without white anywhere inside the red box more than shrink away from its edge!
    const double pw = 50 * kMm, ph = 35 * kMm;
    const double rx = 5 * kMm, ry = 5 * kMm, rw = 40 * kMm, rh = 25 * kMm;
    const std::string textOnRed = pdfPage(
        "0 1 1 0 k " + rectPdf(rx, ry, rw, rh) + "f "
        "0 0 0 0 k BT /F 5 Tf " + num(rx + 3 * kMm) + num(ry + 16 * kMm) + "Td (Hello World 0123456789) Tj ET " +
        rectPdf(rx + 10 * kMm, ry + 3 * kMm, 0.1 * kMm, 10 * kMm) + "f " +
        rectPdf(rx + 15 * kMm, ry + 8 * kMm, 15 * kMm, 0.1 * kMm) + "f",
        pw, ph);
    WhitePlateOptions o;
    o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1; o.includeWhiteObjects = true;
    WhitePlatePlan plan;
    CHECK(planWhitePlate(textOnRed, o, {}, {}, &plan, &err));
    if (!err.empty()) std::fprintf(stderr, "  holes plan err: %s\n", err.c_str());
    const std::string out = nextOut("wp_holes");
    CHECK(writeWhitePlate(textOnRed, out, o, plan, nullptr, {}, {}, nullptr, &err));
    if (!err.empty()) std::fprintf(stderr, "  holes write err: %s\n", err.c_str());

    // Check EVERY pixel inside the red box inset by shrink + 0.05 mm at 1200 ppi.
    const double scale = 1200.0 / 72.0;
    const double inset = 0.15 * kMm;
    const double ix0 = rx + inset, iy0 = (ph - ry - rh) + inset;
    const double ix1 = rx + rw - inset, iy1 = (ph - ry) - inset;
    PdfSeparationEngine eng;
    CHECK(eng.loadDocument(out, &err));
    PageSeparation tile;
    CHECK(eng.extractRegionKeepingPage(0, static_cast<float>(ix0), static_cast<float>(iy0),
                                       static_cast<float>(ix1), static_cast<float>(iy1),
                                       static_cast<float>(scale), &tile, &err, RenderUsage::Print));
    int wIdx = -1;
    for (size_t i = 0; i < tile.planes.size(); ++i)
        if (tile.planes[i].name == "White") wIdx = static_cast<int>(i);
    CHECK(wIdx >= 0);
    if (wIdx >= 0) {
        int holePx = 0;
        const auto& wp = tile.planes[wIdx].pixels;
        for (int y = 0; y < tile.heightPx; ++y)
            for (int x = 0; x < tile.widthPx; ++x)
                if (wp[static_cast<size_t>(y) * tile.widthPx + x] < 200) ++holePx;
        if (holePx > 0) std::fprintf(stderr, "  holes found inside red box: %d px without white\n", holePx);
        CHECK(holePx == 0);
    }

    // (b) False white objects must be ZERO for:
    // - EAN-13 black bars at fractional positions (module 0.33 mm)
    {
        const std::string pat = barcodePattern(FoundBarcode::Kind::Ean13, "5901234123457");
        std::string bc = "0 0 0 1 k ";
        const double mod = 0.33 * kMm;
        for (size_t i = 0, end; i < pat.size(); i = end) {
            for (end = i; end < pat.size() && pat[end] == pat[i]; ++end) {}
            if (pat[i] == '1') bc += rectPdf(10.13 * kMm + i * mod, 5.07 * kMm, (end - i) * mod, 22.85 * kMm);
        }
        CHECK(planWhitePlate(pdfPage(bc + "f", 55 * kMm, 35 * kMm), o, {}, {}, &plan, &err));
        if (!plan.whiteObjects.empty()) std::fprintf(stderr, "  EAN-13 false white objects: %zu\n", plan.whiteObjects.size());
        CHECK(plan.whiteObjects.empty());
    }
    // - Circles with tints of 5, 8, 10 and 20%
    {
        const std::string tintedCircles = pdfPage(
            "0.05 0 0 0 k " + circlePath(10 * kMm, 15 * kMm, 6 * kMm) + "f "
            "0.08 0 0 0 k " + circlePath(24 * kMm, 15 * kMm, 6 * kMm) + "f "
            "0.10 0 0 0 k " + circlePath(38 * kMm, 15 * kMm, 6 * kMm) + "f "
            "0.20 0 0 0 k " + circlePath(52 * kMm, 15 * kMm, 6 * kMm) + "f",
            62 * kMm, 30 * kMm);
        WhitePlateOptions ot = o; ot.labelPt[2] = 62 * kMm; ot.labelPt[3] = 30 * kMm;
        CHECK(planWhitePlate(tintedCircles, ot, {}, {}, &plan, &err));
        if (!plan.whiteObjects.empty()) std::fprintf(stderr, "  tinted circles false white objects: %zu\n", plan.whiteObjects.size());
        CHECK(plan.whiteObjects.empty());
    }
    // - Light tint text
    {
        const std::string lightText = pdfPage(
            "0.08 0.08 0 0 k BT /F 10 Tf " + num(5 * kMm) + num(15 * kMm) + "Td (Light Tint Text) Tj ET",
            55 * kMm, 30 * kMm);
        WhitePlateOptions ol = o; ol.labelPt[2] = 55 * kMm; ol.labelPt[3] = 30 * kMm;
        CHECK(planWhitePlate(lightText, ol, {}, {}, &plan, &err));
        if (!plan.whiteObjects.empty()) std::fprintf(stderr, "  light tint text false white objects: %zu\n", plan.whiteObjects.size());
        CHECK(plan.whiteObjects.empty());
    }
    // - Real Type 3 font
    {
        tt::MiniPdf t3pdf;
        const int glyphId = t3pdf.stream("", "1000 0 100 100 900 900 d1 100 100 800 800 re f");
        const std::string type3Font =
            "<< /Type /Font /Subtype /Type3 /FontBBox [0 0 1000 1000] "
            "/FontMatrix [0.001 0 0 0.001 0 0] /FirstChar 65 /LastChar 65 /Widths [1000] "
            "/Encoding << /Type /Encoding /Differences [65 /A] >> "
            "/CharProcs << /A " + std::to_string(glyphId) + " 0 R >> >>";
        t3pdf.page("0 0 0 1 k BT /T3 20 Tf 20 20 Td (AAA) Tj ET",
                   "/Font << /T3 " + type3Font + " >>",
                   "/MediaBox [0 0 120 80]");
        WhitePlateOptions o3 = o; o3.labelPt[2] = 120; o3.labelPt[3] = 80;
        CHECK(planWhitePlate(writeFile(t3pdf.build()), o3, {}, {}, &plan, &err));
        if (!plan.whiteObjects.empty()) std::fprintf(stderr, "  Type 3 font false white objects: %zu\n", plan.whiteObjects.size());
        CHECK(plan.whiteObjects.empty());
    }

    // (c) Faint pixels inside artwork (fillEnclosedFaintParts unit test) + real 2% area stays excluded.
    {
        BitMask art(40, 40, false);
        fillRectMask(&art, 5, 5, 35, 35, true);
        BitMask paintedOrInk = art;
        // Single faint pixel inside solid area.
        art.set(12, 12, false);
        // 1-px-wide faint line inside solid area.
        for (int x = 18; x <= 26; ++x) art.set(x, 20, false);
        // 5x5 block of faint ink (simulating a real 2% area) next to solid artwork.
        fillRectMask(&art, 35, 10, 40, 15, false);
        fillRectMask(&paintedOrInk, 35, 10, 40, 15, true);
        fillEnclosedFaintParts(&art, paintedOrInk);
        CHECK(art.get(12, 12));
        for (int x = 18; x <= 26; ++x) CHECK(art.get(x, 20));
        for (int y = 10; y < 15; ++y)
            for (int x = 35; x < 40; ++x)
                CHECK(!art.get(x, y));

        // Real PDF: 2% area of 5 x 5 mm next to solid artwork gets NO white.
        const std::string twoPct = pdfPage(
            "0 1 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 15 * kMm, 15 * kMm) + "f "
            "0.02 0 0 0 k " + rectPdf(20 * kMm, 10 * kMm, 5 * kMm, 5 * kMm) + "f",
            35 * kMm, 25 * kMm);
        WhitePlateOptions o2 = o; o2.labelPt[2] = 35 * kMm; o2.labelPt[3] = 25 * kMm;
        CHECK(planWhitePlate(twoPct, o2, {}, {}, &plan, &err));
        const std::string out2 = nextOut("wp_2pct_next");
        CHECK(writeWhitePlate(twoPct, out2, o2, plan, nullptr, {}, {}, nullptr, &err));
        CHECK(sampleInkAtPt(out2, 0, "White", 22.5 * kMm, 12.5 * kMm) == 0);
        CHECK(sampleInkAtPt(out2, 0, "White", 12 * kMm, 12.5 * kMm) > 200);
    }
}

void emitGhostscriptSamples(const std::string& dir) {
    fs::create_directories(dir);
    const double pw = 60 * kMm, ph = 45 * kMm;
    const auto save = [&](const std::string& name, const std::string& content, bool includeWhite) {
        const std::string inPath = (fs::path(dir) / (name + "_orig.pdf")).u8string();
        const std::string outPath = (fs::path(dir) / (name + "_white.pdf")).u8string();
        const std::string tmp = pdfPage(content, pw, ph);
        fs::copy_file(tmp, inPath, fs::copy_options::overwrite_existing);
        WhitePlateOptions o;
        o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1; o.includeWhiteObjects = includeWhite;
        WhitePlatePlan plan;
        std::string err;
        REQUIRE(planWhitePlate(inPath, o, {}, {}, &plan, &err));
        REQUIRE(writeWhitePlate(inPath, outPath, o, plan, nullptr, {}, {}, nullptr, &err));
        std::printf("wrote %s and %s\n", inPath.c_str(), outPath.c_str());
    };
    save("wp04",
         "1 0 0 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 20 * kMm) + "f "
         "0 1 0 0 k " + rectPdf(15 * kMm, 10 * kMm, 20 * kMm, 20 * kMm) + "f "
         "/OP gs 0 0 1 0 k " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 20 * kMm) + "f",
         true);
    save("wp08",
         "0 1 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 50 * kMm, 35 * kMm) + "f "
         "0 0 0 0 k " + rectPdf(15 * kMm, 15 * kMm, 20 * kMm, 12 * kMm) + "f "
         "BT /F 6 Tf " + num(8 * kMm) + num(28 * kMm) + "Td (AB) Tj ET",
         true);
    {
        const std::string inPath = (fs::path(dir) / "wp18_orig.pdf").u8string();
        const std::string outPath = (fs::path(dir) / "wp18_white.pdf").u8string();
        tt::MiniPdf cx;
        const int formId = cx.stream("/Type /XObject /Subtype /Form /BBox [0 0 40 30]", "1 0 0 0 k 0 0 40 30 re f");
        const int patId = cx.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 10 10] /XStep 10 /YStep 10",
                                    "0 1 0 0 k 0 0 5 5 re f");
        cx.page("q 1 0 0 1 10 20 cm /Fm Do Q /Pattern cs /Pat scn 60 20 35 30 re f",
                "/XObject << /Fm " + std::to_string(formId) + " 0 R >> /Pattern << /Pat " + std::to_string(patId) + " 0 R >>",
                "/MediaBox [0 0 " + num(pw) + num(ph) + "]");
        std::ofstream(inPath, std::ios::binary) << cx.build();
        WhitePlateOptions o;
        o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = 0.1; o.includeWhiteObjects = true;
        WhitePlatePlan plan;
        std::string err;
        REQUIRE(planWhitePlate(inPath, o, {}, {}, &plan, &err));
        REQUIRE(writeWhitePlate(inPath, outPath, o, plan, nullptr, {}, {}, nullptr, &err));
        std::printf("wrote %s and %s\n", inPath.c_str(), outPath.c_str());
    }
}

void corpusTest(int partIdx, int numParts) {
    test = "WP-corpus";
    const fs::path dir = fs::path(PDFFIX_TESTDATA_DIR);
    std::vector<fs::path> pdfs;
    for (const auto& entry : fs::directory_iterator(dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".pdf") pdfs.push_back(entry.path());
    }
    std::sort(pdfs.begin(), pdfs.end(), [](const fs::path& a, const fs::path& b) {
        return a.filename().u8string() < b.filename().u8string();
    });
    if (pdfs.empty()) {
        failed(__LINE__, "no PDFs found in testdata");
        return;
    }

    int written = 0, refused = 0;
    for (size_t i = 0; i < pdfs.size(); ++i) {
        if (numParts > 1 && static_cast<int>(i % numParts) != partIdx) continue;
        const std::string name = pdfs[i].filename().u8string();
        const std::string path = pdfs[i].u8string();

        PdfSeparationEngine eng;
        std::string err;
        PageSeparation tiny;
        if (!eng.loadDocument(path, &err) || !eng.extractPage(0, 32, &tiny, &err, false, RenderUsage::Print)) {
            failed(__LINE__, name + ": could not read page 1: " + err);
            continue;
        }
        WhitePlateOptions o;
        o.pageIndex = 0;
        o.labelPt[0] = 0; o.labelPt[1] = 0;
        o.labelPt[2] = tiny.pageWidthPt; o.labelPt[3] = tiny.pageHeightPt;
        o.shrinkMm = 0.1;
        o.inkName = "White";
        o.includeWhiteObjects = true;
        o.includeEdgeWhiteObjects = false;
        o.confirmOtherWhiteInk = true;  // allow all inks on testdata corpus

        WhitePlatePlan plan;
        const bool planned = planWhitePlate(path, o, {}, {}, &plan, &err);
        if (name == "bleed_skip_pagegroup.pdf") {
            CHECK(!planned && contains(err, "CMYK"));
            if (!planned) ++refused;
            std::printf("[REFUSE-OK] %s: %s\n", name.c_str(), err.c_str());
            continue;
        }
        if (name == "text_modes.pdf") {
            CHECK(!planned && contains(err, "No artwork"));
            if (!planned) ++refused;
            std::printf("[REFUSE-OK] %s: %s\n", name.c_str(), err.c_str());
            continue;
        }
        if (name == "phase3_tiling_pattern.pdf" || name == "small_text.pdf") {
            CHECK(!planned && contains(err, "too small"));
            CHECK(!plan.lostParts.empty());
            if (!planned) ++refused;
            std::printf("[REFUSE-OK] %s: %s (lost=%zu)\n", name.c_str(), err.c_str(), plan.lostParts.size());
            continue;
        }
        if (!planned) {
            std::fprintf(stderr, "[PLAN-FAIL] %s: %s\n", name.c_str(), err.c_str());
            failed(__LINE__, name + ": unexpected plan refusal: " + err);
            continue;
        }
        const std::string out = nextOut("corpus_" + name);
        if (!writeWhitePlate(path, out, o, plan, nullptr, {}, {}, nullptr, &err)) {
            std::fprintf(stderr, "[WRITE-FAIL] %s: %s\n", name.c_str(), err.c_str());
            failed(__LINE__, name + ": writeWhitePlate failed: " + err);
            continue;
        }
        ++written;
        std::printf("[OK] %s\n", name.c_str());
    }
    std::printf("corpus part %d/%d: written=%d refused=%d\n", partIdx + 1, numParts, written, refused);
}

void runSingleFile(const std::string& path) {
    PdfSeparationEngine eng;
    std::string err;
    PageSeparation tiny;
    REQUIRE(eng.loadDocument(path, &err) && eng.extractPage(0, 32, &tiny, &err, false, RenderUsage::Print));
    WhitePlateOptions o;
    o.labelPt[2] = tiny.pageWidthPt; o.labelPt[3] = tiny.pageHeightPt;
    o.shrinkMm = 0.1; o.confirmOtherWhiteInk = true;
    WhitePlatePlan plan;
    if (!planWhitePlate(path, o, {}, {}, &plan, &err)) {
        std::printf("PLAN REFUSED: %s (lost=%zu)\n", err.c_str(), plan.lostParts.size());
        return;
    }
    const std::string out = nextOut("single");
    if (!writeWhitePlate(path, out, o, plan, nullptr, {}, {}, nullptr, &err)) {
        std::printf("WRITE REFUSED: %s\n", err.c_str());
        return;
    }
    std::printf("OK: %s\n", path.c_str());
}

void edtPrecisionTests() {
    test = "WP-edt-precision";
    // Compare shrinkMask and shrinkMaskStripPair against a brute-force exact Euclidean calculation
    // at 2000, 12000 and 18900 px wide (~200 px tall), radii 1.4173, 2.362, 4.724 px.
    const int heights = 200;
    const double radii[] = {1.4173, 2.362, 4.724};
    for (const int w : {2000, 12000, 18900}) {
        BitMask src(w, heights, false);
        // Solid regions with holes, small parts, and single pixels spread across the full width.
        for (int x = 10; x + 80 < w; x += 120) {
            fillRectMask(&src, x, 20, x + 70, 140, true);
            fillRectMask(&src, x + 25, 60, x + 45, 90, false);   // hole
            fillRectMask(&src, x + 80, 30, x + 90, 40, true);    // small part
            src.set(x + 95, 100, true);                          // single pixel
            src.set(x + 100, 100, true);                         // isolated pair
            src.set(x + 100, 101, true);
        }
        // Leave an empty strip near the far right edge to catch spurious white pixels.
        fillRectMask(&src, w - 100, 0, w, heights, false);

        for (const double r : radii) {
            const int maxOff = static_cast<int>(std::ceil(r + 0.5)) + 1;
            const double threshSq = (r + 0.5) * (r + 0.5);
            const BitMask full = shrinkMask(src, r);
            BitMask pairA, pairB;
            shrinkMaskStripPair(src, r, r * 0.5, 40, 160, {}, &pairA, &pairB);

            int wrongFull = 0, wrongPair = 0;
            // Verify every pixel on a representative set of columns including far right (> 8000, > 12000, > 18000).
            std::vector<int> checkCols;
            for (int x = 0; x < w; x += 17) checkCols.push_back(x);
            for (int x = std::max(0, w - 250); x < w; ++x) checkCols.push_back(x);
            for (int y = 40; y < 160; ++y) {
                for (const int x : checkCols) {
                    bool exact = true;
                    for (int dy = -maxOff; dy <= maxOff && exact; ++dy) {
                        const int ny = y + dy;
                        for (int dx = -maxOff; dx <= maxOff; ++dx) {
                            if (dx * dx + dy * dy > threshSq) continue;
                            const int nx = x + dx;
                            if (nx < 0 || ny < 0 || nx >= w || ny >= heights || !src.get(nx, ny)) {
                                exact = false;
                                break;
                            }
                        }
                    }
                    if (full.get(x, y) != exact) ++wrongFull;
                    if (pairA.get(x, y - 40) != exact) ++wrongPair;
                }
            }
            if (wrongFull > 0 || wrongPair > 0) {
                std::fprintf(stderr, "  edtPrecision w=%d r=%.4f: wrongFull=%d wrongPair=%d\n",
                             w, r, wrongFull, wrongPair);
            }
            CHECK(wrongFull == 0);
            CHECK(wrongPair == 0);
        }
    }
}

void shrinkZeroTests() {
    test = "WP-shrink-zero";
    std::string err;

    // Under artwork with shrink 0, 0.01, 0.02 and 0.03 mm on circles, triangles, letters and tints: MUST be written.
    const double pw = 60 * kMm, ph = 36 * kMm;
    const std::string mixed = pdfPage(
        "0 1 1 0 k " + circlePath(12 * kMm, 18 * kMm, 8 * kMm) + "f " +
        "1 0 0 0 k " + num(22 * kMm) + num(8 * kMm) + "m " + num(36 * kMm) + num(8 * kMm) + "l " +
        num(29 * kMm) + num(26 * kMm) + "l h f " +
        "0 0 0 1 k BT /F 16 Tf " + num(38 * kMm) + num(16 * kMm) + "Td (Ab) Tj ET " +
        "0.08 0 0 0 k " + rectPdf(38 * kMm, 6 * kMm, 16 * kMm, 6 * kMm) + "f",
        pw, ph);
    for (const double s : {0.0, 0.01, 0.02, 0.03}) {
        WhitePlateOptions o;
        o.labelPt[2] = pw; o.labelPt[3] = ph; o.shrinkMm = s; o.mode = WhitePlateOptions::Mode::UnderArtwork;
        WhitePlatePlan plan;
        const bool okP = planWhitePlate(mixed, o, {}, {}, &plan, &err);
        if (!okP) std::fprintf(stderr, "  shrinkZero s=%.2f plan FAIL: %s\n", s, err.c_str());
        CHECK(okP);
        if (!okP) continue;
        const std::string out = nextOut("sz_ok");
        const bool okW = writeWhitePlate(mixed, out, o, plan, nullptr, {}, {}, nullptr, &err);
        if (!okW) std::fprintf(stderr, "  shrinkZero s=%.2f write FAIL: %s\n", s, err.c_str());
        CHECK(okW);
    }

    // Shrink 0 on a 300 mm wide label with artwork over the full width: MUST be written.
    {
        const double lw = 300 * kMm, lh = 25 * kMm;
        const std::string wide300 = pdfPage("0 1 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 290 * kMm, 15 * kMm) + "f", lw, lh);
        WhitePlateOptions o;
        o.labelPt[2] = lw; o.labelPt[3] = lh; o.shrinkMm = 0.0; o.mode = WhitePlateOptions::Mode::UnderArtwork;
        WhitePlatePlan plan;
        CHECK(planWhitePlate(wide300, o, {}, {}, &plan, &err));
        const std::string out = nextOut("sz_300");
        const bool okW = writeWhitePlate(wide300, out, o, plan, nullptr, {}, {}, nullptr, &err);
        if (!okW) std::fprintf(stderr, "  shrinkZero 300mm write FAIL: %s\n", err.c_str());
        CHECK(okW);
    }

    // Planned with shrink 0, but white in the file is 0.05 mm too LARGE or 0.05 mm too SMALL:
    // MUST be refused by the shrink check alone (plan.mask = {}).
    {
        const double bw = 40 * kMm, bh = 40 * kMm;
        const std::string boxIn = pdfPage("0 1 1 0 k " + rectPdf(10 * kMm, 10 * kMm, 20 * kMm, 20 * kMm) + "f", bw, bh);
        WhitePlateOptions o0;
        o0.labelPt[2] = bw; o0.labelPt[3] = bh; o0.shrinkMm = 0.0; o0.mode = WhitePlateOptions::Mode::UnderArtwork;
        WhitePlatePlan pEmpty;
        std::copy_n(o0.labelPt, 4, pEmpty.areaPt);

        // 0.05 mm too large (white box expanded by 0.05 mm on each side).
        {
            WhitePlatePlan pBig;
            CHECK(planWhitePlate(boxIn, o0, {}, {}, &pBig, &err));
            pBig.contours = {ShapeLoop{{{9.95 * kMm, 9.95 * kMm}, {30.05 * kMm, 9.95 * kMm},
                                        {30.05 * kMm, 30.05 * kMm}, {9.95 * kMm, 30.05 * kMm}}}};
            pBig.mask = {};
            WhitePlateOptions bypass = o0; bypass.mode = WhitePlateOptions::Mode::WholeLabelArea;
            const std::string outBig = nextOut("sz_big");
            CHECK(writeWhitePlate(boxIn, outBig, bypass, pBig, nullptr, {}, {}, nullptr, &err));
            const bool accepted = checkWhitePlate(boxIn, outBig, o0, pEmpty, {}, {}, &err);
            if (accepted) std::fprintf(stderr, "  shrinkZero FAILED to refuse white 0.05 mm too large\n");
            CHECK(!accepted);
        }

        // 0.05 mm too small (planned with shrink 0.05 instead of 0).
        {
            WhitePlateOptions o05 = o0; o05.shrinkMm = 0.05;
            WhitePlatePlan pSmall;
            CHECK(planWhitePlate(boxIn, o05, {}, {}, &pSmall, &err));
            const std::string outSmall = nextOut("sz_small");
            CHECK(writeWhitePlate(boxIn, outSmall, o05, pSmall, nullptr, {}, {}, nullptr, &err));
            const bool accepted = checkWhitePlate(boxIn, outSmall, o0, pEmpty, {}, {}, &err);
            if (accepted) std::fprintf(stderr, "  shrinkZero FAILED to refuse white 0.05 mm too small\n");
            CHECK(!accepted);
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
#ifdef WHITE_MUTANT
    (void)argc;
    (void)argv;
    WHITE_PART();
    const int noticed = failuresOf[WHITE_MUTANT];
    std::printf("%s noticed the mistake %d time(s)\n", WHITE_MUTANT, noticed);
    return noticed > 0 ? 0 : 1;
#else
    if (argc > 2 && std::string(argv[1]) == "--gs") {
        emitGhostscriptSamples(argv[2]);
        return 0;
    }
    if (argc > 2 && std::string(argv[1]) == "--one") {
        runSingleFile(argv[2]);
        return 0;
    }
    if (argc > 3 && std::string(argv[1]) == "--corpus") {
        corpusTest(std::atoi(argv[2]), std::atoi(argv[3]));
        std::printf(failures ? "%d checks failed\n" : "All corpus checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (argc > 2 && std::string(argv[1]) == "--review4") {
        edtPrecisionTests();
        shrinkZeroTests();
        std::printf(failures ? "%d checks failed\n" : "All review4 checks passed\n", failures);
        return failures ? 1 : 0;
    }
    shapeTests();
    coreBoxAndShrink();
    inksAndWhiteObjects();
    barcodesRefusalsAndGeometry();
    tamperCheckTests();
    barcodeOrientationTests();
    stepRepeatRefusalTests();
    falseWhiteObjectTests();
    sharedResourceTests();
    reservedInkNameTests();
    shrink2DTests();
    whiteTextHolesAndFalseSliversTests();
    edtPrecisionTests();
    shrinkZeroTests();
    benchmark200x150();
    benchmark400x400();
    std::printf(failures ? "%d checks failed\n" : "All white plate checks passed\n", failures);
    return failures ? 1 : 0;
#endif
}
