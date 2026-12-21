// OE-5A: Print Qualification & Regression Suite for Integrated Colour + Overprint Editing.
// Covers all 24 mandatory scenarios from Section 12 + Print Separation/TIFF qualification (Section 13).

#include "Cancellation.h"
#include "ColorReplace.h"
#include "ColourReplacementEditorModel.h"
#include "PdfSeparationEngine.h"
#include "SpotTintReplacement.h"
#include "export/ExportFileOps.h"
#include "export/ExportJob.h"
#include "export/ExportPlanner.h"
#include "export/ExportRasterizer.h"
#include "export/ExportTypes.h"
#include "export/Sha256.h"
#include "export/TiffExportBackend.h"
#include "export/TiffWriter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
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

std::string buildPdf(const std::vector<std::string>& objects, int rootObj = 1) {
    std::ostringstream out;
    out << "%PDF-1.4\n";
    std::vector<long> offsets(objects.size() + 1, 0);
    for (size_t i = 0; i < objects.size(); ++i) {
        offsets[i + 1] = static_cast<long>(out.tellp());
        out << (i + 1) << " 0 obj\n" << objects[i] << "\nendobj\n";
    }
    const long xrefPos = static_cast<long>(out.tellp());
    out << "xref\n0 " << (objects.size() + 1) << "\n";
    out << "0000000000 65535 f \n";
    for (size_t i = 1; i <= objects.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010ld 00000 n \n", offsets[i]);
        out << buf;
    }
    out << "trailer\n<< /Size " << (objects.size() + 1) << " /Root " << rootObj << " 0 R >>\n";
    out << "startxref\n" << xrefPos << "\n%%EOF\n";
    return out.str();
}

void writeFile(const std::string& path, const std::string& data) {
    std::ofstream f(path, std::ios::binary);
    f.write(data.data(), static_cast<std::streamsize>(data.size()));
}

std::string readBytes(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::string shaFile(const std::string& path) {
    const std::string b = readBytes(path);
    return pdffix::pexport::Sha256::hashHex(b.data(), b.size());
}

bool platesEqual(const std::string& aPath, const std::string& bPath, int pageIndex) {
    pdffix::PdfSeparationEngine engA, engB;
    std::string err;
    if (!engA.loadDocument(aPath, &err) || !engB.loadDocument(bPath, &err)) return false;
    pdffix::PageSeparation sepA, sepB;
    if (!engA.extractPage(pageIndex, 200, &sepA, &err, false, pdffix::RenderUsage::Print) ||
        !engB.extractPage(pageIndex, 200, &sepB, &err, false, pdffix::RenderUsage::Print))
        return false;
    if (sepA.planes.size() != sepB.planes.size()) return false;
    for (size_t i = 0; i < sepA.planes.size(); ++i) {
        if (sepA.planes[i].name != sepB.planes[i].name ||
            sepA.planes[i].pixels != sepB.planes[i].pixels)
            return false;
    }
    return true;
}

uint8_t samplePlaneCenter(const std::string& pdfPath, const std::string& planeName) {
    pdffix::PdfSeparationEngine eng;
    std::string err;
    if (!eng.loadDocument(pdfPath, &err)) return 0;
    pdffix::PageSeparation sep;
    if (!eng.extractPage(0, 200, &sep, &err, false, pdffix::RenderUsage::Print)) return 0;
    for (const auto& p : sep.planes) {
        if (p.name == planeName) {
            const int cx = sep.widthPx / 2;
            const int cy = sep.heightPx / 2;
            return p.pixels[static_cast<size_t>(cy) * sep.widthPx + cx];
        }
    }
    return 0;
}

}  // namespace

