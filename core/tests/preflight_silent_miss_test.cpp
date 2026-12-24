// Preflight silent-miss regressions: content that used to pass with no finding at all.
// Each case renders a real PDF through the same preflightDocument() path as "Check all pages".

#include "PdfSeparationEngine.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "export_tiff_test_support.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace pdffix;

namespace {

int g_failures = 0;
#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

const char* kBoxes = "/MediaBox [0 0 200 200] /TrimBox [20 20 180 180] /BleedBox [10 10 190 190]";
const char* kFont = "/Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
fs::path g_dir;

std::vector<PreflightFinding> check(const char* name, tt::MiniPdf& pdf,
                                    const PreflightProfile& profile = offsetProfile()) {
    const std::string path = (g_dir / (std::string(name) + ".pdf")).string();
    {
        const std::string bytes = pdf.build();
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        CHECK(f.good());
    }
    PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(path, &error));
    const auto reports = preflightDocument(engine, profile, nullptr, {});
    CHECK(reports.size() == 1 && reports[0].scanned);
    return reports.empty() ? std::vector<PreflightFinding>() : reports[0].findings;
}

const PreflightFinding* find(const std::vector<PreflightFinding>& findings, const std::string& code,
                             const std::string& text = "") {
    for (const auto& f : findings)
        if (f.code == code && f.message.find(text) != std::string::npos) return &f;
    return nullptr;
}

std::string axial(const std::string& space, const std::string& c0, const std::string& c1) {
    return "/Shading << /S << /ShadingType 2 /ColorSpace " + space +
           " /Coords [60 60 120 120] /Function << /FunctionType 2 /Domain [0 1] /C0 [" + c0 + "] /C1 [" + c1 +
           "] /N 1 >> >> >>";
}

void testShadings() {
    tt::MiniPdf rgb;
    rgb.page("/S sh", axial("/DeviceRGB", "1 0 0", "0 0 1"), kBoxes);
    const auto f = check("rgb_shading", rgb);
    CHECK(find(f, "rgb-color") && find(f, "rgb-color")->objectIds.size() == 1);

    tt::MiniPdf cmyk;
    cmyk.page("/S sh", axial("/DeviceCMYK", "1 0 0 0", "0 1 0 0"), kBoxes);
    CHECK(!find(check("cmyk_shading", cmyk), "rgb-color"));

    tt::MiniPdf spot;
    spot.page("/S sh", axial(tt::sepCs("SpotGrad", "0 1 0 0"), "0", "1"), kBoxes);
    CHECK(find(check("spot_shading", spot), "spot-color", "SpotGrad"));
}

// The page paints away from the pattern origin, where the tile artwork used to be clipped away.
std::vector<PreflightFinding> checkPattern(const char* name, const std::string& tile, const std::string& resources,
                                           const PreflightProfile& profile = offsetProfile()) {
    tt::MiniPdf pdf;
    const int pattern = pdf.stream(
        "/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 10 10] /XStep 10 /YStep 10 "
        "/Resources << " + resources + " >>", tile);
    pdf.page("/Pattern cs /P1 scn 60 60 50 50 re f", "/Pattern << /P1 " + std::to_string(pattern) + " 0 R >>", kBoxes);
    return check(name, pdf, profile);
}

void testTilingPatterns() {
    const auto rgb = checkPattern("rgb_tile", "1 0 0 rg 0 0 8 8 re f", "");
    CHECK(find(rgb, "rgb-color", "tiling-pattern"));
    CHECK(!find(checkPattern("cmyk_tile", "0 1 0 0 k 0 0 8 8 re f", ""), "rgb-color"));
    CHECK(find(checkPattern("spot_tile", "/CS cs 1 scn 0 0 8 8 re f",
                            "/ColorSpace << /CS " + tt::sepCs("TileSpot", "0 1 0 0") + " >>"),
               "spot-color", "TileSpot"));
    CHECK(find(checkPattern("reg_tile", "1 1 1 1 k 0 0 8 8 re f", ""), "registration-color", "tiling-pattern"));
    CHECK(find(checkPattern("tac_tile", "1 1 1 0.5 k 0 0 8 8 re f", ""), "tac", "tiling-pattern"));

    PreflightProfile off = offsetProfile();
    off.rules["rgb-color"].enabled = false;
    CHECK(!find(checkPattern("rgb_tile_off", "1 0 0 rg 0 0 8 8 re f", "", off), "rgb-color"));
}

