// Stage 2a tests for multi-label step and repeat (docs/prepress/STEP_REPEAT_SPEC.md section 13).
// Uses only generated PDFs.

#include "StepRepeat.h"
#include "WhitePlate.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#endif

namespace {

int gFail = 0;

void check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++gFail;
    }
}

std::filesystem::path tempDir() {
    auto p = std::filesystem::temp_directory_path() / "librexpress_sr2a_test";
    std::filesystem::create_directories(p);
    return p;
}

void writeFile(const std::filesystem::path& path, const std::string& bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

void writeLabelPdf(const std::filesystem::path& path, double w, double h,
                   const std::string& resources, const std::string& content,
                   const std::string& pageExtra = "", const std::string& catalogExtra = "") {
    std::vector<std::string> objs;
    objs.push_back("<< /Type /Catalog /Pages 2 0 R " + catalogExtra + " >>");
    objs.push_back("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    std::ostringstream page;
    page << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " << w << " " << h << "] "
         << "/Resources " << resources << " " << pageExtra << " /Contents 4 0 R >>";
    objs.push_back(page.str());
    std::ostringstream strm;
    strm << "<< /Length " << content.size() << " >>\nstream\n" << content << "\nendstream";
    objs.push_back(strm.str());

    std::string pdf = "%PDF-1.4\n%\xe2\xe3\xcf\xd3\n";
    std::vector<size_t> offsets;
    for (size_t i = 0; i < objs.size(); ++i) {
        offsets.push_back(pdf.size());
        pdf += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    const size_t xrefPos = pdf.size();
    pdf += "xref\n0 " + std::to_string(objs.size() + 1) + "\n";
    pdf += "0000000000 65535 f \n";
    for (size_t off : offsets) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010zu 00000 n \n", off);
        pdf += buf;
    }
    pdf += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root 1 0 R >>\n";
    pdf += "startxref\n" + std::to_string(xrefPos) + "\n%%EOF\n";
    writeFile(path, pdf);
}

std::string sepRes(const std::string& name, const std::string& cmyk) {
    return "<< /ColorSpace << /S0 [/Separation /" + name +
           " /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [" + cmyk + "] /N 1 >>] >> >>";
}

double peakMemoryMb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc = {};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        return static_cast<double>(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
#endif
    return 0.0;
}

void testSR21_PlacementModes() {
    const auto dir = tempDir();
    const auto l1 = dir / "sr21_l1.pdf";
    const auto l2 = dir / "sr21_l2.pdf";
    const auto l3 = dir / "sr21_l3.pdf";
    writeLabelPdf(l1, 100, 100, sepRes("SpotA", "1 0 0 0"), "/S0 cs 1 scn 10 10 80 80 re f");
    writeLabelPdf(l2, 100, 100, sepRes("SpotB", "0 1 0 0"), "/S0 cs 1 scn 10 10 80 80 re f");
    writeLabelPdf(l3, 100, 100, sepRes("SpotC", "0 0 1 0"), "/S0 cs 1 scn 10 10 80 80 re f");

    pdffix::StepRepeatOptions o;
    o.columns = 3;
    o.rows = 3;
    o.gapAcrossPt = 10;
    o.gapAroundPt = 10;
    o.labels = {
        {l1.string(), 0, {0, 0, 100, 100}},
        {l2.string(), 0, {0, 0, 100, 100}},
        {l3.string(), 0, {0, 0, 100, 100}},
    };

    pdffix::CancellationToken cancel;
    std::string err;

    // PerColumn
    {
        o.placementMode = pdffix::LabelPlacementMode::PerColumn;
        const auto out = dir / "sr21_col.pdf";
        std::filesystem::remove(out);
        check(pdffix::writeStepRepeat(l1.string(), out.string(), o, nullptr, cancel, {}, nullptr, &err),
              "SR-21 PerColumn write+check ok: " + err);
    }
    // PerRow
    {
        o.placementMode = pdffix::LabelPlacementMode::PerRow;
        const auto out = dir / "sr21_row.pdf";
        std::filesystem::remove(out);
        check(pdffix::writeStepRepeat(l1.string(), out.string(), o, nullptr, cancel, {}, nullptr, &err),
              "SR-21 PerRow write+check ok: " + err);
    }
    // PerPosition
    {
        o.placementMode = pdffix::LabelPlacementMode::PerPosition;
        o.positionLabels = {0, 1, 2, 2, 0, 1, 1, 2, 0};
        const auto out = dir / "sr21_pos.pdf";
        std::filesystem::remove(out);
        check(pdffix::writeStepRepeat(l1.string(), out.string(), o, nullptr, cancel, {}, nullptr, &err),
              "SR-21 PerPosition write+check ok: " + err);
    }
    // SR-21 extra: same file added twice
    {
        pdffix::StepRepeatOptions same = o;
        same.columns = 2;
        same.rows = 1;
        same.placementMode = pdffix::LabelPlacementMode::PerColumn;
        same.labels = {
            {l1.string(), 0, {0, 0, 100, 100}},
            {l1.string(), 0, {0, 0, 100, 100}},
        };
        const auto out = dir / "sr21_same_twice.pdf";
        std::filesystem::remove(out);
        check(pdffix::writeStepRepeat(l1.string(), out.string(), same, nullptr, cancel, {}, nullptr, &err),
              "SR-21 same file added twice ok: " + err);
    }

    // SR-21 extra: two pages of the SAME PDF whose nested forms without /Resources need different page resources.
    {
        const auto twoPg = dir / "sr21_twopages_nested.pdf";
        std::vector<std::string> objs;
        objs.push_back("<< /Type /Catalog /Pages 2 0 R >>");
        objs.push_back("<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>");
        objs.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] "
                       "/Resources << /ColorSpace << /S0 [/Separation /PgOneSpot /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0 0 0] /N 1 >>] >> /XObject << /F 5 0 R >> >> /Contents 6 0 R >>");
        objs.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] "
                       "/Resources << /ColorSpace << /S0 [/Separation /PgTwoSpot /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 0 0] /N 1 >>] >> /XObject << /F 5 0 R >> >> /Contents 6 0 R >>");
        const std::string formStream = "/S0 cs 1 scn 10 10 80 80 re f";
        objs.push_back("<< /Type /XObject /Subtype /Form /BBox [0 0 100 100] /Length " + std::to_string(formStream.size()) +
                       " >>\nstream\n" + formStream + "\nendstream");
        const std::string pgStream = "/F Do";
        objs.push_back("<< /Length " + std::to_string(pgStream.size()) + " >>\nstream\n" + pgStream + "\nendstream");
        std::string pdf = "%PDF-1.4\n%\xe2\xe3\xcf\xd3\n";
        std::vector<size_t> offsets;
        for (size_t i = 0; i < objs.size(); ++i) {
            offsets.push_back(pdf.size());
            pdf += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
        }
        const size_t xrefPos = pdf.size();
        pdf += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
        for (size_t off : offsets) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%010zu 00000 n \n", off);
            pdf += buf;
        }
        pdf += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
               std::to_string(xrefPos) + "\n%%EOF\n";
        writeFile(twoPg, pdf);

        pdffix::StepRepeatOptions tp;
        tp.columns = 2;
        tp.rows = 1;
        tp.placementMode = pdffix::LabelPlacementMode::PerColumn;
        tp.labels = {
            {twoPg.string(), 0, {0, 0, 100, 100}},
            {twoPg.string(), 1, {0, 0, 100, 100}},
        };
        const auto out = dir / "sr21_twopages_out.pdf";
        std::filesystem::remove(out);
        check(pdffix::writeStepRepeat(twoPg.string(), out.string(), tp, nullptr, cancel, {}, nullptr, &err),
              "SR-21 two pages of same PDF with shared resource-less form ok: " + err);
    }

    // Review item 2: second label 0.09 mm wider or taller than label 1, at all 4 rotations.
    {
        const double d = 0.09 * 72.0 / 25.4;
        const auto wider = dir / "sr2a_wider.pdf";
        const auto taller = dir / "sr2a_taller.pdf";
        writeLabelPdf(wider, 100 + d, 100, sepRes("SpotW", "0 0 1 0"), "/S0 cs 1 scn 10 10 80 80 re f");
        writeLabelPdf(taller, 100, 100 + d, sepRes("SpotT", "0 1 0 1"), "/S0 cs 1 scn 10 10 80 80 re f");
        for (int rot : {0, 90, 180, 270}) {
            pdffix::StepRepeatOptions ow;
            ow.columns = 2; ow.rows = 1; ow.rotation = rot; ow.gapAcrossPt = 10; ow.gapAroundPt = 10;
            ow.labels = {{l1.string(), 0, {0, 0, 100, 100}}, {wider.string(), 0, {0, 0, 100 + d, 100}}};
            const auto outW = dir / ("sr2a_wider_" + std::to_string(rot) + ".pdf");
            std::filesystem::remove(outW);
            check(pdffix::writeStepRepeat(l1.string(), outW.string(), ow, nullptr, cancel, {}, nullptr, &err),
                  "Item 2: 0.09 mm wider label at rot " + std::to_string(rot) + " ok: " + err);

            pdffix::StepRepeatOptions ot;
            ot.columns = 2; ot.rows = 1; ot.rotation = rot; ot.gapAcrossPt = 10; ot.gapAroundPt = 10;
            ot.labels = {{l1.string(), 0, {0, 0, 100, 100}}, {taller.string(), 0, {0, 0, 100, 100 + d}}};
            const auto outT = dir / ("sr2a_taller_" + std::to_string(rot) + ".pdf");
            std::filesystem::remove(outT);
            check(pdffix::writeStepRepeat(l1.string(), outT.string(), ot, nullptr, cancel, {}, nullptr, &err),
                  "Item 2: 0.09 mm taller label at rot " + std::to_string(rot) + " ok: " + err);
        }
    }
}