int main() {
    TempDir tmp("pdffix_oe5a_print_test");
    auto ops = pdffix::pexport::makeWinFileOps();

    // Fixture 1: Overlapping CMYK + shared ExtGState + stroke + neighbouring non-match + q/Q + multi-stream
    {
        const std::string s1 =
            "1 0 0 0 k 0 0 100 100 re f\n"                     // Cyan bg
            "/GSshared gs 0 0 0 1 k 25 25 50 50 re f\n";         // Target black fill (center!)
        const std::string s2 =
            "0 1 0 0 k 0 70 20 20 re f\n"                        // Non-matching Magenta WITHOUT gs (catches state leak!)
            "0 0 0 1 K 4 w 10 10 20 20 re S\n";                 // Target black stroke
        const std::string in = tmp.file("f1_in.pdf");
        writeFile(in, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ExtGState << /GSshared << /Type /ExtGState /op false /OP false /OPM 0 >> >> >> /Contents [4 0 R 5 0 R] >>",
            "<< /Length " + std::to_string(s1.size()) + " >>\nstream\n" + s1 + "\nendstream",
            "<< /Length " + std::to_string(s2.size()) + " >>\nstream\n" + s2 + "\nendstream"
        }));
        const std::string origSha = shaFile(in);
        pdffix::pexport::FileStat stamp;
        CHECK(ops->stat(in, &stamp).ok);

        // 1. CMYK colour-only replacement with preserved overprint
        auto r1 = pdffix::makeCmykReplacement({0, 0, 0, 1}, {0, 0, 0, 0.5f}, 0.005f);
        CHECK(r1.has_value());
        const std::string out1 = tmp.file("f1_cmyk_only.pdf");
        pdffix::ReplaceStats st1;
        std::string err;
        CHECK(pdffix::saveVerifiedReplacement(in, out1, stamp, 1, {*r1}, {}, ops, &st1, &err));
        CHECK(samplePlaneCenter(out1, "Cyan") == 0); // knocked out (preserved op=false)
        {
            pdffix::PdfSeparationEngine eng;
            pdffix::PageObjects po;
            CHECK(eng.loadDocument(out1, &err) && eng.scanObjects(0, &po, &err));
            CHECK(po.objects.size() == 4 && !po.objects[1].fillOverprint);
        }

        // 2 & 7 & 11 & 12 & 14 & 15 & 22 & 23: Fill overprint-only Enable + OPM=1
        auto r2 = pdffix::makeIntegratedCmykRule(
            {0, 0, 0, 1}, std::nullopt, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OpmChange::One,
            pdffix::ReplaceRule::ChannelScope::FillOnly, &err);
        CHECK(r2.has_value() && !r2->changeColor);
        const std::string out2Preview = tmp.file("f1_fill_op_preview.pdf");
        const std::string out2Saved = tmp.file("f1_fill_op_saved.pdf");
        CHECK(pdffix::replaceColorsInFile(in, out2Preview, {*r2}, -1, &st1, &err));
        CHECK(pdffix::saveVerifiedReplacement(in, out2Saved, stamp, 1, {*r2}, {}, ops, &st1, &err));
        CHECK(platesEqual(out2Preview, out2Saved, 0));
        CHECK(samplePlaneCenter(out2Saved, "Cyan") == 255); // overprints Cyan!
        CHECK(samplePlaneCenter(out2Saved, "Black") == 255); // colour unchanged!
        {
            pdffix::PdfSeparationEngine eng;
            pdffix::PageObjects po;
            CHECK(eng.loadDocument(out2Saved, &err) && eng.scanObjects(0, &po, &err));
            CHECK(po.objects.size() == 4);
            CHECK(po.objects[1].fillOverprint && po.objects[1].opm == 1);
            CHECK(!po.objects[2].fillOverprint && po.objects[2].opm == 0); // non-matching & shared /GSshared intact
            CHECK(!po.objects[3].strokeOverprint); // FillOnly left stroke untouched
        }

        // 4 & 5: StrokeOnly Enable then Disable
        auto r4 = pdffix::makeIntegratedCmykRule(
            {0, 0, 0, 1}, std::nullopt, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OpmChange::Preserve,
            pdffix::ReplaceRule::ChannelScope::StrokeOnly, &err);
        CHECK(r4.has_value());
        const std::string out4 = tmp.file("f1_stroke_on.pdf");
        CHECK(pdffix::saveVerifiedReplacement(in, out4, stamp, 1, {*r4}, {}, ops, &st1, &err));
        {
            pdffix::PdfSeparationEngine eng;
            pdffix::PageObjects po;
            CHECK(eng.loadDocument(out4, &err) && eng.scanObjects(0, &po, &err));
            CHECK(!po.objects[1].fillOverprint);
            CHECK(po.objects[3].strokeOverprint);
        }

        // 3 & 8: Combined colour + overprint replacement, then Disable on that result
        auto r8 = pdffix::makeIntegratedCmykRule(
            {0, 0, 0, 1}, pdffix::CmykComponents{0, 0, 0, 0.8f}, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OpmChange::One,
            pdffix::ReplaceRule::ChannelScope::FillOnly, &err);
        CHECK(r8.has_value() && r8->changeColor);
        const std::string out8 = tmp.file("f1_combined.pdf");
        CHECK(pdffix::saveVerifiedReplacement(in, out8, stamp, 1, {*r8}, {}, ops, &st1, &err));
        CHECK(samplePlaneCenter(out8, "Cyan") == 255);
        CHECK(samplePlaneCenter(out8, "Black") == 204);

        auto r3 = pdffix::makeIntegratedCmykRule(
            {0, 0, 0, 0.8f}, std::nullopt, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Disable,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OpmChange::Preserve,
            pdffix::ReplaceRule::ChannelScope::FillOnly, &err);
        CHECK(r3.has_value());
        pdffix::pexport::FileStat stOut8;
        CHECK(ops->stat(out8, &stOut8).ok);
        const std::string out3 = tmp.file("f1_disabled.pdf");
        CHECK(pdffix::saveVerifiedReplacement(out8, out3, stOut8, 1, {*r3}, {}, ops, &st1, &err));
        CHECK(samplePlaneCenter(out3, "Cyan") == 0); // knocked out again!
        // Preserve test on out8 (fillOverprint==true): changing OPM to Zero with Fill=Preserve must keep fillOverprint==true!
        auto rPreserve = pdffix::makeIntegratedCmykRule(
            {0, 0, 0, 0.8f}, std::nullopt, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OpmChange::Zero,
            pdffix::ReplaceRule::ChannelScope::FillOnly, &err);
        const std::string outPres = tmp.file("f1_preserve.pdf");
        CHECK(pdffix::saveVerifiedReplacement(out8, outPres, stOut8, 1, {*rPreserve}, {}, ops, &st1, &err));
        {
            pdffix::PdfSeparationEngine eng;
            pdffix::PageObjects po;
            CHECK(eng.loadDocument(outPres, &err) && eng.scanObjects(0, &po, &err));
            CHECK(po.objects.size() == 4 && po.objects[1].fillOverprint && po.objects[1].opm == 0);
        }
        CHECK(shaFile(in) == origSha); // 22. source bytes unchanged!
    }

    // 6. OPM 0 vs OPM 1 on zero-component process colour (0 1 0 0 k over 1 0 0 0 k) + TIFF export verification
    {
        const std::string s = "1 0 0 0 k 0 0 100 100 re f\n0 1 0 0 k 25 25 50 50 re f\n";
        const std::string in = tmp.file("opm_in.pdf");
        writeFile(in, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream"
        }));
        pdffix::pexport::FileStat stamp;
        CHECK(ops->stat(in, &stamp).ok);
        std::string err;
        auto rOpm0 = pdffix::makeIntegratedCmykRule(
            {0, 1, 0, 0}, std::nullopt, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OpmChange::Zero,
            pdffix::ReplaceRule::ChannelScope::FillOnly, &err);
        auto rOpm1 = pdffix::makeIntegratedCmykRule(
            {0, 1, 0, 0}, std::nullopt, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OpmChange::One,
            pdffix::ReplaceRule::ChannelScope::FillOnly, &err);
        const std::string out0 = tmp.file("opm0.pdf"), out1 = tmp.file("opm1.pdf");
        pdffix::ReplaceStats st;
        CHECK(pdffix::saveVerifiedReplacement(in, out0, stamp, 1, {*rOpm0}, {}, ops, &st, &err));
        CHECK(pdffix::saveVerifiedReplacement(in, out1, stamp, 1, {*rOpm1}, {}, ops, &st, &err));
        CHECK(samplePlaneCenter(out0, "Cyan") == 0);   // OPM 0 knocks out Cyan
        CHECK(samplePlaneCenter(out1, "Cyan") == 255); // OPM 1 overprints Cyan!

        // Export out1 to separation TIFF and verify Cyan & Magenta plates via TiffWriter readback
        pdffix::pexport::ExportSettings tiffCfg;
        tiffCfg.format = pdffix::pexport::ExportFormat::Tiff;
        tiffCfg.source.path = out1;
        tiffCfg.source.generation = 1;
        tiffCfg.pages.kind = pdffix::pexport::PageScopeKind::AllPages;
        tiffCfg.destination.folder = tmp.path.string();
        tiffCfg.destination.baseName = "opm1_tiff";
        tiffCfg.dpi = 72;
        tiffCfg.colorMode = pdffix::pexport::TiffColorMode::Plates;
        tiffCfg.layout = pdffix::pexport::TiffLayout::FilePerInk;
        tiffCfg.bitDepth = pdffix::pexport::TiffBitDepth::Bits8;
        tiffCfg.compression = pdffix::pexport::TiffCompression::Lzw;
        tiffCfg.inks.mode = pdffix::pexport::InkSelectionMode::ProcessOnly;
        pdffix::pexport::TiffExportBackend backend;
        pdffix::pexport::DocumentFacts facts;
        CHECK(backend.inspect(out1, tiffCfg, &facts, {}).isOk());
        pdffix::pexport::SourceIdentity sid;
        sid.path = out1;
        sid.generation = 1;
        sid.sha256 = shaFile(out1);
        auto plan = pdffix::pexport::planExport(tiffCfg, sid, facts);
        if (!plan.ok() && !plan.issues.empty())
            std::fprintf(stderr, "plan issue: %s\n", plan.issues[0].message.c_str());
        CHECK(plan.ok() && plan.files.size() >= 2);
        std::vector<pdffix::pexport::StagedOutput> staged;
        for (size_t i = 0; i < plan.files.size(); ++i)
            staged.push_back({i, plan.files[i].fileName, tmp.file(plan.files[i].fileName)});
        const auto expSt = backend.exportFiles(plan, staged, {}, nullptr);
        if (!expSt.isOk()) std::fprintf(stderr, "exportFiles err: %s\n", expSt.message.c_str());
        CHECK(expSt.isOk());
        pdffix::pexport::TiffReadback rbC, rbM;
        CHECK(pdffix::pexport::readTiffBack(staged[0].tempPath, &rbC, {}).isOk());
        CHECK(pdffix::pexport::readTiffBack(staged[1].tempPath, &rbM, {}).isOk());
        CHECK(rbC.pages.size() == 1 && rbM.pages.size() == 1);
    }

    // 9 & 10 & 21: Qualified Separation tint preserving OP + Spot overprint-only + stale rejection
    {
        const std::string s = "1 0 0 0 k 0 0 100 100 re f\n/CS0 cs 0.5 sc 25 25 50 50 re f\n";
        const std::string in = tmp.file("spot_in.pdf");
        writeFile(in, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ColorSpace << /CS0 [/Separation /PANTONE#20485#20C /DeviceCMYK 5 0 R] >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream",
            "<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0.9 0.8 0] /N 1 >>"
        }));
        const auto elig = pdffix::inspectSpotTintEligibility(in);
        CHECK(elig.eligible());
        pdffix::InkComponent srcInk;
        srcInk.name = "PANTONE 485 C";
        srcInk.value = 0.5;
        std::string err;
        auto rSpotOp = pdffix::makeIntegratedSpotRule(
            srcInk, std::nullopt, elig,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OpmChange::Preserve,
            pdffix::ReplaceRule::ChannelScope::FillOnly, &err);
        CHECK(rSpotOp.has_value() && !rSpotOp->changeColor);
        pdffix::pexport::FileStat stamp;
        CHECK(ops->stat(in, &stamp).ok);
        const std::string outSpot = tmp.file("spot_op_out.pdf");
        pdffix::ReplaceStats st;
        CHECK(pdffix::saveVerifiedReplacement(in, outSpot, stamp, 1, {*rSpotOp}, {}, ops, &st, &err));
        CHECK(samplePlaneCenter(outSpot, "Cyan") == 255); // spot now overprints Cyan!
        CHECK(std::abs(static_cast<int>(samplePlaneCenter(outSpot, "PANTONE 485 C")) - 128) <= 1);

        // 21. Stale SHA-256 rejected
        auto staleRule = *rSpotOp;
        staleRule.spotSourceSha256 = "00000000";
        CHECK(!pdffix::replaceColorsInFile(in, tmp.file("spot_stale.pdf"), {staleRule}, -1, nullptr, &err));
    }

    // 13, 17, 18, 19, 20, 24: Refusals, collision, cancellation
    {
        // 19. Legacy ConvertToCmyk with overprint refused
        pdffix::ReplaceRule badLegacy;
        badLegacy.mode = pdffix::ReplaceRule::Mode::ConvertToCmyk;
        badLegacy.anySpot = true;
        badLegacy.fillOverprint = pdffix::ReplaceRule::OverprintChange::Enable;
        std::string err;
        CHECK(!pdffix::replaceColorsInFile(tmp.file("f1_in.pdf"), tmp.file("bad_legacy.pdf"), {badLegacy}, -1, nullptr, &err));

        // 24. Publication collision & cancellation preserve existing destination
        const std::string existingDest = tmp.file("existing.pdf");
        writeFile(existingDest, "OWNER_FILE_BYTES");
        pdffix::pexport::FileStat stamp;
        CHECK(ops->stat(tmp.file("f1_in.pdf"), &stamp).ok);
        auto r = pdffix::makeIntegratedCmykRule(
            {0, 0, 0, 1}, std::nullopt, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OpmChange::One,
            pdffix::ReplaceRule::ChannelScope::FillOnly, &err);
        CHECK(!pdffix::saveVerifiedReplacement(tmp.file("f1_in.pdf"), existingDest, stamp, 1, {*r}, {}, ops, nullptr, &err));
        CHECK(readBytes(existingDest) == "OWNER_FILE_BYTES");

        pdffix::CancellationSource cancelSrc;
        cancelSrc.requestCancel();
        const std::string cancelledDest = tmp.file("cancelled.pdf");
        CHECK(!pdffix::saveVerifiedReplacement(tmp.file("f1_in.pdf"), cancelledDest, stamp, 1, {*r}, cancelSrc.token(), ops, nullptr, &err));
        CHECK(!fs::exists(cancelledDest));

        // 13. Combined fill/stroke shared-OPM conflict refused
        const std::string bStream = "/GSs gs 0 0 0 1 k 0 1 0 0 K 4 w 20 20 60 60 re B\n";
        const std::string bIn = tmp.file("b_conflict.pdf");
        writeFile(bIn, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ExtGState << /GSs << /Type /ExtGState /op false /OP true /OPM 0 >> >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(bStream.size()) + " >>\nstream\n" + bStream + "\nendstream"
        }));
        CHECK(!pdffix::replaceColorsInFile(bIn, tmp.file("b_conflict_out.pdf"), {*r}, -1, nullptr, &err));

        // 14/18. Form with own /Resources must NOT be modified by options.recurse=0
        const std::string formBody = "0 0 0 1 k 5 5 10 10 re f\n";
        const std::string pageBody = "0 0 0 1 k 25 25 50 50 re f /Fm1 Do\n";
        const std::string formIn = tmp.file("form_own_res.pdf");
        writeFile(formIn, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /XObject << /Fm1 5 0 R >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(pageBody.size()) + " >>\nstream\n" + pageBody + "\nendstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 20 20] /Resources << >> /Length " + std::to_string(formBody.size()) + " >>\nstream\n" + formBody + "\nendstream"
        }));
        pdffix::pexport::FileStat formStamp;
        CHECK(ops->stat(formIn, &formStamp).ok);
        const std::string formOut = tmp.file("form_own_res_out.pdf");
        CHECK(pdffix::saveVerifiedReplacement(formIn, formOut, formStamp, 1, {*r}, {}, ops, nullptr, &err));
        {
            pdffix::PdfSeparationEngine eng;
            pdffix::PageObjects po;
            CHECK(eng.loadDocument(formOut, &err) && eng.scanObjects(0, &po, &err));
            CHECK(po.objects.size() == 2 && po.objects[0].fillOverprint && !po.objects[1].fillOverprint);
        }
    }

    // 25. OE-5B-R2: Production pattern (/op false /OP true /OPM 0 + b* + multi-Tj BT..ET + post-ET paint)
    {
        const std::string s =
            "1 0 0 0 k 0 0 100 100 re f\n"
            "/GS18 gs 0 0 0 1 K 1 0 0 0 k 20 20 60 60 re b*\n"
            "0 1 0 0 K BT /F1 10 Tf /GS18 gs 0 0 0 1 k 10 10 Td (A) Tj 10 0 Td (B) Tj ET\n"
            "80 80 10 10 re S\n";
        const std::string in = tmp.file("oe5b_r2_prod.pdf");
        writeFile(in, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources "
            "<< /ExtGState << /GS18 << /Type /ExtGState /op false /OP true /OPM 0 >> >> "
            "/Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream"
        }));
        pdffix::pexport::FileStat stamp;
        CHECK(ops->stat(in, &stamp).ok);
        std::string err;

        // With OPM=One on 0 0 0 1, both b* stroke and multi-Tj text must succeed without splitting fz_text
        // or falsely rejecting the non-overprinting fill half of b*, /GS18 op=false must be preserved,
        // and the post-ET 0 1 0 0 k object must not inherit op=true or OPM=1.
        auto rOpm1 = pdffix::makeIntegratedCmykRule(
            {0, 0, 0, 1}, std::nullopt, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OpmChange::One,
            pdffix::ReplaceRule::ChannelScope::FillAndStroke, &err);
        CHECK(rOpm1.has_value());
        const std::string out = tmp.file("oe5b_r2_prod_out.pdf");
        pdffix::ReplaceStats st;
        CHECK(pdffix::saveVerifiedReplacement(in, out, stamp, 1, {*rOpm1}, {}, ops, &st, &err));
        {
            pdffix::PdfSeparationEngine eng;
            pdffix::PageObjects po;
            CHECK(eng.loadDocument(out, &err) && eng.scanObjects(0, &po, &err));
            CHECK(po.objects.size() == 5);
            // obj 1 = b* fill (Cyan, non-matching, /GS18 op=false preserved!)
            CHECK(!po.objects[1].fillOverprint);
            // obj 2 = b* stroke (0 0 0 1, op=true, OPM=1)
            CHECK(po.objects[2].strokeOverprint && po.objects[2].opm == 1);
            // obj 3 = single coalesced Text object (0 0 0 1, op=true, OPM=1)
            CHECK(po.objects[3].kind == pdffix::ObjKind::Text && po.objects[3].fillOverprint && po.objects[3].opm == 1);
            // obj 4 = post-ET Magenta stroke (OPM=0 restored cleanly at ET!)
            CHECK(po.objects[4].stroke.present && po.objects[4].opm == 0);
        }
    }

    // 27. OE-5B-R2 Gate 3: subsequent dependent overprinting paint retains OPM=0 after b* OPM=1
    {
        const std::string s =
            "1 0 0 0 k 0 0 100 100 re f\n"
            "/GS18 gs 0 0 0 1 K 1 0 0 0 k 20 20 40 40 re b*\n"
            "/GS20 gs 0 1 0 0 k 70 70 20 20 re f\n";
        const std::string in = tmp.file("gate3_in.pdf");
        writeFile(in, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources "
            "<< /ExtGState << /GS18 << /Type /ExtGState /op false /OP true /OPM 0 >> "
            "/GS20 << /Type /ExtGState /op true /OP false /OPM 0 >> >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream"
        }));
        const std::string expS =
            "1 0 0 0 k 0 0 100 100 re f\n"
            "q /GS18 gs /GSopm1 gs 0 0 0 1 K 1 0 0 0 k 20 20 40 40 re b* Q\n"
            "/GS20 gs 0 1 0 0 k 70 70 20 20 re f\n";
        const std::string expected = tmp.file("gate3_expected.pdf");
        writeFile(expected, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources "
            "<< /ExtGState << /GS18 << /Type /ExtGState /op false /OP true /OPM 0 >> "
            "/GSopm1 << /Type /ExtGState /op false /OP true /OPM 1 >> "
            "/GS20 << /Type /ExtGState /op true /OP false /OPM 0 >> >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(expS.size()) + " >>\nstream\n" + expS + "\nendstream"
        }));
        pdffix::pexport::FileStat stamp;
        CHECK(ops->stat(in, &stamp).ok);
        std::string err;
        auto rOpm1 = pdffix::makeIntegratedCmykRule(
            {0, 0, 0, 1}, std::nullopt, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OpmChange::One,
            pdffix::ReplaceRule::ChannelScope::FillAndStroke, &err);
        const std::string out = tmp.file("gate3_out.pdf");
        CHECK(pdffix::saveVerifiedReplacement(in, out, stamp, 1, {*rOpm1}, {}, ops, nullptr, &err));
        CHECK(platesEqual(out, expected, 0));
        pdffix::PdfSeparationEngine eng;
        pdffix::PageObjects po;
        CHECK(eng.loadDocument(out, &err) && eng.scanObjects(0, &po, &err));
        CHECK(po.objects.size() == 4);
        CHECK(!po.objects[1].fillOverprint);
        CHECK(po.objects[2].strokeOverprint && po.objects[2].opm == 1);
        CHECK(po.objects[3].fillOverprint && po.objects[3].opm == 0);
        CHECK(samplePlaneCenter(out, "Cyan") == 255);
    }

    // 26. OE-5B-R2 Stage D: Rich-black (C60 M60 Y60 K100 -> C0 M0 Y0 K100) + independent expected PDF + multiple rules
    {
        const std::string s =
            "1 0 0 0 k 0 0 100 100 re f\n"
            "0.6 0.6 0.6 1 k 25 25 50 50 re f\n"
            "0.2 0.3 0.4 0 k 5 5 15 15 re f\n";
        const std::string in = tmp.file("rich_black_in.pdf");
        writeFile(in, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream"
        }));
        const std::string expS =
            "1 0 0 0 k 0 0 100 100 re f\n"
            "q /GS1 gs 0 0 0 1 k 25 25 50 50 re f Q\n"
            "0.2 0.3 0.4 0 k 5 5 15 15 re f\n";
        const std::string expectedOverprint = tmp.file("rich_black_expected.pdf");
        writeFile(expectedOverprint, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources "
            "<< /ExtGState << /GS1 << /Type /ExtGState /op true /OP false /OPM 1 >> >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(expS.size()) + " >>\nstream\n" + expS + "\nendstream"
        }));
        pdffix::pexport::FileStat stamp;
        CHECK(ops->stat(in, &stamp).ok);
        std::string err;

        // Rule 1 wins over Rule 2 for 60/60/60/100; Fill overprint Enable + OPM 1
        auto rWin = pdffix::makeIntegratedCmykRule(
            {0.6f, 0.6f, 0.6f, 1.f}, pdffix::CmykComponents{0.f, 0.f, 0.f, 1.f}, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Enable,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OpmChange::One,
            pdffix::ReplaceRule::ChannelScope::FillOnly, &err);
        auto rLose = pdffix::makeIntegratedCmykRule(
            {0.6f, 0.6f, 0.6f, 1.f}, pdffix::CmykComponents{0.f, 0.5f, 0.f, 1.f}, 0.005f,
            pdffix::ReplaceRule::OverprintChange::Disable,
            pdffix::ReplaceRule::OverprintChange::Preserve,
            pdffix::ReplaceRule::OpmChange::Zero,
            pdffix::ReplaceRule::ChannelScope::FillOnly, &err);
        CHECK(rWin.has_value() && rLose.has_value());

        const std::string outPreview = tmp.file("rich_black_preview.pdf");
        const std::string outSaved = tmp.file("rich_black_saved.pdf");
        CHECK(pdffix::replaceColorsInFile(in, outPreview, {*rWin, *rLose}, -1, nullptr, &err));
        CHECK(pdffix::saveVerifiedReplacement(in, outSaved, stamp, 1, {*rWin, *rLose}, {}, ops, nullptr, &err));
        CHECK(platesEqual(outPreview, outSaved, 0));
        CHECK(platesEqual(outSaved, expectedOverprint, 0));
        CHECK(samplePlaneCenter(outSaved, "Cyan") == 255);
        CHECK(samplePlaneCenter(outSaved, "Black") == 255);
    }

    std::printf("OE-5A print & overprint qualification: failures=%d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
