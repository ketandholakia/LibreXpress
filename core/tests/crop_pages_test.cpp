// Stage 1 Crop Pages core tests (docs/prepress/CROP_PAGES_SPEC.md section 8).
#include "PageBoxes.h"
#include "PageGeometry.h"
#include "PdfSeparationEngine.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {
using namespace pdffix;
namespace fs = std::filesystem;

int failures = 0;
std::string curTest = "setup";

void failed(int line, const char* expr) {
    ++failures;
    std::fprintf(stderr, "FAIL crop_pages_test [%s] line %d: %s\n", curTest.c_str(), line, expr);
}
#define CHECK(x) do { if (!(x)) failed(__LINE__, #x); } while (0)
#define REQUIRE(x) do { if (!(x)) { failed(__LINE__, #x); std::exit(1); } } while (0)

bool near(float a, float b, float tol = 0.05f) {
    return std::fabs(a - b) <= tol;
}

bool sameBox(const float a[4], const float b[4], float tol = 0.05f) {
    for (int i = 0; i < 4; ++i) {
        if (!near(a[i], b[i], tol)) return false;
    }
    return true;
}

struct TempDir {
    fs::path path = fs::temp_directory_path() / "crop_pages_core_test";
    TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
        REQUIRE(fs::create_directories(path, ec));
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

// Minimal valid N-page PDF with MediaBox [0 0 200 300] and optional TrimBox [10 10 190 290].
std::string makeMultiPagePdf(int pageCount, float w = 200.f, float h = 300.f) {
    std::vector<std::string> objects;
    objects.push_back("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
    std::ostringstream kids;
    for (int i = 0; i < pageCount; ++i) {
        if (i > 0) kids << ' ';
        kids << (3 + i) << " 0 R";
    }
    objects.push_back("2 0 obj\n<< /Type /Pages /Count " + std::to_string(pageCount) +
                      " /Kids [" + kids.str() + "] >>\nendobj\n");
    for (int i = 0; i < pageCount; ++i) {
        std::ostringstream page;
        page << (3 + i) << " 0 obj\n<< /Type /Page /Parent 2 0 R"
             << " /MediaBox [0 0 " << w << ' ' << h << "]"
             << " /TrimBox [10 10 " << (w - 10.f) << ' ' << (h - 10.f) << "]"
             << " >>\nendobj\n";
        objects.push_back(page.str());
    }
    std::string pdf = "%PDF-1.4\n";
    std::vector<size_t> offsets;
    offsets.push_back(0);
    for (const auto& obj : objects) {
        offsets.push_back(pdf.size());
        pdf += obj;
    }
    const size_t xrefPos = pdf.size();
    pdf += "xref\n0 " + std::to_string(offsets.size()) + "\n";
    pdf += "0000000000 65535 f \n";
    for (size_t i = 1; i < offsets.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010zu 00000 n \n", offsets[i]);
        pdf += buf;
    }
    pdf += "trailer\n<< /Size " + std::to_string(offsets.size()) + " /Root 1 0 R >>\n";
    pdf += "startxref\n" + std::to_string(xrefPos) + "\n%%EOF\n";
    return pdf;
}

std::string writePdfFile(const fs::path& dir, const std::string& name, const std::string& bytes) {
    const fs::path p = dir / name;
    std::ofstream out(p, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return p.u8string();
}

std::string readFileBytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

BoxChange cropMargins(int pageIndex, float w, float h, float left, float top, float right, float bottom) {
    BoxChange c;
    c.pageIndex = pageIndex;
    c.setCrop = true;
    c.crop[0] = left;
    c.crop[1] = top;
    c.crop[2] = w - right;
    c.crop[3] = h - bottom;
    return c;
}

}  // namespace

int main() {
    TempDir dir;
    const std::string input = writePdfFile(dir.path, "source4.pdf", makeMultiPagePdf(4, 200.f, 300.f));
    const std::string sourceBytes = readFileBytes(input);

    // 1. Margins on all pages (asymmetric).
    curTest = "all_pages";
    {
        const std::string out = (dir.path / "all_pages.pdf").u8string();
        std::vector<BoxChange> changes;
        for (int i = 0; i < 4; ++i) {
            changes.push_back(cropMargins(i, 200.f, 300.f, 10.f, 20.f, 15.f, 25.f));
        }
        std::string error;
        REQUIRE(writePageBoxes(input, out, changes, &error));

        PdfSeparationEngine eng;
        REQUIRE(eng.loadDocument(out, &error));
        CHECK(eng.pageCount() == 4);
        for (int i = 0; i < 4; ++i) {
            PageGeometry g;
            REQUIRE(eng.pageGeometry(i, &g, &error));
            CHECK(near(g.cropWidthPt, 175.f));
            CHECK(near(g.cropHeightPt, 255.f));
            const float expectedMedia[4] = {-10.f, -20.f, 190.f, 280.f};
            CHECK(sameBox(g.media, expectedMedia));
        }
    }

    // 2. Even / Odd filtering.
    curTest = "even_odd";
    {
        // Odd pages (1-based: 1 and 3 -> 0-based: 0 and 2)
        const std::string outOdd = (dir.path / "odd_only.pdf").u8string();
        std::vector<BoxChange> oddChanges = {
            cropMargins(0, 200.f, 300.f, 12.f, 12.f, 12.f, 12.f),
            cropMargins(2, 200.f, 300.f, 12.f, 12.f, 12.f, 12.f),
        };
        std::string error;
        REQUIRE(writePageBoxes(input, outOdd, oddChanges, &error));
        PdfSeparationEngine eng;
        REQUIRE(eng.loadDocument(outOdd, &error));
        for (int i = 0; i < 4; ++i) {
            PageGeometry g;
            REQUIRE(eng.pageGeometry(i, &g, &error));
            if (i == 0 || i == 2) {
                CHECK(near(g.cropWidthPt, 176.f));
                CHECK(near(g.cropHeightPt, 276.f));
            } else {
                CHECK(near(g.cropWidthPt, 200.f));
                CHECK(near(g.cropHeightPt, 300.f));
            }
        }

        // Even pages (1-based: 2 and 4 -> 0-based: 1 and 3)
        const std::string outEven = (dir.path / "even_only.pdf").u8string();
        std::vector<BoxChange> evenChanges = {
            cropMargins(1, 200.f, 300.f, 20.f, 10.f, 20.f, 10.f),
            cropMargins(3, 200.f, 300.f, 20.f, 10.f, 20.f, 10.f),
        };
        REQUIRE(writePageBoxes(input, outEven, evenChanges, &error));
        PdfSeparationEngine engEven;
        REQUIRE(engEven.loadDocument(outEven, &error));
        for (int i = 0; i < 4; ++i) {
            PageGeometry g;
            REQUIRE(engEven.pageGeometry(i, &g, &error));
            if (i == 1 || i == 3) {
                CHECK(near(g.cropWidthPt, 160.f));
                CHECK(near(g.cropHeightPt, 280.f));
            } else {
                CHECK(near(g.cropWidthPt, 200.f));
                CHECK(near(g.cropHeightPt, 300.f));
            }
        }
    }

    // 3. Page range (pages 2-3 of 4) and untargeted pages unchanged (all boxes).
    curTest = "range_and_untargeted";
    {
        const std::string out = (dir.path / "range_2_3.pdf").u8string();
        std::vector<BoxChange> changes = {
            cropMargins(1, 200.f, 300.f, 5.f, 15.f, 10.f, 20.f),
            cropMargins(2, 200.f, 300.f, 5.f, 15.f, 10.f, 20.f),
        };
        std::string error;
        REQUIRE(writePageBoxes(input, out, changes, &error));

        PdfSeparationEngine before, after;
        REQUIRE(before.loadDocument(input, &error));
        REQUIRE(after.loadDocument(out, &error));
        for (int idx : {0, 3}) {
            PageGeometry gb, ga;
            REQUIRE(before.pageGeometry(idx, &gb, &error));
            REQUIRE(after.pageGeometry(idx, &ga, &error));
            CHECK(sameBox(gb.media, ga.media));
            CHECK(sameBox(gb.crop, ga.crop));
            CHECK(gb.hasTrim == ga.hasTrim && sameBox(gb.trim, ga.trim));
            CHECK(gb.hasBleed == ga.hasBleed);
            CHECK(gb.hasArt == ga.hasArt);
        }
        for (int idx : {1, 2}) {
            PageGeometry g;
            REQUIRE(after.pageGeometry(idx, &g, &error));
            CHECK(near(g.cropWidthPt, 185.f));
            CHECK(near(g.cropHeightPt, 265.f));
        }
    }

    // 4. CropBox outside MediaBox rejected.
    curTest = "outside_media_rejected";
    {
        const std::string out = (dir.path / "outside_media.pdf").u8string();
        BoxChange bad = cropMargins(0, 200.f, 300.f, -5.f, 0.f, 0.f, 0.f);
        std::string error;
        PdfPublishResult pub;
        CHECK(!writePageBoxes(input, out, {bad}, {}, nullptr, nullptr, &pub, &error));
        CHECK(!error.empty());
        CHECK(!pub.committed);
        CHECK(!fs::exists(out));
        CHECK(readFileBytes(input) == sourceBytes);
    }

    // 5. No-area crop rejected.
    curTest = "no_area_rejected";
    {
        const std::string out = (dir.path / "no_area.pdf").u8string();
        BoxChange bad = cropMargins(0, 200.f, 300.f, 100.f, 0.f, 100.f, 0.f);
        std::string error;
        PdfPublishResult pub;
        CHECK(!writePageBoxes(input, out, {bad}, {}, nullptr, nullptr, &pub, &error));
        CHECK(pub.status == PdfPublishStatus::InvalidInput);
        CHECK(!fs::exists(out));
    }

    // 6. Verification failure path: mismatched expected CropBox fails verifyPageBoxes().
    curTest = "verification_failure";
    {
        const std::string cropped = (dir.path / "cropped_ok.pdf").u8string();
        std::string error;
        BoxChange actual = cropMargins(0, 200.f, 300.f, 10.f, 10.f, 10.f, 10.f);
        REQUIRE(writePageBoxes(input, cropped, {actual}, &error));
        CHECK(verifyPageBoxes(input, cropped, {actual}, &error));

        BoxChange mismatched = cropMargins(0, 200.f, 300.f, 25.f, 10.f, 10.f, 10.f);
        error.clear();
        CHECK(!verifyPageBoxes(input, cropped, {mismatched}, &error));
        CHECK(!error.empty());
        CHECK(readFileBytes(input) == sourceBytes);
    }

    if (failures > 0) {
        std::fprintf(stderr, "crop_pages_test: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("crop_pages_test: PASSED\n");
    return 0;
}