void testSR22_CmykGroupMix() {
    const auto dir = tempDir();
    const auto l1 = dir / "sr22_grp.pdf";
    const auto l2 = dir / "sr22_plain.pdf";
    const auto l3 = dir / "sr22_cmyk.pdf";
    writeLabelPdf(l1, 100, 100, sepRes("SpotG", "1 0 1 0"),
                  "/S0 cs 1 scn 10 10 80 80 re f",
                  "/Group << /S /Transparency /CS /DeviceCMYK >>");
    writeLabelPdf(l2, 100, 100, sepRes("SpotP", "0 1 1 0"),
                  "/S0 cs 1 scn 10 10 80 80 re f");
    writeLabelPdf(l3, 100, 100, "<< >>",
                  "0.5 0.2 0 0 k 10 10 80 80 re f");

    pdffix::StepRepeatOptions o;
    o.columns = 3;
    o.rows = 1;
    o.labels = {
        {l1.string(), 0, {0, 0, 100, 100}},
        {l2.string(), 0, {0, 0, 100, 100}},
        {l3.string(), 0, {0, 0, 100, 100}},
    };
    const auto out = dir / "sr22_out.pdf";
    std::filesystem::remove(out);
    pdffix::CancellationToken cancel;
    std::string err;
    check(pdffix::writeStepRepeat(l1.string(), out.string(), o, nullptr, cancel, {}, nullptr, &err),
          "SR-22 CMYK group + plain labels ok: " + err);
}

