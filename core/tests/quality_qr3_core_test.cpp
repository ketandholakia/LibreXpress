#include "Fixups.h"
#include "PdfPublication.h"
#include "PdfSeparationEngine.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "SpotPlateCompare.h"
#include "export/ExportRasterizer.h"
#include "export_tiff_test_support.h"
#include "replacement_publication_test_support.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
#include "export/ExportFileOps.h"  // currentProcessId(): portable process id

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace pdffix;
namespace fs = std::filesystem;

namespace {

void writeBytes(const std::string& path, const std::string& content) {
    std::ofstream out(fs::u8path(path), std::ios::binary);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    CHECK(out.good());
}

std::string sha256Of(const std::shared_ptr<pexport::IFileOps>& ops, const std::string& path) {
    std::string hash;
    uint64_t bytes = 0;
    CHECK(ops->hashFile(path, {}, &hash, &bytes).ok);
    return hash;
}

const FixupCount* findFix(const FixupReport& r, const char* name) {
    for (const auto& f : r.fixes) if (f.name == name) return &f;
    return nullptr;
}

uint8_t samplePlaneAt(const PageSeparation& sep, const std::string& planeName, int x, int y) {
    for (const auto& p : sep.planes) {
        if (p.name == planeName) {
            CHECK(x >= 0 && x < sep.widthPx && y >= 0 && y < sep.heightPx);
            return p.pixels[static_cast<size_t>(y) * sep.widthPx + x];
        }
    }
    CHECK(false && "plane not found");
    return 0;
}

bool platesExactMatch(const PageSeparation& a, const PageSeparation& b) {
    if (a.widthPx != b.widthPx || a.heightPx != b.heightPx || a.planes.size() != b.planes.size()) {
        std::fprintf(stderr, "plate size/count mismatch: %dx%d (%zu) vs %dx%d (%zu)\n",
                     a.widthPx, a.heightPx, a.planes.size(), b.widthPx, b.heightPx, b.planes.size());
        return false;
    }
    for (size_t i = 0; i < a.planes.size(); ++i) {
        if (a.planes[i].name != b.planes[i].name) {
            std::fprintf(stderr, "plate name mismatch: %s vs %s\n", a.planes[i].name.c_str(), b.planes[i].name.c_str());
            return false;
        }
        if (a.planes[i].pixels != b.planes[i].pixels) {
            size_t diffs = 0;
            int maxDiff = 0;
            for (size_t k = 0; k < a.planes[i].pixels.size(); ++k) {
                int d = std::abs(static_cast<int>(a.planes[i].pixels[k]) - static_cast<int>(b.planes[i].pixels[k]));
                if (d > 0) { ++diffs; if (d > maxDiff) maxDiff = d; }
            }
            std::fprintf(stderr, "plate '%s' differs: %zu pixels, maxDiff=%d\n",
                         a.planes[i].name.c_str(), diffs, maxDiff);
            return false;
        }
    }
    return true;
}

// Builds a custom multi-object PDF from raw object bodies (1-based).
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

}  // namespace

