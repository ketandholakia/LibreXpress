// QR-6: Core Correctness and Resource Limits Qualification Suite.
// Covers H7 (hostile traversal & raster limits), H11 (font inspection completeness),
// M10 (transformed stroke geometry), M11 (rendered process TAC vs nominal sum),
// M18 (numeric & transactional JSON validation), and M19 (page-box geometry).

#include "ObjectModel.h"
#include "PageBoxes.h"
#include "PageGeometry.h"
#include "PdfSeparationEngine.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "export/ExportGeometry.h"
#include "export/ExportPlanner.h"
#include "export/ExportTypes.h"
#include "export/ExportValidation.h"
#include "export_tiff_test_support.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;
#define CHECK(expr)                                                                     \
    do {                                                                                \
        if (!(expr)) {                                                                  \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);        \
            ++g_failures;                                                               \
        }                                                                               \
    } while (0)

struct TempDir {
    fs::path path;
    explicit TempDir(const char* name) {
        path = fs::temp_directory_path() / name;
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    std::string file(const std::string& n) const { return (path / n).string(); }
};

void writeBytes(const std::string& path, const std::string& bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    CHECK(f.good());
}

std::string buildPdf(const std::vector<std::string>& objects, int rootObj = 1) {
    std::ostringstream out;
    out << "%PDF-1.4\n";
    std::vector<long> off(objects.size() + 1, 0);
    for (size_t i = 0; i < objects.size(); ++i) {
        off[i + 1] = static_cast<long>(out.tellp());
        out << (i + 1) << " 0 obj\n" << objects[i] << "\nendobj\n";
    }
    const long xref = static_cast<long>(out.tellp());
    out << "xref\n0 " << (objects.size() + 1) << "\n0000000000 65535 f \n";
    for (size_t i = 1; i <= objects.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010ld 00000 n \n", off[i]);
        out << buf;
    }
    out << "trailer\n<< /Size " << (objects.size() + 1) << " /Root " << rootObj << " 0 R >>\n";
    out << "startxref\n" << xref << "\n%%EOF\n";
    return out.str();
}

std::string ref(int obj) { return std::to_string(obj) + " 0 R"; }

bool hasFinding(const std::vector<pdffix::PreflightFinding>& fsList, const std::string& code) {
    for (const auto& f : fsList)
        if (f.code == code) return true;
    return false;
}

const pdffix::FontInfo* findFont(const pdffix::PageGeometry& g, const std::string& name) {
    for (const auto& f : g.fonts)
        if (f.name == name) return &f;
    return nullptr;
}

void testH7BoundsAndCycles(const TempDir& tmp) {
    // 1. Cyclic Form XObjects (Fm1 -> Fm2 -> Fm1)
    {
        // obj 1: Catalog, 2: Pages, 3: Page, 4: Contents, 5: Fm1, 6: Fm2
        const std::string p = tmp.file("h7_cycle.pdf");
        writeBytes(p, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /XObject << /Fm1 5 0 R >> >> /Contents 4 0 R >>",
            "<< /Length 1 >>\nstream\n \nendstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 10 10] /Resources << /XObject << /Fm2 6 0 R >> >> /Length 1 >>\nstream\n \nendstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 10 10] /Resources << /XObject << /Fm1 5 0 R >> >> /Length 1 >>\nstream\n \nendstream"
        }));
        pdffix::PdfSeparationEngine eng;
        std::string err;
        CHECK(eng.loadDocument(p, &err));
        pdffix::PageGeometry geom;
        CHECK(eng.pageGeometry(0, &geom, &err));
        CHECK(geom.fontInspectionIncomplete);
        CHECK(geom.fontCycleDetected);
        CHECK(geom.resourceVisits <= 10);
        CHECK(geom.transparencyInspectionIncomplete);
        pdffix::PageObjects po;
        CHECK(eng.scanObjects(0, &po, &err));
        auto findings = pdffix::runPreflight(po, pdffix::labelFlexoProfile(), &geom);
        CHECK(hasFinding(findings, "incomplete-scan"));
    }

    // 2. Deeply nested Form XObjects (> 16 levels) -> hits depth cap cleanly
    {
        std::vector<std::string> objs = {
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /XObject << /F0 5 0 R >> >> /Contents 4 0 R >>",
            "<< /Length 1 >>\nstream\n \nendstream"
        };
        const int depthCount = 20;
        for (int i = 0; i < depthCount; ++i) {
            const int nextObj = 5 + i + 1;
            const std::string res = (i + 1 < depthCount)
                ? "/Resources << /XObject << /F" + std::to_string(i + 1) + " " + ref(nextObj) + " >> >>"
                : "/Resources << >>";
            objs.push_back("<< /Type /XObject /Subtype /Form /BBox [0 0 10 10] " + res +
                           " /Length 1 >>\nstream\n \nendstream");
        }
        const std::string p = tmp.file("h7_deep.pdf");
        writeBytes(p, buildPdf(objs));
        pdffix::PdfSeparationEngine eng;
        std::string err;
        CHECK(eng.loadDocument(p, &err));
        pdffix::PageGeometry geom;
        CHECK(eng.pageGeometry(0, &geom, &err));
        CHECK(geom.fontInspectionIncomplete);
        CHECK(!geom.fontCycleDetected);
        CHECK(geom.transparencyInspectionIncomplete);
    }

    // 3. Shared acyclic DAG Form XObject (referenced twice): complete, no false cycle!
    {
        const std::string p = tmp.file("h7_shared_dag.pdf");
        writeBytes(p, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /XObject << /A 5 0 R /B 6 0 R >> >> /Contents 4 0 R >>",
            "<< /Length 1 >>\nstream\n \nendstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 10 10] /Resources << /XObject << /Leaf 7 0 R >> >> /Length 1 >>\nstream\n \nendstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 10 10] /Resources << /XObject << /Leaf 7 0 R >> >> /Length 1 >>\nstream\n \nendstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 10 10] /Resources << /Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /SharedDagFont >> >> >> /Length 1 >>\nstream\n \nendstream"
        }));
        pdffix::PdfSeparationEngine eng;
        std::string err;
        CHECK(eng.loadDocument(p, &err));
        pdffix::PageGeometry geom;
        CHECK(eng.pageGeometry(0, &geom, &err));
        CHECK(!geom.fontInspectionIncomplete);
        CHECK(!geom.transparencyInspectionIncomplete);
        CHECK(findFont(geom, "SharedDagFont") != nullptr);
    }

    // 4. Extreme tall-page aspect ratio (100 pt x 2,000,000 pt) rejected before pixmap allocation,
    //    followed by valid page extraction on a normal PDF.
    {
        const std::string tallPath = tmp.file("h7_tall.pdf");
        writeBytes(tallPath, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 2000000] /Resources << >> /Contents 4 0 R >>",
            "<< /Length 22 >>\nstream\n0 0 0 1 k 0 0 10 10 re f\nendstream"
        }));
        pdffix::PdfSeparationEngine eng;
        std::string err;
        CHECK(eng.loadDocument(tallPath, &err));
        pdffix::PageSeparation sep;
        CHECK(!eng.extractPage(0, 4000, &sep, &err));
        CHECK(err.find("budget") != std::string::npos);

        // Aspect ratio that passes scaledHeight check (80,000 <= 64,000,000) but exceeds
        // the checked pixel/byte budget (4,000 * 80,000 = 320,000,000 px > 64,000,000 px).
        const std::string areaPath = tmp.file("h7_area_budget.pdf");
        writeBytes(areaPath, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 2000] /Resources << >> /Contents 4 0 R >>",
            "<< /Length 22 >>\nstream\n0 0 0 1 k 0 0 10 10 re f\nendstream"
        }));
        CHECK(eng.loadDocument(areaPath, &err));
        CHECK(!eng.extractPage(0, 4000, &sep, &err));
        CHECK(err.find("memory safety budget") != std::string::npos);
        // NaN region coordinates / scale rejected cleanly
        const float nanV = std::numeric_limits<float>::quiet_NaN();
        CHECK(!eng.extractRegion(0, nanV, 0.f, 10.f, 10.f, 1.f, &sep, &err));
        CHECK(!eng.extractRegion(0, 0.f, 0.f, 10.f, 10.f, -1.f, &sep, &err));

        // Subsequent valid document still works
        const std::string okPath = tmp.file("h7_ok_after.pdf");
        writeBytes(okPath, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << >> /Contents 4 0 R >>",
            "<< /Length 23 >>\nstream\n0 0 0 1 k 10 10 20 20 re f\nendstream"
        }));
        CHECK(eng.loadDocument(okPath, &err));
        CHECK(eng.extractPage(0, 200, &sep, &err));
    }

    // 5. Checked arithmetic overflow detection
    {
        std::uint64_t out = 0;
        CHECK(!pdffix::pexport::checkedMul(1ULL << 40, 1ULL << 40, &out));
        CHECK(!pdffix::pexport::checkedAdd(std::numeric_limits<std::uint64_t>::max(), 1, &out));
        bool ov = false;
        pdffix::pexport::planePayloadBytes(0xFFFFFFFFu, 0xFFFFFFFFu, 4, 8, &ov);
        CHECK(ov);
    }

    // 6. Spot resource cap (> 256 Separation entries) sets spotInspectionIncomplete & incomplete-scan
    {
        std::ostringstream cs;
        cs << "<< ";
        std::vector<std::string> objs = {
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "",
            "<< /Length 1 >>\nstream\n \nendstream",
            "<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0 0 0] /N 1 >>"
        };
        for (int i = 0; i < 260; ++i) {
            cs << "/S" << i << " [/Separation /Spot" << i << " /DeviceCMYK 5 0 R] ";
        }
        cs << ">>";
        objs[2] = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ColorSpace " +
                  cs.str() + " >> /Contents 4 0 R >>";
        const std::string spPath = tmp.file("h7_spot_cap.pdf");
        writeBytes(spPath, buildPdf(objs));
        pdffix::PdfSeparationEngine eng;
        std::string err;
        CHECK(eng.loadDocument(spPath, &err));
        pdffix::PageGeometry geom;
        CHECK(eng.pageGeometry(0, &geom, &err));
        CHECK(geom.spotInspectionIncomplete);
        pdffix::PageObjects po;
        CHECK(eng.scanObjects(0, &po, &err));
        auto findings = pdffix::runPreflight(po, pdffix::labelFlexoProfile(), &geom);
        CHECK(hasFinding(findings, "incomplete-scan"));
    }
}