void testSR23_Refusals() {
    const auto dir = tempDir();
    const auto l1 = dir / "sr23_l1.pdf";
    const auto l2DiffSize = dir / "sr23_diff.pdf";
    const auto l2Layers = dir / "sr23_layers.pdf";
    const auto l2RgbGrp = dir / "sr23_rgb.pdf";
    writeLabelPdf(l1, 100, 100, "<< >>", "1 0 0 0 k 10 10 80 80 re f");
    writeLabelPdf(l2DiffSize, 100.6, 100, "<< >>", "0 1 0 0 k 10 10 80 80 re f");  // ~0.21 mm wider
    writeLabelPdf(l2Layers, 100, 100, "<< >>", "0 1 0 0 k 10 10 80 80 re f", "",
                  "/OCProperties << /OCGs [] /D << >> >>");
    writeLabelPdf(l2RgbGrp, 100, 100, "<< >>", "0 1 0 0 k 10 10 80 80 re f",
                  "/Group << /S /Transparency /CS /DeviceRGB >>");

    pdffix::StepRepeatPlan plan;
    std::string err;
    pdffix::CancellationToken cancel;

    // 1. Sizes differ by ~0.21 mm
    {
        pdffix::StepRepeatOptions o;
        o.columns = 2; o.rows = 1;
        o.labels = {{l1.string(), 0, {0, 0, 100, 100}}, {l2DiffSize.string(), 0, {0, 0, 100.6, 100}}};
        check(!pdffix::planStepRepeat(o, &plan, &err) && err.find("mm") != std::string::npos,
              "SR-23 size mismatch refused with sizes: " + err);
    }
    // 2. Label placed nowhere
    {
        pdffix::StepRepeatOptions o;
        o.columns = 1; o.rows = 2;
        o.placementMode = pdffix::LabelPlacementMode::PerColumn;
        o.labels = {{l1.string(), 0, {0, 0, 100, 100}}, {l1.string(), 0, {0, 0, 100, 100}}};
        check(!pdffix::planStepRepeat(o, &plan, &err) && err.find("not placed") != std::string::npos,
              "SR-23 unplaced label refused: " + err);
    }
    // 3. Second file with layers
    {
        pdffix::StepRepeatOptions o;
        o.columns = 2; o.rows = 1;
        o.labels = {{l1.string(), 0, {0, 0, 100, 100}}, {l2Layers.string(), 0, {0, 0, 100, 100}}};
        const auto out = dir / "sr23_layers_out.pdf";
        std::filesystem::remove(out);
        check(!pdffix::writeStepRepeat(l1.string(), out.string(), o, nullptr, cancel, {}, nullptr, &err) &&
                  err.find("layer") != std::string::npos,
              "SR-23 second file with layers refused: " + err);
    }
    // 4. RGB blending mixed with CMYK
    {
        pdffix::StepRepeatOptions o;
        o.columns = 2; o.rows = 1;
        o.labels = {{l1.string(), 0, {0, 0, 100, 100}}, {l2RgbGrp.string(), 0, {0, 0, 100, 100}}};
        const auto out = dir / "sr23_rgb_out.pdf";
        std::filesystem::remove(out);
        check(!pdffix::writeStepRepeat(l1.string(), out.string(), o, nullptr, cancel, {}, nullptr, &err) &&
                  err.find("CMYK") != std::string::npos,
              "SR-23 RGB group refused: " + err);
    }
    // 5. > 24 labels
    {
        pdffix::StepRepeatOptions o;
        o.columns = 25; o.rows = 1;
        for (int i = 0; i < 25; ++i) o.labels.push_back({l1.string(), 0, {0, 0, 100, 100}});
        check(!pdffix::planStepRepeat(o, &plan, &err) && err.find("24") != std::string::npos,
              "SR-23 >24 labels refused: " + err);
    }
}