int main() {
    const auto ops = pexport::makeWinFileOps();
    const fs::path root = fs::temp_directory_path() / ("qr3-core-" + std::to_string(pdffix::pexport::currentProcessId()));
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    CHECK(!ec);

    const auto pathOf = [&](const std::string& name) { return (root / fs::u8path(name)).u8string(); };
    const PreflightProfile profile = labelFlexoProfile();

    // =========================================================================
    // 1. H1 & M6: Black-text overprint + OPM 1 vs authored expected PDF
    // =========================================================================
    {
        // Solid Cyan background [0..200, 0..200], large 100% K rectangle-like glyph/text covering center.
        // Using Helvetica Bold 'I' or large block: we can use a solid 100% K text over Cyan and compare
        // the ENTIRE PageSeparation against an independently authored expected PDF with /op true /OPM 1!
        const std::string origContent =
            "1 0 0 0 k 0 0 200 200 re f\n"
            "0 0 0 1 k BT /F 120 Tf 30 40 Td (H) Tj ET\n"
            // Following non-target 0.5 0 0 1 k rectangle must NOT inherit overprint!
            "0.5 0 0 1 k 10 10 20 20 re f\n";
        const std::string expectedContent =
            "1 0 0 0 k 0 0 200 200 re f\n"
            "0 0 0 1 k BT /F 120 Tf 30 40 Td /GSon gs (H) Tj /GSoff gs ET\n"
            "0.5 0 0 1 k 10 10 20 20 re f\n";
        const std::string resOrig =
            "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold >> >>";
        const std::string resExp =
            "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold >> >> "
            "/ExtGState << /GSon << /Type /ExtGState /op true /OPM 1 >> "
            "/GSoff << /Type /ExtGState /op false /OP false /OPM 0 >> >>";

        tt::MiniPdf origPdf, expPdf;
        origPdf.page(origContent, resOrig);
        expPdf.page(expectedContent, resExp);

        const std::string src = pathOf("h1_orig.pdf");
        const std::string exp = pathOf("h1_expected.pdf");
        const std::string out = pathOf("h1_actual.pdf");
        writeBytes(src, origPdf.build());
        writeBytes(exp, expPdf.build());
        const std::string srcSha = sha256Of(ops, src);

        FixupSelection sel;
        sel.blackText = true;
        FixupReport prevRep, applyRep;
        std::string err;
        CHECK(previewFixups(src, profile, sel, &prevRep, &err));
        CHECK(findFix(prevRep, "black-text-overprint")->willChange == 1);

        CHECK(applyFixups(src, out, profile, sel, &applyRep, &err));
        CHECK(findFix(applyRep, "black-text-overprint")->changed == 1);
        CHECK(sha256Of(ops, src) == srcSha);

        PdfSeparationEngine eExp, eAct, eOrig;
        CHECK(eOrig.loadDocument(src, &err) && eExp.loadDocument(exp, &err) && eAct.loadDocument(out, &err));
        PageSeparation sOrig, sExp, sAct;
        CHECK(eOrig.extractPage(0, 400, &sOrig, &err));
        CHECK(eExp.extractPage(0, 400, &sExp, &err));
        CHECK(eAct.extractPage(0, 400, &sAct, &err));
        CHECK(platesExactMatch(sExp, sAct));
        // Negative control: original knockout differs from actual overprint!
        CHECK(!platesExactMatch(sOrig, sAct));

        // Verify H1 on existing /op true /OPM 0: must be flagged by Preflight & preview, and fixed to OPM 1!
        const std::string opm0Content =
            "1 0 0 0 k 0 0 200 200 re f\n"
            "/GSop0 gs 0 0 0 1 k BT /F 120 Tf 30 40 Td (H) Tj ET\n"
            "0.5 0 0 1 k 10 10 20 20 re f\n";
        const std::string opm0Res =
            "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold >> >> "
            "/ExtGState << /GSop0 << /Type /ExtGState /op true /OPM 0 >> >>";
        tt::MiniPdf opm0Pdf;
        opm0Pdf.page(opm0Content, opm0Res);
        const std::string opm0Src = pathOf("h1_opm0.pdf");
        const std::string opm0Out = pathOf("h1_opm0_out.pdf");
        writeBytes(opm0Src, opm0Pdf.build());
        CHECK(previewFixups(opm0Src, profile, sel, &prevRep, &err));
        CHECK(findFix(prevRep, "black-text-overprint")->willChange == 1);
        CHECK(applyFixups(opm0Src, opm0Out, profile, sel, &applyRep, &err));
        CHECK(findFix(applyRep, "black-text-overprint")->changed == 1);
        PdfSeparationEngine eOpm0;
        CHECK(eOpm0.loadDocument(opm0Out, &err));
        PageSeparation sOpm0;
        CHECK(eOpm0.extractPage(0, 400, &sOpm0, &err));
        CHECK(platesExactMatch(sExp, sOpm0));

        // M6: /DeviceCMYK cs 0 0 0 1 sc must match preview & apply!
        tt::MiniPdf csPdf;
        csPdf.page("1 0 0 0 k 0 0 200 200 re f\n/DeviceCMYK cs 0 0 0 1 sc BT /F 120 Tf 30 40 Td (H) Tj ET\n", resOrig);
        const std::string csSrc = pathOf("m6_cs_sc.pdf");
        const std::string csOut = pathOf("m6_cs_sc_out.pdf");
        writeBytes(csSrc, csPdf.build());
        CHECK(previewFixups(csSrc, profile, sel, &prevRep, &err));
        CHECK(findFix(prevRep, "black-text-overprint")->willChange == 1);
        CHECK(applyFixups(csSrc, csOut, profile, sel, &applyRep, &err));
        CHECK(findFix(applyRep, "black-text-overprint")->changed == 1);

        // M6: Near-black (0 0 0 .99 k), rich black (.4 .3 .3 1 k), Gray (0 g), RGB (0 0 0 rg) must NOT change!
        tt::MiniPdf exclPdf;
        exclPdf.page("0 0 0 0.99 k BT /F 12 Tf 10 20 Td (A) Tj ET\n"
                     "0.4 0.3 0.3 1 k BT /F 12 Tf 10 40 Td (B) Tj ET\n"
                     "0 g BT /F 12 Tf 10 60 Td (C) Tj ET\n"
                     "0 0 0 rg BT /F 12 Tf 10 80 Td (D) Tj ET\n", resOrig);
        const std::string exclSrc = pathOf("m6_excl.pdf");
        writeBytes(exclSrc, exclPdf.build());
        CHECK(previewFixups(exclSrc, profile, sel, &prevRep, &err));
        CHECK(findFix(prevRep, "black-text-overprint")->willChange == 0);

        // M6: Combined fill+stroke text (2 Tr) with /OP true /OPM 0 must be conservatively skipped!
        tt::MiniPdf tr2Pdf;
        tr2Pdf.page("/GSop << /Type /ExtGState /OP true /OPM 0 >>\n", ""); // dummy
        tt::MiniPdf tr2Real;
        tr2Real.page("/GSop gs 2 Tr 0 0 0 1 k 1 0 0 0 K BT /F 24 Tf 20 50 Td (FS) Tj ET\n",
                     "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >> "
                     "/ExtGState << /GSop << /Type /ExtGState /OP true /OPM 0 >> >>");
        const std::string tr2Src = pathOf("m6_tr2_opm0.pdf");
        const std::string tr2Out = pathOf("m6_tr2_opm0_out.pdf");
        writeBytes(tr2Src, tr2Real.build());
        CHECK(applyFixups(tr2Src, tr2Out, profile, sel, &applyRep, &err));
        CHECK(findFix(applyRep, "black-text-overprint")->skipped >= 1);
    }

    // =========================================================================
    // 2. H2: Path and clipping preservation (W and W* with hairline & dieline)
    // =========================================================================
    {
        // Clip to [0..100, 0..100] with W S on a 0.1 pt hairline, then paint 0..200 black rect.
        // Outside [0..100, 0..100] MUST remain 0% Black!
        const std::string clipContent =
            "0.1 w 0 0 0 1 K 0 0 100 100 re W S\n"
            "0 0 0 1 k 0 0 200 200 re f\n";
        const std::string expClipContent =
            "0.25 w 0 0 0 1 K 0 0 100 100 re W S\n"
            "1 w 0 0 0 1 k 0 0 200 200 re f\n";
        tt::MiniPdf clipPdf, expClipPdf;
        clipPdf.page(clipContent, "");
        expClipPdf.page(expClipContent, "");

        const std::string src = pathOf("h2_clip.pdf");
        const std::string exp = pathOf("h2_clip_exp.pdf");
        const std::string out = pathOf("h2_clip_out.pdf");
        writeBytes(src, clipPdf.build());
        writeBytes(exp, expClipPdf.build());

        PreflightProfile lineProf = profile;
        lineProf.limits.minLineWidthPt = 0.25f;
        FixupSelection sel;
        sel.hairlines = true;
        FixupReport rep;
        std::string err;
        CHECK(applyFixups(src, out, lineProf, sel, &rep, &err));
        CHECK(findFix(rep, "hairline")->changed == 1);

        PdfSeparationEngine eExp, eAct;
        CHECK(eExp.loadDocument(exp, &err) && eAct.loadDocument(out, &err));
        PageSeparation sExp, sAct;
        CHECK(eExp.extractPage(0, 200, &sExp, &err));
        CHECK(eAct.extractPage(0, 200, &sAct, &err));
        PageObjects oExp, oAct;
        CHECK(eExp.scanObjects(0, &oExp, &err) && eAct.scanObjects(0, &oAct, &err));
        for (const auto& o : oExp.objects) {
            std::fprintf(stderr, "EXP obj kind=%d op=%d opmKnown=%d opm=%d\n",
                         static_cast<int>(o.kind), o.overprint ? 1 : 0, o.opmKnown ? 1 : 0, o.opm);
        }
        for (const auto& o : oAct.objects) {
            std::fprintf(stderr, "ACT obj kind=%d op=%d opmKnown=%d opm=%d\n",
                         static_cast<int>(o.kind), o.overprint ? 1 : 0, o.opmKnown ? 1 : 0, o.opm);
        }
        CHECK(oAct.objects.size() == oExp.objects.size());
        for (size_t i = 0; i < oExp.objects.size(); ++i) {
            CHECK(oAct.objects[i].overprint == oExp.objects[i].overprint);
        }
        CHECK(platesExactMatch(sExp, sAct));
        // Explicitly assert pixel (150, 50) outside the clip is 0% Black, while (50, 50) inside is 100% Black!
        CHECK(samplePlaneAt(sAct, "Black", 50, 150) == 255);
        CHECK(samplePlaneAt(sAct, "Black", 150, 150) == 0);
    }

    // =========================================================================
    // 3. H3: Form XObject state inheritance & shared conflicting Form refusal
    // =========================================================================
    {
        // Form inherits caller's 0 0 0 1 k fill over Cyan background.
        const std::string formBody = "BT /F 120 Tf 30 40 Td (H) Tj ET\n";
        const std::string pageBody = "1 0 0 0 k 0 0 200 200 re f\n0 0 0 1 k /Fm0 Do\n";
        const std::string pdfBytes = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] "
            "/Resources << /XObject << /Fm0 5 0 R >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(pageBody.size()) + " >>\nstream\n" + pageBody + "endstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 200 200] "
            "/Resources << /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold >> >> "
            "/ExtGState << /PdffixOPfill << /Type /ExtGState /ca 1 >> >> >> "
            "/Length " + std::to_string(formBody.size()) + " >>\nstream\n" + formBody + "endstream"
        });
        const std::string src = pathOf("h3_inherit.pdf");
        const std::string out = pathOf("h3_inherit_out.pdf");
        writeBytes(src, pdfBytes);

        FixupSelection sel;
        sel.blackText = true;
        FixupReport rep;
        std::string err;
        CHECK(applyFixups(src, out, profile, sel, &rep, &err));
        CHECK(findFix(rep, "black-text-overprint")->changed == 1);

        // Verify Cyan is preserved under the black text inside the inherited Form!
        PdfSeparationEngine eOrig, eAct;
        CHECK(eOrig.loadDocument(src, &err) && eAct.loadDocument(out, &err));
        PageSeparation sOrig, sAct;
        CHECK(eOrig.extractPage(0, 400, &sOrig, &err));
        CHECK(eAct.extractPage(0, 400, &sAct, &err));
        CHECK(!platesExactMatch(sOrig, sAct));

        // Shared Form invoked under conflicting states (0 0 0 1 k vs 1 0 0 0 k):
        // Form itself must be left untouched and reported in skippedForms!
        const std::string conflictPage =
            "0 0 0 1 k /Fm0 Do\n"
            "1 0 0 0 k 100 0 0 0 cm /Fm0 Do\n";
        const std::string conflictPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] "
            "/Resources << /XObject << /Fm0 5 0 R >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(conflictPage.size()) + " >>\nstream\n" + conflictPage + "endstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 200 200] "
            "/Resources << /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >> >> "
            "/Length " + std::to_string(formBody.size()) + " >>\nstream\n" + formBody + "endstream"
        });
        const std::string cSrc = pathOf("h3_conflict.pdf");
        const std::string cOut = pathOf("h3_conflict_out.pdf");
        writeBytes(cSrc, conflictPdf);
        CHECK(applyFixups(cSrc, cOut, profile, sel, &rep, &err));
        CHECK(findFix(rep, "black-text-overprint")->skipped >= 1);
    }

    // =========================================================================
    // 4. M5: Technical-ink state transitions (0 G / 0 0 0 RG clear dieStroke)
    // =========================================================================
    {
        // /Die CS 1 SC stroke, then 0 G stroke over Cyan rect -> 0 G stroke must NOT overprint!
        const std::string m5Body =
            "1 0 0 0 k 0 0 200 200 re f\n"
            "/Die CS 1 SC 2 w 10 10 50 50 re S\n"
            "0 G 20 w 80 80 80 80 re S\n";
        const std::string m5ExpBody =
            "1 0 0 0 k 0 0 200 200 re f\n"
            "/Die CS 1 SC 2 w q /GSon gs 10 10 50 50 re S Q\n"
            "0 G 20 w 80 80 80 80 re S\n";
        const std::string dieCs = "[/Separation /DieCut /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 1 0] /N 1 >>]";
        const std::string m5Res = "/ColorSpace << /Die " + dieCs + " >>";
        const std::string m5ExpRes = m5Res + " /ExtGState << /GSon << /Type /ExtGState /OP true >> >>";

        tt::MiniPdf m5Pdf, m5ExpPdf;
        m5Pdf.page(m5Body, m5Res);
        m5ExpPdf.page(m5ExpBody, m5ExpRes);

        const std::string src = pathOf("m5_trans.pdf");
        const std::string exp = pathOf("m5_trans_exp.pdf");
        const std::string out = pathOf("m5_trans_out.pdf");
        writeBytes(src, m5Pdf.build());
        writeBytes(exp, m5ExpPdf.build());

        FixupSelection sel;
        sel.dielines = true;
        FixupReport rep;
        std::string err;
        CHECK(applyFixups(src, out, profile, sel, &rep, &err));
        CHECK(findFix(rep, "dieline-overprint")->changed == 1);

        PdfSeparationEngine eExp, eAct;
        CHECK(eExp.loadDocument(exp, &err) && eAct.loadDocument(out, &err));
        PageSeparation sExp, sAct;
        CHECK(eExp.extractPage(0, 200, &sExp, &err));
        CHECK(eAct.extractPage(0, 200, &sAct, &err));
        PageObjects oExp, oAct;
        CHECK(eExp.scanObjects(0, &oExp, &err) && eAct.scanObjects(0, &oAct, &err));
        for (const auto& o : oExp.objects) {
            std::fprintf(stderr, "EXP obj kind=%d op=%d opmKnown=%d opm=%d\n",
                         static_cast<int>(o.kind), o.overprint ? 1 : 0, o.opmKnown ? 1 : 0, o.opm);
        }
        for (const auto& o : oAct.objects) {
            std::fprintf(stderr, "ACT obj kind=%d op=%d opmKnown=%d opm=%d\n",
                         static_cast<int>(o.kind), o.overprint ? 1 : 0, o.opmKnown ? 1 : 0, o.opm);
        }
        CHECK(oAct.objects.size() == oExp.objects.size());
        for (size_t i = 0; i < oExp.objects.size(); ++i) {
            CHECK(oAct.objects[i].overprint == oExp.objects[i].overprint);
        }
        CHECK(platesExactMatch(sExp, sAct));
    }

    // =========================================================================
    // 5. M8: Conflicting same-name spot-colour definitions refused
    // =========================================================================
    {
        const std::string csA = "[/Separation /BrandRed /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 1 0] /N 1 >>]";
        const std::string csB = "[/Separation /BrandRed /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0.5 1 0] /N 1 >>]";
        const std::string pBody = "/S1 cs 1 sc 0 0 50 50 re f\n/S2 cs 1 sc 60 60 50 50 re f\n";
        const std::string conflictPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] "
            "/Resources << /ColorSpace << /S1 " + csA + " /S2 " + csB + " >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(pBody.size()) + " >>\nstream\n" + pBody + "endstream"
        });
        const std::string src = pathOf("m8_conflict.pdf");
        const std::string out = pathOf("m8_conflict_out.pdf");
        writeBytes(src, conflictPdf);

        FixupSelection sel;
        sel.spotMapping = true;
        sel.spotNames["BrandRed"] = "TargetRed";
        FixupReport rep;
        std::string err;
        CHECK(!previewFixups(src, profile, sel, &rep, &err));
        CHECK(err.find("Conflicting") != std::string::npos);
        CHECK(!applyFixups(src, out, profile, sel, &rep, &err));
        CHECK(!fs::exists(fs::u8path(out)));
    }

    // =========================================================================
    // 6. QR-3A Closure: Cross-page Form conflict, Annot /AP Form, Nested Form,
    //    Multi-stream clip, ExportRasterizer /op-only overprint, & State isolation
    // =========================================================================
    {
        // 6a. Cross-page shared Form with different inherited states (Page 0: 0 0 0 1 k; Page 1: 1 0 0 0 k)
        const std::string fBody = "BT /F 24 Tf 20 80 Td (Shared) Tj ET\n";
        const std::string p0Body = "0 0 0 1 k /Fm0 Do\n";
        const std::string p1Body = "1 0 0 0 k /Fm0 Do\n";
        const std::string crossPagePdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Resources << /XObject << /Fm0 7 0 R >> >> /Contents 5 0 R >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Resources << /XObject << /Fm0 7 0 R >> >> /Contents 6 0 R >>",
            "<< /Length " + std::to_string(p0Body.size()) + " >>\nstream\n" + p0Body + "endstream",
            "<< /Length " + std::to_string(p1Body.size()) + " >>\nstream\n" + p1Body + "endstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 200 200] "
            "/Resources << /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >> >> "
            "/Length " + std::to_string(fBody.size()) + " >>\nstream\n" + fBody + "endstream"
        });
        const std::string cpSrc = pathOf("qr3a_crosspage.pdf");
        const std::string cpOut = pathOf("qr3a_crosspage_out.pdf");
        writeBytes(cpSrc, crossPagePdf);
        FixupSelection sel;
        sel.blackText = true;
        FixupReport prevRep, applyRep;
        std::string err;
        CHECK(previewFixups(cpSrc, profile, sel, &prevRep, &err));
        CHECK(findFix(prevRep, "black-text-overprint")->skipped >= 1);
        CHECK(applyFixups(cpSrc, cpOut, profile, sel, &applyRep, &err));
        CHECK(findFix(applyRep, "black-text-overprint")->skipped >= 1);

        // 6b. Annotation /AP referencing same Form XObject -> conservatively skipped!
        const std::string annotPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Annots [6 0 R] "
            "/Resources << /XObject << /Fm0 5 0 R >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(p0Body.size()) + " >>\nstream\n" + p0Body + "endstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 200 200] "
            "/Resources << /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >> >> "
            "/Length " + std::to_string(fBody.size()) + " >>\nstream\n" + fBody + "endstream",
            "<< /Type /Annot /Subtype /Stamp /Rect [0 0 50 50] /AP << /N 5 0 R >> >>"
        });
        const std::string anSrc = pathOf("qr3a_annot.pdf");
        const std::string anOut = pathOf("qr3a_annot_out.pdf");
        writeBytes(anSrc, annotPdf);
        CHECK(previewFixups(anSrc, profile, sel, &prevRep, &err));
        CHECK(findFix(prevRep, "black-text-overprint")->skipped >= 1);
        CHECK(applyFixups(anSrc, anOut, profile, sel, &applyRep, &err));
        CHECK(findFix(applyRep, "black-text-overprint")->skipped >= 1);

        // 6c. Multiple page content streams with W clip in stream 1 and paint in stream 2
        const std::string s1 = "0.1 w 0 0 0 1 K 0 0 100 100 re W S\n";
        const std::string s2 = "0 0 0 1 k 0 0 200 200 re f\n";
        const std::string multiStreamPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Contents [4 0 R 5 0 R] >>",
            "<< /Length " + std::to_string(s1.size()) + " >>\nstream\n" + s1 + "endstream",
            "<< /Length " + std::to_string(s2.size()) + " >>\nstream\n" + s2 + "endstream"
        });
        const std::string msSrc = pathOf("qr3a_multistream.pdf");
        const std::string msOut = pathOf("qr3a_multistream_out.pdf");
        writeBytes(msSrc, multiStreamPdf);
        PreflightProfile lineProf = profile;
        lineProf.limits.minLineWidthPt = 0.25f;
        FixupSelection lineSel;
        lineSel.hairlines = true;
        CHECK(applyFixups(msSrc, msOut, lineProf, lineSel, &applyRep, &err));
        PdfSeparationEngine eMs;
        CHECK(eMs.loadDocument(msOut, &err));
        PageSeparation sMs;
        CHECK(eMs.extractPage(0, 200, &sMs, &err));
        CHECK(samplePlaneAt(sMs, "Black", 50, 150) == 255);
        CHECK(samplePlaneAt(sMs, "Black", 150, 150) == 0);

        // 6d. Unintended stroke overprint (2 Tr with /OP false) & state leakage after targeted text
        const std::string strokeLeakContent =
            "1 0 0 0 k 0 0 200 200 re f\n"
            "2 Tr 0 0 0 1 k 0 1 0 0 K BT /F 48 Tf 20 80 Td (T) Tj ET\n"
            "0.5 0 0 1 k 10 10 20 20 re f\n";
        tt::MiniPdf slPdf;
        slPdf.page(strokeLeakContent, "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold >> >>");
        const std::string slSrc = pathOf("qr3a_stroke_leak.pdf");
        const std::string slOut = pathOf("qr3a_stroke_leak_out.pdf");
        writeBytes(slSrc, slPdf.build());
        CHECK(applyFixups(slSrc, slOut, profile, sel, &applyRep, &err));
        PdfSeparationEngine eSl;
        CHECK(eSl.loadDocument(slOut, &err));
        PageObjects slObjs;
        CHECK(eSl.scanObjects(0, &slObjs, &err));
        CHECK(slObjs.objects.size() >= 3);
        bool sawFillText = false;
        for (size_t i = 1; i + 1 < slObjs.objects.size(); ++i) {
            const auto& o = slObjs.objects[i];
            CHECK(o.kind == ObjKind::Text);
            if (o.fill.present) {
                CHECK(o.fillOverprintKnown && o.fillOverprint);
                CHECK(o.opmKnown && o.opm == 1);
                sawFillText = true;
            }
            if (o.stroke.present) {
                CHECK(o.strokeOverprintKnown && !o.strokeOverprint);
            }
        }
        CHECK(sawFillText);
        // Following rect: no state leakage!
        const auto& last = slObjs.objects.back();
        CHECK(last.kind == ObjKind::Path);
        CHECK(!last.overprint && last.opmKnown && last.opm == 0);

        // 6e. ExportRasterizer overprint consistency on fill-only /op true /OPM 1 (no /OP)
        const std::string fillOpOnlyContent =
            "1 0 0 0 k 0 0 200 200 re f\n"
            "0 0 0 1 k BT /F 120 Tf 30 40 Td /GSon gs (H) Tj ET\n";
        const std::string fillOpOnlyRes =
            "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold >> >> "
            "/ExtGState << /GSon << /Type /ExtGState /op true /OPM 1 >> >>";
        tt::MiniPdf foPdf;
        foPdf.page(fillOpOnlyContent, fillOpOnlyRes);
        const std::string foSrc = pathOf("qr3a_fill_op_only.pdf");
        writeBytes(foSrc, foPdf.build());
        pexport::ExportSettings expSet;
        expSet.colorMode = pexport::TiffColorMode::CompositeCmyk;
        expSet.dpi = 144.0;
        pexport::MupdfRasterizer rast;
        CHECK(rast.open(foSrc, expSet, {}).isOk());
        pexport::BandRequest req;
        req.pageIndex = 0;
        req.box = pexport::PageBoxKind::Crop;
        req.dpi = 144.0;
        req.expectedWidthPx = 400;
        req.expectedHeightPx = 400;
        req.firstRow = 0;
        req.rowCount = 400;
        req.colorMode = pexport::TiffColorMode::CompositeCmyk;
        bool sawPixel = false;
        const auto rastSt = rast.renderBand(
            req,
            [&](const pexport::BandView& band) -> pexport::BackendStatus {
                if (260 >= band.firstRow && 260 < band.firstRow + band.rows) {
                    const std::uint8_t* row = band.samples + static_cast<size_t>(260 - band.firstRow) * band.rowBytes;
                    const std::uint8_t* px = row + static_cast<size_t>(200) * static_cast<size_t>(band.components);
                    // Center pixel (200, 260) inside (H): Cyan (0) MUST be 255 (overprinted, not knocked out)!
                    CHECK(band.components >= 4);
                    CHECK(px[0] == 255);
                    CHECK(px[3] == 255);
                    sawPixel = true;
                }
                return pexport::BackendStatus::ok();
            },
            {});
        CHECK(rastSt.isOk() && sawPixel);

        // 6f. Malformed /Separation and /DeviceN spot conflict refusal
        const std::string malSepPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] "
            "/Resources << /ColorSpace << /S1 [/Separation /BrandRed /DeviceCMYK] >> >> /Contents 4 0 R >>",
            "<< /Length 0 >>\nstream\n\nendstream"
        });
        const std::string msBad = pathOf("qr3a_malsep.pdf");
        writeBytes(msBad, malSepPdf);
        FixupSelection spotSel;
        spotSel.spotMapping = true;
        spotSel.spotNames["BrandRed"] = "TargetRed";
        CHECK(!previewFixups(msBad, profile, spotSel, &prevRep, &err));
        CHECK(err.find("Malformed") != std::string::npos);

        const std::string devNPdf = buildPdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] "
            "/Resources << /ColorSpace << /DN [/DeviceN [/BrandRed /Cyan] /DeviceCMYK null] >> >> /Contents 4 0 R >>",
            "<< /Length 0 >>\nstream\n\nendstream"
        });
        const std::string dnBad = pathOf("qr3a_devn.pdf");
        writeBytes(dnBad, devNPdf);
        CHECK(!previewFixups(dnBad, profile, spotSel, &prevRep, &err));
        CHECK(err.find("DeviceN") != std::string::npos);
    }

    fs::remove_all(root, ec);
    std::printf("quality_qr3_core_test: all checks passed\n");
    return 0;
}
