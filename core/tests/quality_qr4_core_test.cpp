// QR-4 Core Qualification Suite: RenderUsage (View vs Print), Annotations, OCGs,
// Separations, Coverage, TAC, Cache Identity, Preflight, ObjectScanner, ExportRasterizer.
#include "PdfSeparationEngine.h"
#include "ImageInspection.h"
#include "ObjectModel.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "Cancellation.h"
#include "export/ExportRasterizer.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace pdffix;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #cond);              \
            return 1;                                                            \
        }                                                                        \
    } while (0)

namespace {

void writeBytes(const std::string& path, const std::string& content) {
    std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string buildPdfFromObjects(const std::vector<std::string>& objs) {
    std::string out = "%PDF-1.4\n";
    std::vector<size_t> offsets(objs.size() + 1, 0);
    for (size_t i = 0; i < objs.size(); ++i) {
        offsets[i + 1] = out.size();
        out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    const size_t xrefPos = out.size();
    out += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t i = 1; i <= objs.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010zu 00000 n \n", offsets[i]);
        out += buf;
    }
    out += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
           std::to_string(xrefPos) + "\n%%EOF\n";
    return out;
}

uint8_t samplePlaneAt(const PageSeparation& sep, const std::string& planeName, int x, int y) {
    for (const auto& p : sep.planes) {
        const std::string n = (p.kind == kInkCyan) ? "Cyan" :
                              (p.kind == kInkMagenta) ? "Magenta" :
                              (p.kind == kInkYellow) ? "Yellow" :
                              (p.kind == kInkBlack) ? "Black" : p.name;
        if (n == planeName && x >= 0 && y >= 0 && x < sep.widthPx && y < sep.heightPx) {
            return p.pixels[static_cast<size_t>(y) * sep.widthPx + x];
        }
    }
    return 0;
}

bool platesExactMatch(const PageSeparation& a, const PageSeparation& b) {
    if (a.widthPx != b.widthPx || a.heightPx != b.heightPx || a.planes.size() != b.planes.size())
        return false;
    for (size_t i = 0; i < a.planes.size(); ++i) {
        if (a.planes[i].kind != b.planes[i].kind || a.planes[i].name != b.planes[i].name ||
            a.planes[i].pixels != b.planes[i].pixels)
            return false;
    }
    return true;
}

}  // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / "qr4-core-qual";
    fs::create_directories(root);
    const auto pathOf = [&](const std::string& n) { return (root / fs::u8path(n)).u8string(); };
    std::string err;