void testSR24_InkWarnings() {
    const auto dir = tempDir();
    const auto l1 = dir / "sr24_l1.pdf";
    const auto l2 = dir / "sr24_l2.pdf";
    writeLabelPdf(l1, 100, 100, sepRes("BrandGreen", "1 0 1 0"), "/S0 cs 1 scn 10 10 80 80 re f");
    writeLabelPdf(l2, 100, 100, sepRes("brandgreen", "0 1 1 0"), "/S0 cs 1 scn 10 10 80 80 re f");

    pdffix::StepRepeatOptions o;
    o.columns = 2; o.rows = 1;
    o.labels = {{l1.string(), 0, {0, 0, 100, 100}}, {l2.string(), 0, {0, 0, 100, 100}}};
    pdffix::LayoutInksReport rep;
    pdffix::CancellationToken cancel;
    std::string err;
    check(pdffix::findMultiLabelInks(l1.string(), o, cancel, &rep, &err), "SR-24 findMultiLabelInks ok: " + err);
    bool sawCollision = false;
    for (const auto& w : rep.warnings)
        if (w.find("spaces or capital") != std::string::npos) sawCollision = true;
    check(sawCollision, "SR-24 warns on case/space spot name collision");

    // Different alternates for the exact same spot name.
    const auto l3 = dir / "sr24_l3.pdf";
    writeLabelPdf(l3, 100, 100, sepRes("BrandGreen", "0 1 0 0"), "/S0 cs 1 scn 10 10 80 80 re f");
    o.labels = {{l1.string(), 0, {0, 0, 100, 100}}, {l3.string(), 0, {0, 0, 100, 100}}};
    check(pdffix::findMultiLabelInks(l1.string(), o, cancel, &rep, &err), "SR-24 alt check ok: " + err);
    bool sawAlt = false;
    for (const auto& w : rep.warnings)
        if (w.find("different alternate") != std::string::npos) sawAlt = true;
    check(sawAlt, "SR-24 warns on differing alternate definitions");
}

void testSR25_SourceChanged() {
    const auto dir = tempDir();
    const auto l1 = dir / "sr25_l1.pdf";
    const auto l2 = dir / "sr25_l2.pdf";
    writeLabelPdf(l1, 100, 100, "<< >>", "1 0 0 0 k 10 10 80 80 re f");
    writeLabelPdf(l2, 100, 100, "<< >>", "0 1 0 0 k 10 10 80 80 re f");
    pdffix::pexport::FileStat stale;
    stale.size = 999999;  // does not match real file on disk
    pdffix::StepRepeatOptions o;
    o.columns = 2; o.rows = 1;
    o.labels = {{l1.string(), 0, {0, 0, 100, 100}}, {l2.string(), 0, {0, 0, 100, 100}, stale}};
    const auto out = dir / "sr25_out.pdf";
    std::filesystem::remove(out);
    pdffix::CancellationToken cancel;
    std::string err;
    check(!pdffix::writeStepRepeat(l1.string(), out.string(), o, nullptr, cancel, {}, nullptr, &err),
          "SR-25 changed source file refused");
    check(!std::filesystem::exists(out), "SR-25 leaves no output file");
}