void testGrayBlackText() {
    tt::MiniPdf gray;
    gray.page("BT /F1 12 Tf 0 g 60 100 Td (Black) Tj ET", kFont, kBoxes);
    const auto g = check("gray_text", gray);
    CHECK(find(g, "black-text-gray") && find(g, "black-text-gray")->objectIds.size() == 1);
    CHECK(!find(g, "black-text-no-overprint"));  // that finding drives the CMYK-only fix-up

    tt::MiniPdf cmyk;
    cmyk.page("BT /F1 12 Tf 0 0 0 1 k 60 100 Td (Black) Tj ET", kFont, kBoxes);
    const auto c = check("cmyk_text", cmyk);
    CHECK(!find(c, "black-text-gray"));
    CHECK(find(c, "black-text-no-overprint"));

    tt::MiniPdf mid;
    mid.page("BT /F1 12 Tf 0.5 g 60 100 Td (Gray) Tj ET", kFont, kBoxes);
    CHECK(!find(check("mid_gray_text", mid), "black-text-gray"));
}

void testDeviceNSpots() {
    tt::MiniPdf pdf;
    const int fn = pdf.stream("/FunctionType 4 /Domain [0 1 0 1 0 1] /Range [0 1 0 1 0 1 0 1]", "{pop pop pop 0 0 0 0}");
    pdf.page("/CS cs 1 1 1 scn 60 60 50 50 re f",
             "/ColorSpace << /CS [/DeviceN [/Cyan /SpotOne /SpotTwo] /DeviceCMYK " + std::to_string(fn) + " 0 R] >>",
             kBoxes);
    const auto f = check("devicen", pdf);
    CHECK(find(f, "spot-color", "\"SpotOne\""));
    CHECK(find(f, "spot-color", "\"SpotTwo\""));
    CHECK(!find(f, "spot-color", "Cyan"));
}

void testBoxesOutsideMedia() {
    tt::MiniPdf bad;
    bad.page("0 0 0 1 k 60 60 50 50 re f", "", "/MediaBox [0 0 200 200] /TrimBox [-50 -50 400 400]");
    CHECK(find(check("trim_outside", bad), "box-outside-media"));
    tt::MiniPdf good;
    good.page("0 0 0 1 k 60 60 50 50 re f", "", kBoxes);
    const auto f = check("trim_inside", good);
    CHECK(!find(f, "box-outside-media") && !find(f, "media-box-invalid"));

    PageGeometry geometry;
    geometry.available = true;
    geometry.mediaValid = false;
    CHECK(find(runPreflight(PageObjects(), offsetProfile(), &geometry), "media-box-invalid"));
}

void testUnavailableInspection() {
    std::vector<PreflightFinding> findings = {{Severity::Info, "overprint", "x", {}}};
    PreflightProfile profile = offsetProfile();
    addUnavailableFinding(&findings, profile, geometryUnavailableMessage("boom"));
    CHECK(findings.size() == 2 && findings[0].code == "incomplete-scan");
    CHECK(findings[0].severity == Severity::Warning && findings[0].message.find("boom") != std::string::npos);
    profile.rules["incomplete-scan"].enabled = false;
    addUnavailableFinding(&findings, profile, "off");
    CHECK(findings.size() == 2);
}

const char* kOverprint = "/ExtGState << /OP << /Type /ExtGState /OP true /op true /OPM 1 >> >>";

/** Two overprinting strips, each within the limit, that add up to `sum` % where they cross. */
std::string strips(double x, double y, double w, double h, const char* first, const char* second) {
    char rect[160];
    std::snprintf(rect, sizeof(rect), "%.3f %.3f %.3f %.3f re f\n", x, y, w, h);
    return std::string("/OP gs ") + first + " k " + rect + second + " k " + rect;
}

TacMeasurement measure(const char* name, tt::MiniPdf& pdf, double maxPixels = kTacMaxPagePixels,
                       const std::atomic<bool>* cancel = nullptr) {
    const std::string path = (g_dir / (std::string(name) + ".pdf")).string();
    {
        const std::string bytes = pdf.build();
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        CHECK(f.good());
    }
    PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(path, &error));
    PageObjects objects;
    CHECK(engine.scanObjects(0, &objects, &error));
    return measurePageProcessTac(engine, 0, objects.pageWidthPt, objects.pageHeightPt, RenderUsage::Print, cancel,
                                 &error, maxPixels);
}