    // =========================================================================
    // 1. Annotation visibility matrix (View vs Print + independently authored expected PDFs)
    // =========================================================================
    {
        // Page 200x200 (y=0 bottom, y=200 top; in raster y=0 top, so PDF y=20..80 -> raster y=120..180, center y=150):
        // - Ordinary background Black rect [0..10, 0..10]
        // - Screen-only annot (F=0): Cyan at [10..40, 20..80] -> center x=25, y=150
        // - Print-enabled annot (F=4): Yellow at [50..80, 20..80] -> center x=65, y=150
        // - Print|NoView annot (F=36): Magenta at [90..120, 20..80] -> center x=105, y=150
        // - Hidden|Print annot (F=6): Black at [130..160, 20..80] -> center x=145, y=150 (must NOT appear in either!)
        // - Invisible|Print annot (F=5): Black at [165..195, 20..80] -> center x=180, y=150 (must NOT appear in either!)
        const std::string bg = "0 0 0 1 k 0 0 10 10 re f\n";
        const std::string apCyan = "1 0 0 0 k 0 0 30 60 re f\n";
        const std::string apYellow = "0 0 1 0 k 0 0 30 60 re f\n";
        const std::string apMagenta = "0 1 0 0 k 0 0 30 60 re f\n";
        const std::string apBlack = "0 0 0 1 k 0 0 30 60 re f\n";
        const std::string annotPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Resources << >> /Contents 4 0 R "
            "/Annots [5 0 R 6 0 R 7 0 R 8 0 R 9 0 R] >>",
            "<< /Length " + std::to_string(bg.size()) + " >>\nstream\n" + bg + "endstream",
            "<< /Type /Annot /Subtype /Stamp /Rect [10 20 40 80] /F 0 /AP << /N 10 0 R >> >>",
            "<< /Type /Annot /Subtype /Stamp /Rect [50 20 80 80] /F 4 /AP << /N 11 0 R >> >>",
            "<< /Type /Annot /Subtype /Stamp /Rect [90 20 120 80] /F 36 /AP << /N 12 0 R >> >>",
            "<< /Type /Annot /Subtype /Stamp /Rect [130 20 160 80] /F 6 /AP << /N 13 0 R >> >>",
            "<< /Type /Annot /Subtype /Stamp /Rect [165 20 195 80] /F 5 /AP << /N 13 0 R >> >>",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 30 60] /Length " + std::to_string(apCyan.size()) + " >>\nstream\n" + apCyan + "endstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 30 60] /Length " + std::to_string(apYellow.size()) + " >>\nstream\n" + apYellow + "endstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 30 60] /Length " + std::to_string(apMagenta.size()) + " >>\nstream\n" + apMagenta + "endstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 30 60] /Length " + std::to_string(apBlack.size()) + " >>\nstream\n" + apBlack + "endstream"
        });
        // Independently authored expected View & Print PDFs (pure page content, no annots).
        const std::string expViewBody =
            "0 0 0 1 k 0 0 10 10 re f\n"
            "1 0 0 0 k 10 20 30 60 re f\n"
            "0 0 1 0 k 50 20 30 60 re f\n";
        const std::string expPrintBody =
            "0 0 0 1 k 0 0 10 10 re f\n"
            "0 0 1 0 k 50 20 30 60 re f\n"
            "0 1 0 0 k 90 20 30 60 re f\n";
        const std::string expViewPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Resources << >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(expViewBody.size()) + " >>\nstream\n" + expViewBody + "endstream"
        });
        const std::string expPrintPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Resources << >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(expPrintBody.size()) + " >>\nstream\n" + expPrintBody + "endstream"
        });

        const std::string src = pathOf("qr4_annots.pdf");
        const std::string expV = pathOf("qr4_annots_exp_view.pdf");
        const std::string expP = pathOf("qr4_annots_exp_print.pdf");
        writeBytes(src, annotPdf);
        writeBytes(expV, expViewPdf);
        writeBytes(expP, expPrintPdf);

        PdfSeparationEngine eng, eExpV, eExpP;
        CHECK(eng.loadDocument(src, &err));
        CHECK(eExpV.loadDocument(expV, &err));
        CHECK(eExpP.loadDocument(expP, &err));

        PageSeparation sView, sPrint, sExpV, sExpP;
        CHECK(eng.extractPage(0, 200, &sView, &err, true, RenderUsage::View));
        CHECK(eExpV.extractPage(0, 200, &sExpV, &err, false, RenderUsage::View));
        CHECK(platesExactMatch(sView, sExpV));

        // Cache isolation: View raster is cached; Print request MUST NOT return View raster!
        CHECK(eng.extractPage(0, 200, &sPrint, &err, true, RenderUsage::Print));
        CHECK(sPrint.usage == RenderUsage::Print);
        CHECK(eExpP.extractPage(0, 200, &sExpP, &err, false, RenderUsage::View));
        CHECK(platesExactMatch(sPrint, sExpP));

        // sampleInk must reject stale View PageSeparation after Print replaced baseRaster_!
        InkSample smp;
        CHECK(!eng.sampleInk(sView, 25, 150, false, &smp));
        CHECK(eng.sampleInk(sPrint, 105, 150, false, &smp));
        CHECK(smp.values[1] > 99.f);  // Magenta ~100%

        // Region cache must also respect RenderUsage!
        PageSeparation rView, rPrint;
        CHECK(eng.extractRegion(0, 0.f, 0.f, 200.f, 200.f, 1.f, &rView, &err, RenderUsage::View));
        CHECK(samplePlaneAt(rView, "Cyan", 25, 150) == 255);
        CHECK(samplePlaneAt(rView, "Magenta", 105, 150) == 0);
        CHECK(eng.extractRegion(0, 0.f, 0.f, 200.f, 200.f, 1.f, &rPrint, &err, RenderUsage::Print));
        CHECK(samplePlaneAt(rPrint, "Cyan", 25, 150) == 0);
        CHECK(samplePlaneAt(rPrint, "Magenta", 105, 150) == 255);
        CHECK(!eng.sampleInk(rView, 25, 150, true, &smp));
        CHECK(eng.sampleInk(rPrint, 105, 150, true, &smp));

        // ObjectScanner ScanOptions::usage must match View vs Print!
        PageObjects poView, poPrint;
        ScanOptions soView, soPrint;
        soView.usage = RenderUsage::View;
        soPrint.usage = RenderUsage::Print;
        CHECK(eng.scanObjects(0, soView, &poView, nullptr, &err));
        CHECK(eng.scanObjects(0, soPrint, &poPrint, nullptr, &err));
        // View has bg + screenCyan + printYellow = 3; Print has bg + printYellow + printNoViewMagenta = 3
        CHECK(poView.objects.size() == 3);
        CHECK(poPrint.objects.size() == 3);
        CHECK(std::fabs(poView.objects[1].fill.cmyk[0] - 1.f) < 0.01f);   // screenCyan
        CHECK(std::fabs(poPrint.objects[2].fill.cmyk[1] - 1.f) < 0.01f);  // printNoViewMagenta
    }

    // =========================================================================
    // 2. OCG visibility, Spot plates, Preflight Print scope, and Unsupported diagnostics
    // =========================================================================
    {
        // ViewOnly layer: high TAC (1 1 1 0.5 k = 350% TAC) in Yellow/CMY, /PrintState /OFF
        // PrintOnly layer: Spot /PrintSpot + 100% Cyan/Magenta, /ViewState /OFF
        const std::string ocgBody =
            "/OC /LView BDC\n1 1 1 0.5 k 20 20 60 60 re f\nEMC\n"
            "/OC /LPrint BDC\n/Sp cs 1 sc 120 20 60 60 re f\nEMC\n";
        const std::string spotCs = "[/Separation /PrintSpot /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0 1 0] /N 1 >>]";
        const std::string ocgPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R /OCProperties << /OCGs [5 0 R 6 0 R] /D << /BaseState /ON >> >> >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] "
            "/Resources << /ColorSpace << /Sp " + spotCs + " >> /Properties << /LView 5 0 R /LPrint 6 0 R >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(ocgBody.size()) + " >>\nstream\n" + ocgBody + "endstream",
            "<< /Type /OCG /Name (ViewOnly) /Usage << /Print << /PrintState /OFF >> >> >>",
            "<< /Type /OCG /Name (PrintOnly) /Usage << /View << /ViewState /OFF >> >> >>"
        });
        const std::string ocgPath = pathOf("qr4_ocg.pdf");
        writeBytes(ocgPath, ocgPdf);

        PdfSeparationEngine eng;
        CHECK(eng.loadDocument(ocgPath, &err));
        PageSeparation sView, sPrint;
        CHECK(eng.extractPage(0, 200, &sView, &err, true, RenderUsage::View));
        CHECK(eng.extractPage(0, 200, &sPrint, &err, true, RenderUsage::Print));
        CHECK(samplePlaneAt(sView, "Yellow", 50, 150) == 255);
        CHECK(samplePlaneAt(sView, "PrintSpot", 150, 150) == 0);
        CHECK(samplePlaneAt(sPrint, "Yellow", 50, 150) == 0);
        CHECK(samplePlaneAt(sPrint, "PrintSpot", 150, 150) == 255);

        // Preflight (Print usage) must NOT flag ViewOnly 350% TAC!
        PreflightProfile prof;
        prof.limits.maxTacPercent = 300.f;
        const auto reports = preflightDocument(eng, prof, nullptr, nullptr, {}, RenderUsage::Print);
        CHECK(reports.size() == 1 && reports[0].scanned);
        bool hasTac = false;
        for (const auto& f : reports[0].findings) {
            if (f.code == "tac") hasTac = true;
        }
        CHECK(!hasTac);
        // Under View usage, TAC IS flagged (negative control).
        const auto viewReports = preflightDocument(eng, prof, nullptr, nullptr, {}, RenderUsage::View);
        bool viewHasTac = false;
        for (const auto& f : viewReports[0].findings) {
            if (f.code == "tac") viewHasTac = true;
        }
        CHECK(viewHasTac);

        // ExportRasterizer (CompositeCmyk, Print usage) must render PrintSpot (Cyan+Yellow) and omit ViewOnly!
        pexport::MupdfRasterizer rast;
        pexport::ExportSettings es;
        es.source.path = ocgPath;
        es.colorMode = pexport::TiffColorMode::CompositeCmyk;
        es.color.conversion = pexport::IccConversionPolicy::DeviceValuesUnchanged;
        es.dpi = 72.0;
        CancellationToken tok;
        CHECK(rast.open(ocgPath, es, tok).isOk());
        pexport::DocumentFacts facts;
        CHECK(rast.facts(&facts, tok).isOk());
        CHECK(facts.pages.size() == 1);
        std::vector<uint8_t> cmykBuf;
        pexport::BandRequest br;
        br.pageIndex = 0;
        br.box = pexport::PageBoxKind::Crop;
        br.colorMode = pexport::TiffColorMode::CompositeCmyk;
        br.dpi = 72.0;
        br.firstRow = 0;
        br.rowCount = 200;
        br.expectedWidthPx = 200;
        br.expectedHeightPx = 200;
        const auto st = rast.renderBand(br, [&](const pexport::BandView& bv) {
            cmykBuf.assign(bv.samples, bv.samples + bv.rowBytes * static_cast<size_t>(bv.rows));
            return pexport::BackendStatus::ok();
        }, tok);
        CHECK(st.isOk());
        // ViewOnly region (50, 150) must be white (0,0,0,0) in Print export!
        const size_t offView = (150u * 200u + 50u) * 4u;
        CHECK(cmykBuf[offView + 0] == 0 && cmykBuf[offView + 1] == 0 && cmykBuf[offView + 2] == 0 && cmykBuf[offView + 3] == 0);
        // PrintOnly region (150, 150) must have PrintSpot folded to Cyan+Yellow (255, 0, 255, 0)!
        const size_t offPrint = (150u * 200u + 150u) * 4u;
        CHECK(cmykBuf[offPrint + 0] == 255 && cmykBuf[offPrint + 2] == 255);
        rast.close();
    }

    // =========================================================================
    // 3. Unsupported MuPDF 1.28.7 visibility diagnostics (/D /OFF + /PrintState /ON, /OCMD /VE)
    // =========================================================================
    {
        const std::string unsupPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R /OCProperties << /OCGs [5 0 R] /D << /BaseState /ON /OFF [5 0 R] >> >> >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /Properties << /M1 6 0 R >> >> /Contents 4 0 R >>",
            "<< /Length 0 >>\nstream\nendstream",
            "<< /Type /OCG /Name (BaseOffPrintOn) /Usage << /Print << /PrintState /ON >> >> >>",
            "<< /Type /OCMD /VE [/Not 5 0 R] >>"
        });
        const std::string unsupPath = pathOf("qr4_unsup.pdf");
        writeBytes(unsupPath, unsupPdf);
        PdfSeparationEngine eng;
        CHECK(eng.loadDocument(unsupPath, &err));
        std::vector<std::string> warnings;
        CHECK(eng.detectUnsupportedVisibility(0, &warnings, &err));
        CHECK(warnings.size() == 2);
    }

    // =========================================================================
    // 4. Malformed annotations / cyclic OCG / missing AP resilience
    // =========================================================================
    {
        const std::string malPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R /OCProperties << /OCGs [5 0 R] /D << /BaseState /ON >> >> >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /Properties << /C 5 0 R >> >> "
            "/Contents 4 0 R /Annots [6 0 R] >>",
            "<< /Length 25 >>\nstream\n/OC /C BDC\n0 0 10 10 re f\nEMC\nendstream",
            "<< /Type /OCMD /OCGs 5 0 R >>",
            "<< /Type /Annot /Subtype /Widget /Rect [10 10 50 50] /F (bad) >>"
        });
        const std::string malPath = pathOf("qr4_malformed.pdf");
        writeBytes(malPath, malPdf);
        PdfSeparationEngine eng;
        CHECK(eng.loadDocument(malPath, &err));
        PageSeparation sP;
        CHECK(eng.extractPage(0, 100, &sP, &err, true, RenderUsage::Print));
    }

    // =========================================================================
    // 5. QR-4A: Nested Form /VE, /D /AS /Print, Preflight Error, and fail-closed TIFF export
    // =========================================================================
    {
        // Nested Form XObject containing /OCMD /VE + /D /AS /Event /Print on OFF OCG
        const std::string formBody = "/OC /Mve BDC\n0 0 0 1 k 10 10 20 20 re f\nEMC\n";
        const std::string nestedUnsupPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R /OCProperties << /OCGs [5 0 R] "
            "/D << /BaseState /ON /OFF [5 0 R] /AS [ << /Event /Print /OCGs [5 0 R] /Category [/Print] >> ] >> >> >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /XObject << /Fm 7 0 R >> >> /Contents 4 0 R >>",
            "<< /Length 8 >>\nstream\n/Fm Do\nendstream",
            "<< /Type /OCG /Name (AsOff) >>",
            "<< /Type /OCMD /VE [/Not 5 0 R] >>",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 100 100] /Resources << /Properties << /Mve 6 0 R >> >> /Length " +
                std::to_string(formBody.size()) + " >>\nstream\n" + formBody + "endstream"
        });
        const std::string nestedPath = pathOf("qr4a_nested_unsup.pdf");
        writeBytes(nestedPath, nestedUnsupPdf);

        PdfSeparationEngine eng;
        CHECK(eng.loadDocument(nestedPath, &err));
        std::vector<std::string> warnings;
        CHECK(eng.detectUnsupportedVisibility(0, &warnings, &err));
        CHECK(warnings.size() == 2);  // both /D /AS /Print and nested Form /OCMD /VE!

        // Print Preflight must report unsupported-print-visibility Error!
        PreflightProfile prof;
        const auto pfReports = preflightDocument(eng, prof, nullptr, nullptr, {}, RenderUsage::Print);
        CHECK(pfReports.size() == 1 && pfReports[0].scanned);
        int visErrors = 0;
        for (const auto& f : pfReports[0].findings) {
            if (f.code == "unsupported-print-visibility" && f.severity == Severity::Error) ++visErrors;
        }
        CHECK(visErrors == 2);

        // Print TIFF export (ExportRasterizer) must FAIL CLOSED before publishing!
        pexport::MupdfRasterizer rast;
        pexport::ExportSettings es;
        es.source.path = nestedPath;
        es.colorMode = pexport::TiffColorMode::CompositeCmyk;
        es.color.conversion = pexport::IccConversionPolicy::DeviceValuesUnchanged;
        es.dpi = 72.0;
        CancellationToken tok;
        CHECK(rast.open(nestedPath, es, tok).isOk());
        pexport::BandRequest br;
        br.pageIndex = 0;
        br.box = pexport::PageBoxKind::Crop;
        br.colorMode = pexport::TiffColorMode::CompositeCmyk;
        br.dpi = 72.0;
        br.firstRow = 0;
        br.rowCount = 100;
        br.expectedWidthPx = 100;
        br.expectedHeightPx = 100;
        const auto st = rast.renderBand(br, [&](const pexport::BandView&) {
            return pexport::BackendStatus::ok();
        }, tok);
        CHECK(!st.isOk());
        CHECK(st.code == "render.unsupported_visibility");
        rast.close();
    }

    // =========================================================================
    // 6. QR-4A: Annotation Print exclusion + printable overprint annotation in ExportRasterizer
    // =========================================================================
    {
        // Background Cyan [0..100, 0..100]
        // Screen-only annot (F=0) in Magenta [10..40, 10..40] -> must be EXCLUDED from Print export
        // Print annot (F=4) with /op true /OPM 1 in Black [60..90, 10..40] -> must OVERPRINT Cyan!
        const std::string bg = "1 0 0 0 k 0 0 100 100 re f\n";
        const std::string apScreen = "0 1 0 0 k 0 0 30 30 re f\n";
        const std::string apPrintOp = "/GSop gs 0 0 0 1 k 0 0 30 30 re f\n";
        const std::string annotOpPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << >> /Contents 4 0 R /Annots [5 0 R 6 0 R] >>",
            "<< /Length " + std::to_string(bg.size()) + " >>\nstream\n" + bg + "endstream",
            "<< /Type /Annot /Subtype /Stamp /Rect [10 10 40 40] /F 0 /AP << /N 7 0 R >> >>",
            "<< /Type /Annot /Subtype /Stamp /Rect [60 10 90 40] /F 4 /AP << /N 8 0 R >> >>",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 30 30] /Length " + std::to_string(apScreen.size()) + " >>\nstream\n" + apScreen + "endstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 30 30] /Resources << /ExtGState << /GSop << /Type /ExtGState /op true /OPM 1 >> >> >> /Length " +
                std::to_string(apPrintOp.size()) + " >>\nstream\n" + apPrintOp + "endstream"
        });
        const std::string annotOpPath = pathOf("qr4a_annot_op.pdf");
        writeBytes(annotOpPath, annotOpPdf);

        pexport::MupdfRasterizer rast;
        pexport::ExportSettings es;
        es.source.path = annotOpPath;
        es.colorMode = pexport::TiffColorMode::CompositeCmyk;
        es.color.conversion = pexport::IccConversionPolicy::DeviceValuesUnchanged;
        es.dpi = 72.0;
        CancellationToken tok;
        CHECK(rast.open(annotOpPath, es, tok).isOk());
        std::vector<uint8_t> cmykBuf;
        pexport::BandRequest br;
        br.pageIndex = 0;
        br.box = pexport::PageBoxKind::Crop;
        br.colorMode = pexport::TiffColorMode::CompositeCmyk;
        br.dpi = 72.0;
        br.firstRow = 0;
        br.rowCount = 100;
        br.expectedWidthPx = 100;
        br.expectedHeightPx = 100;
        CHECK(rast.renderBand(br, [&](const pexport::BandView& bv) {
            cmykBuf.assign(bv.samples, bv.samples + bv.rowBytes * static_cast<size_t>(bv.rows));
            return pexport::BackendStatus::ok();
        }, tok).isOk());
        // Screen-only annot at (25, 75): Magenta must be 0 (Cyan=255)
        const size_t offScr = (75u * 100u + 25u) * 4u;
        CHECK(cmykBuf[offScr + 0] == 255 && cmykBuf[offScr + 1] == 0);
        // Printable overprint annot at (75, 75): both Cyan=255 and Black=255!
        const size_t offPrn = (75u * 100u + 75u) * 4u;
        CHECK(cmykBuf[offPrn + 0] == 255 && cmykBuf[offPrn + 3] == 255);
        rast.close();
    }

    std::printf("quality_qr4_core_test: all checks passed\n");
    return 0;
}