void testH11FontInspection(const TempDir& tmp) {
    // Direct embedded, direct unembedded, FontDescriptor without FontFile*, malformed FontFile,
    // Type 0 with DescendantFonts, nested Form font, Pattern font, Annotation AP font, valid/malformed Type 3
    const std::string p = tmp.file("h11_fonts.pdf");
    writeBytes(p, buildPdf({
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] "
        "/Resources << /Font << /FEmb 5 0 R /FUnemb 7 0 R /FFdOnly 8 0 R /FMal 10 0 R /FT0 12 0 R /FT3Ok 15 0 R /FT3Bad 17 0 R >> "
        "/XObject << /Fm 18 0 R >> /Pattern << /Pat 20 0 R >> >> "
        "/Annots [22 0 R] /Contents 4 0 R >>",
        "<< /Length 1 >>\nstream\n \nendstream",
        // 5: Embedded Type1
        "<< /Type /Font /Subtype /Type1 /BaseFont /ABCDEF+EmbType1 /FontDescriptor 6 0 R >>",
        "<< /Type /FontDescriptor /FontName /ABCDEF+EmbType1 /FontFile2 24 0 R >>",
        // 7: Unembedded Type1 (no descriptor)
        "<< /Type /Font /Subtype /Type1 /BaseFont /UnembNoFd >>",
        // 8: FontDescriptor without FontFile* -> NOT embedded!
        "<< /Type /Font /Subtype /TrueType /BaseFont /FdWithoutStream /FontDescriptor 9 0 R >>",
        "<< /Type /FontDescriptor /FontName /FdWithoutStream >>",
        // 10: Malformed FontFile2 (Length 0 stream)
        "<< /Type /Font /Subtype /TrueType /BaseFont /MalformedStreamFont /FontDescriptor 11 0 R >>",
        "<< /Type /FontDescriptor /FontName /MalformedStreamFont /FontFile2 25 0 R >>",
        // 12: Type0 with DescendantFonts -> Embedded
        "<< /Type /Font /Subtype /Type0 /BaseFont /Type0Emb /DescendantFonts [13 0 R] >>",
        "<< /Type /Font /Subtype /CIDFontType2 /BaseFont /Type0Emb /FontDescriptor 14 0 R >>",
        "<< /Type /FontDescriptor /FontName /Type0Emb /FontFile2 24 0 R >>",
        // 15: Valid Type3 with CharProcs stream -> Embedded
        "<< /Type /Font /Subtype /Type3 /Name /T3Ok /FontBBox [0 0 1 1] /FontMatrix [0.001 0 0 0.001 0 0] /CharProcs << /a 16 0 R >> >>",
        "<< /Length 1 >>\nstream\n \nendstream",
        // 17: Malformed Type3 (missing CharProcs) -> Malformed
        "<< /Type /Font /Subtype /Type3 /Name /T3Bad /FontBBox [0 0 1 1] /FontMatrix [0.001 0 0 0.001 0 0] >>",
        // 18: Nested Form with unembedded font 19
        "<< /Type /XObject /Subtype /Form /BBox [0 0 10 10] /Resources << /Font << /FFm 19 0 R >> >> /Length 1 >>\nstream\n \nendstream",
        "<< /Type /Font /Subtype /Type1 /BaseFont /NestedFormUnemb >>",
        // 20: PatternType 1 with unembedded font 21
        "<< /Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 10 10] /XStep 10 /YStep 10 /Resources << /Font << /FPat 21 0 R >> >> /Length 1 >>\nstream\n \nendstream",
        "<< /Type /Font /Subtype /Type1 /BaseFont /PatternUnemb >>",
        // 22: Annotation with /AP /N stream 23
        "<< /Type /Annot /Subtype /Widget /Rect [0 0 20 20] /AP << /N 23 0 R >> >>",
        "<< /Type /XObject /Subtype /Form /BBox [0 0 20 20] /Resources << /Font << /FAp 26 0 R >> >> /Length 1 >>\nstream\n \nendstream",
        // 24: Valid non-empty font stream
        "<< /Length 4 >>\nstream\nFONT\nendstream",
        // 25: Empty (Length 0) malformed font stream
        "<< /Length 0 >>\nstream\n\nendstream",
        // 26: Annot AP unembedded font
        "<< /Type /Font /Subtype /Type1 /BaseFont /AnnotApUnemb >>"
    }));
    pdffix::PdfSeparationEngine eng;
    std::string err;
    CHECK(eng.loadDocument(p, &err));
    pdffix::PageGeometry geom;
    CHECK(eng.pageGeometry(0, &geom, &err));
    CHECK(!geom.fontInspectionIncomplete);

    const auto* fEmb = findFont(geom, "ABCDEF+EmbType1");
    CHECK(fEmb && fEmb->embedded && fEmb->status == pdffix::FontStatus::Embedded);

    const auto* fUnemb = findFont(geom, "UnembNoFd");
    CHECK(fUnemb && !fUnemb->embedded && fUnemb->status == pdffix::FontStatus::NotEmbedded);

    const auto* fFdOnly = findFont(geom, "FdWithoutStream");
    CHECK(fFdOnly && !fFdOnly->embedded && fFdOnly->status == pdffix::FontStatus::NotEmbedded);

    const auto* fMal = findFont(geom, "MalformedStreamFont");
    CHECK(fMal && !fMal->embedded && fMal->status == pdffix::FontStatus::Malformed);

    const auto* fT0 = findFont(geom, "Type0Emb");
    CHECK(fT0 && fT0->embedded && fT0->status == pdffix::FontStatus::Embedded);

    const auto* fT3Ok = findFont(geom, "T3Ok");
    CHECK(fT3Ok && fT3Ok->type3 && fT3Ok->embedded && fT3Ok->status == pdffix::FontStatus::NotApplicable);

    const auto* fT3Bad = findFont(geom, "T3Bad");
    CHECK(fT3Bad && fT3Bad->type3 && !fT3Bad->embedded && fT3Bad->status == pdffix::FontStatus::Malformed);

    // Confirm valid Type 3 is not reported by font-not-embedded
    pdffix::PageObjects po;
    CHECK(eng.scanObjects(0, &po, &err));
    auto findings = pdffix::runPreflight(po, pdffix::labelFlexoProfile(), &geom);
    bool t3OkFlagged = false;
    for (const auto& f : findings) {
        if (f.code == "font-not-embedded" && f.message.find("T3Ok") != std::string::npos)
            t3OkFlagged = true;
    }
    CHECK(!t3OkFlagged);

    const auto* fForm = findFont(geom, "NestedFormUnemb");
    CHECK(fForm && !fForm->embedded && fForm->fromNestedForm);

    const auto* fPat = findFont(geom, "PatternUnemb");
    CHECK(fPat && !fPat->embedded && fPat->fromNestedForm);

    const auto* fAp = findFont(geom, "AnnotApUnemb");
    CHECK(fAp && !fAp->embedded && fAp->inAnnotation);
}