void testSmallInkOverlaps() {
    const std::string big = "/MediaBox [0 0 2400 1200] /TrimBox [0 0 2400 1200] /BleedBox [0 0 2400 1200]";

    // The reported case: a 1 pt wide 400 % overlap on a 2400 pt page, with its position.
    tt::MiniPdf thin;
    thin.page(strips(1800.3, 300, 1, 200, "1 1 0 0", "0 0 1 1"), kOverprint, big);
    const auto f = check("thin_overlap", thin);
    const auto* tac = find(f, "tac", "Rendered process TAC reaches 400%");
    CHECK(tac && tac->objectIds.empty());
    CHECK(tac && tac->message.find("at x 635.") != std::string::npos);  // 1800.8 pt = 635.3 mm

    // Any sub-pixel position is found, including across tile edges (near x = 799.7 pt and y = 600 pt here).
    for (int i = 0; i < 12; ++i) {
        tt::MiniPdf at;
        const double x = 799.0 + i * 0.137, y = 599.0 + i * 0.171;
        at.page(strips(x, y, 1, 1, "1 1 0 0", "0 0 1 1"), kOverprint, big);
        const TacMeasurement m = measure("overlap_at", at);
        CHECK(m.available && m.maxRenderedProcessTacPercent > 399.f);
        CHECK(std::fabs(m.peakXPt - (x + 0.5)) < 0.6 && std::fabs(m.peakYPt - (1200.0 - y - 0.5)) < 0.6);
    }

    // Finer sampling must not invent ink: a thin overlap within the limit, and shapes that only touch.
    tt::MiniPdf within;
    within.page(strips(1800.3, 300, 1, 200, "1 1 0 0", "0 0 0.9 0") +
                    "1 1 1 0 k 100 100 50.3 50 re f 0 0 0 1 k 150.3 100 50 50 re f\n",
                kOverprint, big);
    CHECK(!find(check("within_limit", within), "tac"));

    // Every spot adds a plane to each tile. MuPDF renders at most 32 inks (4 process + 28 spots): that many must
    // fit the memory budget on a large page, and a page with more must be reported as not checked.
    for (const int count : {28, 29}) {
        tt::MiniPdf manySpots;
        std::string spaces = "/ColorSpace <<", paint;
        for (int i = 0; i < count; ++i) {
            const std::string id = std::to_string(i);
            spaces += " /S" + id + " " + tt::sepCs("Ink" + id, "0 0.1 0 0");
            paint += "/S" + id + " cs 1 scn " + std::to_string(20 + 30 * i) + " 20 10 10 re f\n";
        }
        manySpots.page(paint + strips(1800.3, 300, 1, 200, "1 1 0 0", "0 0 1 1"), spaces + " >> " + kOverprint, big);
        const auto spots = check("many_spots", manySpots);
        CHECK((find(spots, "tac", "Rendered process TAC reaches 400%") != nullptr) == (count == 28));
        CHECK((find(spots, "incomplete-scan", "ink coverage") != nullptr) == (count == 29));
    }

    // A narrow, very tall page used to exceed the raster budget and was not measured at all.
    tt::MiniPdf tall;
    tall.page(strips(1, 9000, 1, 1, "1 1 0 0", "0 0 1 1"), kOverprint, "/MediaBox [0 0 3 14400]");
    const auto t = check("tall_page", tall);
    CHECK(find(t, "tac", "Rendered process TAC reaches 400%"));
    CHECK(!find(t, "incomplete-scan"));

    // A page over the pixel budget is still sampled, and says what it can miss.
    tt::MiniPdf huge;
    huge.page(strips(1000, 300, 200, 200, "1 1 0 0", "0 0 1 1"), kOverprint, big);
    const TacMeasurement reduced = measure("reduced", huge, 1e6);
    CHECK(reduced.available && reduced.maxRenderedProcessTacPercent > 399.f);
    CHECK(reduced.unreliableBelowPt > 3.f && reduced.unreliableBelowPt < 4.f);
    PageObjects page;
    CHECK(find(runPreflight(page, offsetProfile(), nullptr, nullptr, nullptr, &reduced), "incomplete-scan",
               "narrower than"));

    // Cancelling stops between tiles and never yields a measurement.
    const std::atomic<bool> cancel{true};
    CHECK(!measure("cancelled", huge, kTacMaxPagePixels, &cancel).available);

    // The hover readout's detail raster survives a check of the same engine.
    const std::string path = (g_dir / "thin_overlap.pdf").string();
    PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(path, &error));
    PageSeparation shown;
    CHECK(engine.extractRegion(0, 1790, 700, 1810, 720, 4.f, &shown, &error));
    InkSample sample;
    CHECK(engine.sampleInk(shown, 5, 5, true, &sample));
    CHECK(preflightDocument(engine, offsetProfile(), nullptr, {}).size() == 1);
    CHECK(engine.sampleInk(shown, 5, 5, true, &sample));
}

}  // namespace

int main() {
    g_dir = fs::temp_directory_path() / "pdffix_preflight_silent_miss_test";
    std::error_code ec;
    fs::remove_all(g_dir, ec);
    fs::create_directories(g_dir, ec);
    testShadings();
    testTilingPatterns();
    testGrayBlackText();
    testDeviceNSpots();
    testBoxesOutsideMedia();
    testUnavailableInspection();
    testSmallInkOverlaps();
    fs::remove_all(g_dir, ec);
    std::printf("Preflight silent-miss regressions: failures=%d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