void testSR26_AndDamagedLayouts() {
    const auto dir = tempDir();
    const auto l1 = dir / "sr26_l1.pdf";
    const auto l2 = dir / "sr26_l2.pdf";
    writeLabelPdf(l1, 100, 100, sepRes("SpotOne", "1 0 0 0"), "/S0 cs 1 scn 10 10 80 80 re f");
    writeLabelPdf(l2, 100, 100, sepRes("SpotTwo", "0 1 0 0"), "/S0 cs 1 scn 10 10 80 80 re f");

    pdffix::StepRepeatOptions o;
    o.columns = 2; o.rows = 1;
    o.labels = {{l1.string(), 0, {0, 0, 100, 100}}, {l2.string(), 0, {0, 0, 100, 100}}};
    const auto out = dir / "sr26_good.pdf";
    std::filesystem::remove(out);
    pdffix::CancellationToken cancel;
    std::string err;
    check(pdffix::writeStepRepeat(l1.string(), out.string(), o, nullptr, cancel, {}, nullptr, &err),
          "SR-26 good multi-label layout ok: " + err);

    // SR-26: White plate must refuse this multi-label layout via PieceInfo mark.
    pdffix::WhitePlateOptions wpOpts;
    wpOpts.pageIndex = 0;
    wpOpts.labelPt[0] = 0; wpOpts.labelPt[1] = 0; wpOpts.labelPt[2] = 200; wpOpts.labelPt[3] = 100;
    pdffix::WhitePlatePlan wpPlan;
    check(!pdffix::planWhitePlate(out.string(), wpOpts, cancel, {}, &wpPlan, &err),
          "SR-26 white plate refuses multi-label layout (err=" + err + ")");

#if PDFFIX_HAVE_MUPDF
    // Damaged layout 1: two labels swapped (/L1 <-> /L2 in page contents)
    {
        const auto swapped = dir / "sr26_swapped.pdf";
        std::filesystem::remove(swapped);
        fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
        pdf_document* doc = pdf_open_document(ctx, out.string().c_str());
        pdf_page* pg = pdf_load_page(ctx, doc, 0);
        pdf_obj* cont = pdf_dict_get(ctx, pg->obj, PDF_NAME(Contents));
        fz_buffer* buf = pdf_load_stream(ctx, cont);
        std::string s(reinterpret_cast<const char*>(buf->data), buf->len);
        fz_drop_buffer(ctx, buf);
        for (size_t pos = 0; pos < s.size();) {
            if (s.compare(pos, 3, "/L1") == 0) { s[pos + 2] = '2'; pos += 3; }
            else if (s.compare(pos, 3, "/L2") == 0) { s[pos + 2] = '1'; pos += 3; }
            else ++pos;
        }
        fz_buffer* nbuf = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char*>(s.data()), s.size());
        pdf_update_stream(ctx, doc, cont, nbuf, 0);
        fz_drop_buffer(ctx, nbuf);
        pdf_write_options wo = pdf_default_write_options;
        pdf_save_document(ctx, doc, swapped.string().c_str(), &wo);
        fz_drop_page(ctx, &pg->super);
        fz_drop_document(ctx, &doc->super);
        fz_drop_context(ctx);
        check(!pdffix::checkStepRepeat(l1.string(), swapped.string(), o, cancel, {}, &err),
              "damaged layout: swapped labels refused (err=" + err + ")");
    }

    // Damaged layout 2: ink of second label missing (/L2 stream cleared)
    {
        const auto missing = dir / "sr26_missing_ink.pdf";
        std::filesystem::remove(missing);
        fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
        pdf_document* doc = pdf_open_document(ctx, out.string().c_str());
        pdf_page* pg = pdf_load_page(ctx, doc, 0);
        pdf_obj* l2Form = pdf_dict_getp(ctx, pg->obj, "Resources/XObject/L2");
        fz_buffer* empty = fz_new_buffer(ctx, 1);
        pdf_update_stream(ctx, doc, l2Form, empty, 0);
        fz_drop_buffer(ctx, empty);
        pdf_write_options wo = pdf_default_write_options;
        pdf_save_document(ctx, doc, missing.string().c_str(), &wo);
        fz_drop_page(ctx, &pg->super);
        fz_drop_document(ctx, &doc->super);
        fz_drop_context(ctx);
        check(!pdffix::checkStepRepeat(l1.string(), missing.string(), o, cancel, {}, &err),
              "damaged layout: missing ink on label 2 refused (err=" + err + ")");
    }

    // Damaged layout 3 (Item 3): extra artwork printed in the gap between copies on a multi-label layout.
    {
        pdffix::StepRepeatOptions og = o;
        og.gapAcrossPt = 20;
        const auto goodGap = dir / "sr26_gap_good.pdf";
        const auto badGap = dir / "sr26_gap_bad.pdf";
        std::filesystem::remove(goodGap);
        std::filesystem::remove(badGap);
        check(pdffix::writeStepRepeat(l1.string(), goodGap.string(), og, nullptr, cancel, {}, nullptr, &err),
              "Item 3 good gap layout ok: " + err);
        fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
        pdf_document* doc = pdf_open_document(ctx, goodGap.string().c_str());
        pdf_page* pg = pdf_load_page(ctx, doc, 0);
        pdf_obj* cont = pdf_dict_get(ctx, pg->obj, PDF_NAME(Contents));
        fz_buffer* buf = pdf_load_stream(ctx, cont);
        std::string s(reinterpret_cast<const char*>(buf->data), buf->len);
        fz_drop_buffer(ctx, buf);
        s += "\nq 0 0 0 1 k 105 20 10 60 re f Q\n";  // ink right in the 20 pt gap between copy 1 and copy 2
        fz_buffer* nbuf = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char*>(s.data()), s.size());
        pdf_update_stream(ctx, doc, cont, nbuf, 0);
        fz_drop_buffer(ctx, nbuf);
        pdf_write_options wo = pdf_default_write_options;
        pdf_save_document(ctx, doc, badGap.string().c_str(), &wo);
        fz_drop_page(ctx, &pg->super);
        fz_drop_document(ctx, &doc->super);
        fz_drop_context(ctx);
        check(!pdffix::checkStepRepeat(l1.string(), badGap.string(), og, cancel, {}, &err),
              "Item 3 damaged layout: ink in gap refused (err=" + err + ")");
    }