void testM10StrokeGeometry(const TempDir& tmp) {
    // 0: uniform scale (2,2) * 1 w -> 2.0 pt
    // 1: non-uniform scale (10, 0.01) * 1 w -> min=0.01 pt (hairline!), max=10.0 pt
    // 2: pure shear [1 0 4 1] * 0.5 w -> sigma_min = 0.5 * sqrt((18 - sqrt(320))/2) ~ 0.118 pt (< 0.25 pt hairline!)
    // 3: zero-width operator 0 w -> isHairlineOperator=true, strokeWidthPt=0
    const std::string s =
        "q 2 0 0 2 0 0 cm 1 w 0 0 0 1 K 10 10 m 20 10 l S Q\n"
        "q 10 0 0 0.01 0 0 cm 1 w 0 0 0 1 K 1 100 m 2 100 l S Q\n"
        "q 1 0 4 1 0 0 cm 0.5 w 0 0 0 1 K 10 20 m 20 20 l S Q\n"
        "q 0 w 0 0 0 1 K 10 30 m 20 30 l S Q\n";
    const std::string p = tmp.file("m10_strokes.pdf");
    writeBytes(p, buildPdf({
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << >> /Contents 4 0 R >>",
        "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream"
    }));
    pdffix::PdfSeparationEngine eng;
    std::string err;
    CHECK(eng.loadDocument(p, &err));
    pdffix::PageObjects po;
    CHECK(eng.scanObjects(0, &po, &err));
    CHECK(po.objects.size() == 4);
    CHECK(po.objects[0].strokeWidthKnown && std::fabs(po.objects[0].strokeWidthPt - 2.0f) < 1e-3f);
    CHECK(po.objects[1].strokeWidthKnown && std::fabs(po.objects[1].strokeWidthPt - 0.01f) < 1e-3f &&
          std::fabs(po.objects[1].strokeWidthMaxPt - 10.0f) < 1e-2f);
    const double expectedShearMin = 0.5 * std::sqrt(0.5 * (18.0 - std::sqrt(320.0)));
    CHECK(po.objects[2].strokeWidthKnown &&
          std::fabs(po.objects[2].strokeWidthPt - expectedShearMin) < 1e-3f &&
          po.objects[2].strokeWidthPt < 0.25f);
    CHECK(po.objects[3].strokeWidthKnown && po.objects[3].isHairlineOperator &&
          po.objects[3].strokeWidthPt == 0.f);

    auto findings = pdffix::runPreflight(po, pdffix::labelFlexoProfile());
    bool foundHairline = false;
    for (const auto& f : findings) {
        if (f.code == "hairline") {
            foundHairline = true;
            // Objects 1, 2, 3 flagged; object 0 (2 pt) not flagged
            CHECK(f.objectIds.size() == 3);
        }
    }
    CHECK(foundHairline);

    // Even when minLineWidthPt == 0, 0 w hairline operator must still be flagged
    pdffix::PreflightLimits zeroMin;
    zeroMin.minLineWidthPt = 0.f;
    auto zeroFindings = pdffix::runPreflight(po, zeroMin);
    bool zeroHairlineFound = false;
    for (const auto& f : zeroFindings) {
        if (f.code == "hairline") {
            zeroHairlineFound = true;
            CHECK(f.objectIds.size() == 1 && f.objectIds[0] == 3);
        }
    }
    CHECK(zeroHairlineFound);

    // /UserUnit 2: MuPDF scales page CTM by UserUnit once; 0.2 w -> 0.4 pt (neither 0.2 nor 0.8)
    {
        const std::string su = "0.2 w 0 0 0 1 K 10 10 m 50 10 l S\n";
        const std::string up = tmp.file("m10_userunit.pdf");
        writeBytes(up, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /UserUnit 2 /Resources << >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(su.size()) + " >>\nstream\n" + su + "\nendstream"
        }));
        pdffix::PdfSeparationEngine ueng;
        CHECK(ueng.loadDocument(up, &err));
        pdffix::PageObjects upo;
        CHECK(ueng.scanObjects(0, &upo, &err));
        CHECK(upo.objects.size() == 1);
        CHECK(upo.objects[0].strokeWidthKnown && std::fabs(upo.objects[0].strokeWidthPt - 0.4f) < 1e-3f);
    }
}

