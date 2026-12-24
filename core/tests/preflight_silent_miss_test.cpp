// Preflight silent-miss regressions: content that used to pass with no finding at all.
// Each case renders a real PDF through the same preflightDocument() path as "Check all pages".

#include "PdfSeparationEngine.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "export_tiff_test_support.h"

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

    // End to end: a page too large for the raster budget cannot have its ink coverage measured.
    tt::MiniPdf tall;
    tall.page("0 0 0 1 k 1 1 1 1 re f", "", "/MediaBox [0 0 3 14400]");
    CHECK(find(check("raster_refused", tall), "incomplete-scan", "ink coverage"));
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
    fs::remove_all(g_dir, ec);
    std::printf("Preflight silent-miss regressions: failures=%d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