#endif
}

void testBenchmark100Copies4Labels() {
    const auto dir = tempDir();
    std::vector<pdffix::StepRepeatLabel> labels;
    for (int i = 0; i < 4; ++i) {
        const auto p = dir / ("bench_l" + std::to_string(i + 1) + ".pdf");
        std::string cmyk = i == 0 ? "1 0 0 0" : i == 1 ? "0 1 0 0" : i == 2 ? "0 0 1 0" : "0 0 0 1";
        writeLabelPdf(p, 80, 60, sepRes("BenchSpot" + std::to_string(i + 1), cmyk),
                      "/S0 cs 1 scn 5 5 70 50 re f");
        labels.push_back({p.string(), 0, {0, 0, 80, 60}});
    }
    pdffix::StepRepeatOptions o;
    o.columns = 4;
    o.rows = 25;
    o.gapAcrossPt = 5;
    o.gapAroundPt = 5;
    o.labels = labels;
    const auto out = dir / "bench_100.pdf";
    std::filesystem::remove(out);
    pdffix::CancellationToken cancel;
    std::string err;
    const auto t0 = std::chrono::steady_clock::now();
    check(pdffix::writeStepRepeat(labels[0].path, out.string(), o, nullptr, cancel, {}, nullptr, &err),
          "benchmark 100 copies of 4 labels ok: " + err);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    std::cout << "BENCHMARK 100 copies (4x25) of 4 labels: " << ms << " ms, peak memory: "
              << peakMemoryMb() << " MB\n";
}

}  // namespace

int main() {
    testSR21_PlacementModes();
    testSR22_CmykGroupMix();
    testSR23_Refusals();
    testSR24_InkWarnings();
    testSR25_SourceChanged();
    testSR26_AndDamagedLayouts();
    testBenchmark100Copies4Labels();
    if (gFail > 0) {
        std::cerr << gFail << " failure(s).\n";
        return 1;
    }
    std::cout << "step_repeat_2a_test: ALL PASSED\n";
    return 0;
}