void testM11TacCorrectness(const TempDir& tmp) {
    // 1. Overlapping Cyan (100%) + M+Y+K (300%) with op=true, OPM=1:
    //    Single-object nominal max = 300% (within 300% limit!),
    //    Rendered process TAC = 400% -> flagged when raster is passed!
    const std::string sOpm1 =
        "1 0 0 0 k 0 0 100 100 re f\n"
        "/GS1 gs 0 1 1 1 k 20 20 60 60 re f\n";
    const std::string pOpm1 = tmp.file("m11_opm1.pdf");
    writeBytes(pOpm1, buildPdf({
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources "
        "<< /ExtGState << /GS1 << /Type /ExtGState /op true /OPM 1 >> >> >> /Contents 4 0 R >>",
        "<< /Length " + std::to_string(sOpm1.size()) + " >>\nstream\n" + sOpm1 + "\nendstream"
    }));
    pdffix::PdfSeparationEngine eng;
    std::string err;
    CHECK(eng.loadDocument(pOpm1, &err));
    pdffix::PageObjects po;
    pdffix::PageSeparation sep;
    CHECK(eng.scanObjects(0, &po, &err));
    CHECK(eng.extractPage(0, 200, &sep, &err, false, pdffix::RenderUsage::Print));
    const auto tacM = pdffix::measureRenderedProcessTac(sep);
    CHECK(tacM.available && tacM.rasterSampled && tacM.maxRenderedProcessTacPercent > 395.f);
    auto findingsWithRaster = pdffix::runPreflight(po, pdffix::labelFlexoProfile(), nullptr, &sep);
    CHECK(hasFinding(findingsWithRaster, "tac"));
    // Without raster, vector-only nominal max is 300% (not flagged)
    auto findingsVecOnly = pdffix::runPreflight(po, pdffix::labelFlexoProfile(), nullptr, nullptr);
    CHECK(!hasFinding(findingsVecOnly, "tac"));

    // 2. Spot-only page: spot inks are never converted to process TAC
    const std::string sSpot = "/CS1 cs 1 scn 0 0 100 100 re f\n";
    const std::string pSpot = tmp.file("m11_spot.pdf");
    writeBytes(pSpot, buildPdf({
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources "
        "<< /ColorSpace << /CS1 [/Separation /PANTONE#20185#20C /DeviceCMYK 5 0 R] >> >> /Contents 4 0 R >>",
        "<< /Length " + std::to_string(sSpot.size()) + " >>\nstream\n" + sSpot + "\nendstream",
        "<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 1 0] /N 1 >>"
    }));
    CHECK(eng.loadDocument(pSpot, &err));
    CHECK(eng.extractPage(0, 200, &sep, &err, false, pdffix::RenderUsage::Print));
    const auto spotTac = pdffix::measureRenderedProcessTac(sep);
    CHECK(spotTac.available && spotTac.maxRenderedProcessTacPercent == 0.f);

    // 3. DeviceN mixing process (/Cyan /Magenta) + spot (/PANTONE 185 C):
    //    CMYK process components (C=100% + M=100% = 200%) counted; spot excluded.
    const std::string sDevN = "/CS1 cs 1 1 1 scn 0 0 100 100 re f\n";
    const std::string pDevN = tmp.file("m11_devicen.pdf");
    writeBytes(pDevN, buildPdf({
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources "
        "<< /ColorSpace << /CS1 [/DeviceN [/Cyan /Magenta /PANTONE#20185#20C] /DeviceCMYK 5 0 R] >> >> /Contents 4 0 R >>",
        "<< /Length " + std::to_string(sDevN.size()) + " >>\nstream\n" + sDevN + "\nendstream",
        "<< /FunctionType 4 /Domain [0 1 0 1 0 1] /Range [0 1 0 1 0 1 0 1] /Length 11 >>\nstream\n{ pop 0 0 }\nendstream"
    }));
    CHECK(eng.loadDocument(pDevN, &err));
    CHECK(eng.extractPage(0, 200, &sep, &err, false, pdffix::RenderUsage::Print));
    const auto devNTac = pdffix::measureRenderedProcessTac(sep);
    CHECK(devNTac.available && std::fabs(devNTac.maxRenderedProcessTacPercent - 200.f) < 5.f);

    // 4. preflightDocument runs rendered TAC even when reverse-text-small is disabled
    CHECK(eng.loadDocument(pOpm1, &err));
    pdffix::PreflightProfile tacOnlyProf = pdffix::labelFlexoProfile();
    tacOnlyProf.rules["reverse-text-small"].enabled = false;
    auto docReport = pdffix::preflightDocument(eng, tacOnlyProf, nullptr, nullptr);
    CHECK(docReport.size() == 1 && hasFinding(docReport[0].findings, "tac"));
}

void testM18NumericAndJson(const TempDir& tmp) {
    // Transactional rejection of NaN, Inf, out-of-range, wrong types, invalid severity, version
    const std::vector<std::string> badProfiles = {
        R"({"name": "BadNaN", "parameters": {"maxTacPercent": NaN}})",
        R"({"name": "BadInf", "parameters": {"maxTacPercent": Infinity}})",
        R"({"name": "BadNeg", "parameters": {"minLineWidthPt": -0.5}})",
        R"({"name": "BadTac", "parameters": {"maxTacPercent": 500}})",
        R"({"name": "BadVer", "version": 2})",
        R"({"name": "BadSev", "rules": {"tac": {"enabled": true, "severity": "Fatal"}}})",
        R"({"name": "BadBleed", "bleedMode": 123})",
        R"({"name": 123})"
    };
    for (size_t i = 0; i < badProfiles.size(); ++i) {
        const std::string fp = tmp.file("bad_prof_" + std::to_string(i) + ".json");
        writeBytes(fp, badProfiles[i]);
        pdffix::PreflightProfile loaded = pdffix::digitalProfile();
        std::string err;
        CHECK(!pdffix::loadPreflightProfile(fp, &loaded, &err));
        CHECK(!err.empty());
        // Transactional: caller's previous profile must remain intact!
        CHECK(loaded.name == "Digital" && loaded.limits.maxTacPercent == 320.f);
    }

    // Valid round-trip
    {
        const std::string fp = tmp.file("good_prof.json");
        std::string err;
        const auto orig = pdffix::offsetProfile();
        CHECK(pdffix::savePreflightProfile(orig, fp, &err));
        pdffix::PreflightProfile loaded;
        CHECK(pdffix::loadPreflightProfile(fp, &loaded, &err));
        CHECK(loaded.name == orig.name && loaded.limits.maxTacPercent == orig.limits.maxTacPercent);
    }

    // ExportValidation finite checks
    {
        pdffix::pexport::ExportSettings s;
        s.source.path = "dummy.pdf";
        s.source.generation = 1;
        s.destination.folder = "out";
        s.destination.baseName = "b";
        s.dpi = std::numeric_limits<double>::quiet_NaN();
        auto issues = pdffix::pexport::validateSettings(s);
        CHECK(!issues.empty());
        s.dpi = 300.0;
        s.limits.maxDpi = std::numeric_limits<double>::infinity();
        issues = pdffix::pexport::validateSettings(s);
        CHECK(!issues.empty());
    }
}

void testM19PageBoxes(const TempDir& tmp) {
    // Combined Rotate=90, UserUnit=2, non-zero origin MediaBox [10 20 110 220], TrimBox outside MediaBox
    const std::string p = tmp.file("m19_boxes.pdf");
    writeBytes(p, buildPdf({
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [10 20 110 220] /TrimBox [0 20 110 220] /Rotate 90 /UserUnit 2 /Resources << >> /Contents 4 0 R >>",
        "<< /Length 1 >>\nstream\n \nendstream"
    }));
    pdffix::PdfSeparationEngine eng;
    std::string err;
    CHECK(eng.loadDocument(p, &err));
    pdffix::PageGeometry geom;
    CHECK(eng.pageGeometry(0, &geom, &err));
    CHECK(!geom.hasCrop && geom.hasTrim && !geom.hasBleed);
    CHECK(geom.rotate == 90 && std::fabs(geom.userUnit - 2.f) < 1e-4f);
    CHECK(geom.mediaValid && geom.boxesOutsideMedia);
    // MediaBox was 100x200 raw user units; UserUnit=2 -> 200x400 pt; Rotate=90 -> width=400, height=200
    CHECK(std::fabs(geom.cropWidthPt - 400.f) < 0.5f && std::fabs(geom.cropHeightPt - 200.f) < 0.5f);

    // ExportGeometry: UserUnit & Rotate not double-applied
    pdffix::pexport::PageBoxData boxData;
    boxData.media = {10, 20, 110, 220};
    boxData.rotate = 90;
    boxData.userUnit = 2.0;
    pdffix::pexport::EffectivePageBox eff;
    std::vector<pdffix::pexport::ExportIssue> issues;
    CHECK(pdffix::pexport::selectPageBox(boxData, pdffix::pexport::PageBoxKind::Media, &eff, &issues));
    CHECK(std::fabs(eff.widthPt - 400.0) < 0.1 &&
          std::fabs(eff.heightPt - 200.0) < 0.1);
}

}  // namespace

int main() {
    TempDir tmp("pdffix_qr6_core_test");
    testH7BoundsAndCycles(tmp);
    testH11FontInspection(tmp);
    testM10StrokeGeometry(tmp);
    testM11TacCorrectness(tmp);
    testM18NumericAndJson(tmp);
    testM19PageBoxes(tmp);
    std::printf("QR-6 core qualification: failures=%d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
