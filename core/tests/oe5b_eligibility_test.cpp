// OE-5B: Colour Replacement Eligibility Correction and Capability-Specific Admission.

#include "ColorReplace.h"
#include "ColourReplacementEditorModel.h"
#include "ImageInspection.h"
#include "InkComponentModel.h"
#include "PdfSeparationEngine.h"
#include "export_tiff_test_support.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#endif

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
using namespace pdffix;
namespace fs = std::filesystem;

std::string ref(int object) { return std::to_string(object) + " 0 R"; }

void write(const std::string& file, const std::string& bytes) {
    std::ofstream out(fs::u8path(file), std::ios::binary);
    out << bytes;
    CHECK(out.good());
}

PageObjects scan(const std::string& file, bool qualify = true) {
    PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(file, &error));
    ScanOptions options;
    options.qualifyCmykReplacementSample = qualify;
    PageObjects page;
    CHECK(engine.scanObjects(0, options, &page, nullptr, &error));
    CHECK(!page.truncated);
    return page;
}

bool near(float a, float b) { return std::fabs(a - b) < .0001f; }

std::string productionStylePdf() {
    tt::MiniPdf pdf;
    const auto labForm = ref(pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 10 10] /Resources << /ColorSpace << "
        "/Lab [/Lab << /WhitePoint [0.9505 1 1.089] >>] >> >>", "0 0 10 10 re f"));
    const auto smaskForm = ref(pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 10 10]", "0 0 10 10 re f"));
    const auto glyph = ref(pdf.stream("", "0 0 0 0 0 0 d1 0 0 m 1 1 l S"));
    const auto type3 = ref(pdf.add(
        "<< /Type /Font /Subtype /Type3 /FontBBox [0 0 1 1] /FontMatrix [0.001 0 0 0.001 0 0] "
        "/CharProcs << /a " + glyph + " >> /Encoding << /Type /Encoding /Differences [97 /a] >> "
        "/FirstChar 97 /LastChar 97 /Widths [1] >>"));
    const auto ap = ref(pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 10 10]", "0 0 10 10 re f"));
    const auto annot = ref(pdf.add(
        "<< /Type /Annot /Subtype /Square /Rect [150 150 170 170] /AP << /N " + ap + " >> >>"));
    const std::string resources =
        "/ColorSpace << /DefaultRGB /DeviceRGB /DefaultGray /DeviceGray "
        "/Lab [/Lab << /WhitePoint [0.9505 1 1.089] >>] "
        "/Idx [/Indexed /DeviceRGB 1 <000000FFFFFF>] >> "
        "/Font << /T3 " + type3 + " >> "
        "/XObject << /Fm " + labForm + " >> "
        "/ExtGState << /GS << /SMask << /S /Luminosity /G " + smaskForm + " >> >> >>";
    pdf.page("0.5 0 0 0 k 10 10 50 50 re f\n", resources, "/MediaBox [0 0 200 200]",
             "/Annots [" + annot + "]");
    return pdf.build();
}

std::string ambiguityPdf(bool defaultCmyk, bool brokenIcc) {
    tt::MiniPdf pdf;
    std::string resources = "/XObject << /Fm " +
        ref(pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 10 10]", "0 0 10 10 re f")) + " >> ";
    if (defaultCmyk) {
        resources += "/ColorSpace << /DefaultCMYK /DeviceRGB >> ";
    } else if (brokenIcc) {
        const auto profile = ref(pdf.stream("/N 4 /Alternate /DeviceCMYK", "not-an-icc-profile"));
        resources += "/ColorSpace << /CS1 [/ICCBased " + profile + "] >> ";
    }
    pdf.page("0 0 1 RG 10 10 20 20 re f\n", resources);
    return pdf.build();
}

#if PDFFIX_HAVE_MUPDF
// The real CMYK profile embedded in testdata/oe2_inks/icc.pdf (object 10).
std::string cmykProfile() {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    CHECK(ctx);
    pdf_document* doc = nullptr;
    fz_buffer* buffer = nullptr;
    std::string bytes;
    fz_var(doc);
    fz_var(buffer);
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        doc = pdf_open_document(ctx, PDFFIX_TESTDATA_DIR "/oe2_inks/icc.pdf");
        buffer = pdf_load_stream_number(ctx, doc, 10);
        unsigned char* data = nullptr;
        const size_t size = fz_buffer_storage(ctx, buffer, &data);
        bytes.assign(reinterpret_cast<const char*>(data), size);
    }
    fz_always(ctx) {
        fz_drop_buffer(ctx, buffer);
        pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) { bytes.clear(); }
    fz_drop_context(ctx);
    CHECK(bytes.size() > 128);
    return bytes;
}

// DeviceCMYK artwork on a page whose DefaultCMYK is an ICC profile, optionally with an ICC colour too.
std::string iccDefaultPdf(bool alsoNamedIcc) {
    tt::MiniPdf pdf;
    const auto space = "[/ICCBased " + ref(pdf.stream("/N 4", cmykProfile())) + "]";
    std::string resources = "/ColorSpace << /DefaultCMYK " + space;
    if (alsoNamedIcc) resources += " /CS1 " + space;
    pdf.page("0.5 0 0 0 k 10 10 50 50 re f\n", resources + " >>");
    return pdf.build();
}
#endif

std::string type3Pdf() {
    tt::MiniPdf pdf;
    const auto glyph = ref(pdf.stream("", "500 0 0 0 500 500 d1\n0 0 400 400 re f\n"));
    const auto procs = ref(pdf.add("<< /A " + glyph + " >>"));
    const auto encoding = ref(pdf.add("<< /Type /Encoding /Differences [65 /A] >>"));
    const auto type3 = ref(pdf.add(
        "<< /Type /Font /Subtype /Type3 /FontBBox [0 0 500 500] /FontMatrix [0.001 0 0 0.001 0 0] "
        "/CharProcs " + procs + " /Encoding " + encoding + " /FirstChar 65 /LastChar 65 /Widths [500] "
        "/Resources << >> >>"));
    pdf.page("0 0 0 1 k BT /T3 40 Tf 20 80 Td (A) Tj ET\n", "/Font << /T3 " + type3 + " >>");
    return pdf.build();
}

#if PDFFIX_HAVE_MUPDF
std::string resourceAt(const std::string& file, const char* path) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    CHECK(ctx);
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    fz_var(doc);
    fz_var(page);
    std::string value = "<missing>";
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        doc = pdf_open_document(ctx, file.c_str());
        page = pdf_load_page(ctx, doc, 0);
        pdf_obj* entry = pdf_resolve_indirect(ctx, pdf_dict_getp(ctx, pdf_page_resources(ctx, page), path));
        if (pdf_is_name(ctx, entry)) value = std::string("/") + pdf_to_name(ctx, entry);
        else if (pdf_is_dict(ctx, entry)) value = "<dict>";
        else if (pdf_is_array(ctx, entry)) value = "<array>";
        else if (entry) value = "<value>";
    }
    fz_always(ctx) {
        pdf_drop_page(ctx, page);
        pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) { value = "<error>"; }
    fz_drop_context(ctx);
    return value;
}

void mutateDropDefaultCmyk(const std::string& file) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    CHECK(ctx);
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    fz_var(doc);
    fz_var(page);
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        doc = pdf_open_document(ctx, file.c_str());
        page = pdf_load_page(ctx, doc, 0);
        pdf_obj* colors = pdf_dict_get(ctx, pdf_page_resources(ctx, page), PDF_NAME(ColorSpace));
        pdf_dict_del(ctx, colors, PDF_NAME(DefaultCMYK));
        pdf_write_options opts = pdf_default_write_options;
        opts.do_incremental = 1;
        pdf_save_document(ctx, doc, file.c_str(), &opts);
    }
    fz_always(ctx) {
        pdf_drop_page(ctx, page);
        pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) { CHECK(false); }
    fz_drop_context(ctx);
}
#endif

bool hasDeviceCmykFill(const PageObjects& page) {
    for (const auto& object : page.objects) {
        if (object.kind == ObjKind::Path && object.fill.present && object.fill.observedSpace &&
            object.fill.observedSpace->classification == ObservedSpaceClass::DeviceCMYK &&
            object.fill.comps.size() == 4 && near(object.fill.comps[0], .5f) &&
            near(object.fill.comps[1], 0.f) && near(object.fill.comps[2], 0.f) &&
            near(object.fill.comps[3], 0.f)) return true;
    }
    return false;
}

}  // namespace

int main() {
    if (!PdfSeparationEngine::isMupdfLinked()) { std::puts("MuPDF unavailable"); return 0; }
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto folder = fs::temp_directory_path() / ("librexpress-oe5b-" + std::to_string(stamp));
    CHECK(fs::create_directory(folder));
    const auto file = [&](const char* leaf) { return (folder / leaf).u8string(); };

    // 1. Production-style page: unrelated colour spaces, Type 3 font, soft-mask
    // group, Form and annotation appearance no longer disable valid DeviceCMYK paths.
    const auto rich = file("production-style.pdf");
    write(rich, productionStylePdf());
    PageObjects admitted = scan(rich);
    CHECK(hasDeviceCmykFill(admitted));
    CHECK(admitted.cmykAdmission.colourRestriction.empty());
    CHECK(admitted.cmykAdmission.overprintRestriction.empty());
    CHECK(admitted.cmykReplacementSampleSafe);

    // 2. Genuine substitution hazards restrict colour only; overprint stays admitted.
    const auto defaultCmyk = file("defaultcmyk.pdf");
    write(defaultCmyk, ambiguityPdf(true, false));
    PageObjects defaultRestricted = scan(defaultCmyk);
    CHECK(!defaultRestricted.cmykAdmission.colourRestriction.empty());
    CHECK(defaultRestricted.cmykAdmission.overprintRestriction.empty());
    CHECK(!defaultRestricted.cmykReplacementSampleSafe);
    const auto brokenIcc = file("broken-icc.pdf");
    write(brokenIcc, ambiguityPdf(false, true));
    PageObjects iccRestricted = scan(brokenIcc);
    CHECK(iccRestricted.cmykAdmission.colourRestriction.find("ICCBased CMYK") != std::string::npos);
    CHECK(iccRestricted.cmykAdmission.overprintRestriction.empty());

#if PDFFIX_HAVE_MUPDF
    // An ICC DefaultCMYK only names the profile of the DeviceCMYK operands: they can be edited,
    // and stay DeviceCMYK under the same profile.
    {
        const auto iccDefault = file("defaultcmyk-icc.pdf");
        write(iccDefault, iccDefaultPdf(false));
        const PageObjects page = scan(iccDefault);
        CHECK(page.cmykAdmission.colourRestriction.empty());
        CHECK(page.cmykReplacementSampleSafe);
        InkSelectionInspection found;
        PropertyContext iccContext{1, 0, 1, 0, 0};
        CHECK(inspectInkComponents(page, iccContext, {iccContext, {0}}, {}, false, &found));
        const auto sample = replacementSample(found.fill);
        CHECK(sample.has_value() && near((*sample)[0], .5f));
        const auto edit = makeCmykReplacement(*sample, {0.f, .75f, .25f, .1f}, .005f);
        CHECK(edit.has_value());
        const auto iccOut = file("defaultcmyk-icc-out.pdf");
        ReplaceStats iccStats;
        std::string iccError;
        CHECK(replaceColorsInFile(iccDefault, iccOut, {*edit}, -1, &iccStats, &iccError));
        CHECK(iccStats.colorsReplaced == 1);
        CHECK(resourceAt(iccOut, "ColorSpace/DefaultCMYK") == "<array>");
        const PageObjects edited = scan(iccOut);
        CHECK(!edited.objects.empty() && near(edited.objects[0].fill.comps[1], .75f));

        const auto mixedIcc = file("defaultcmyk-icc-named.pdf");
        write(mixedIcc, iccDefaultPdf(true));
        const PageObjects ambiguous = scan(mixedIcc);
        CHECK(ambiguous.cmykAdmission.colourRestriction.find("cannot be told apart") != std::string::npos);
        CHECK(ambiguous.cmykAdmission.overprintRestriction.empty());
    }
#endif

    // 3. Type 3 glyphs remain unavailable as colour/overprint samples.
    const auto t3 = file("type3.pdf");
    write(t3, type3Pdf());
    PageObjects type3Page = scan(t3);
    bool sawType3 = false;
    for (const auto& object : type3Page.objects) {
        if (object.type3Font) sawType3 = true;
    }
    CHECK(sawType3);
    PropertyContext context{1, 0, 1, 0, 0};
    InkSelectionInspection inspection;
    CHECK(inspectInkComponents(type3Page, context, {context, {0}}, {}, false, &inspection));
    CHECK(inspection.fill.explanation.find("Type 3") != std::string::npos);

    // 4. Apply-time: the production-style page saves and verifies; the preserved
    // resource dictionary keeps the output eligible and the colour changed.
    const auto out = file("production-style-out.pdf");
    const auto rule = makeCmykReplacement({.5f, 0.f, 0.f, 0.f}, {0.f, .75f, .25f, .1f}, .005f);
    CHECK(rule.has_value());
    ReplaceStats stats;
    std::string error;
    CHECK(replaceColorsInFile(rich, out, {*rule}, -1, &stats, &error));
    CHECK(stats.colorsReplaced >= 1);
    PageObjects after = scan(out);
    CHECK(after.cmykAdmission.colourRestriction.empty());
    CHECK(!hasDeviceCmykFill(after));
#if PDFFIX_HAVE_MUPDF
    // The saved page keeps every resource category it had: unused colour spaces,
    // Type 3 font, Form XObject and soft-mask group are not dropped by the rewrite.
    CHECK(resourceAt(out, "ColorSpace/Lab") == "<array>");
    CHECK(resourceAt(out, "ColorSpace/Idx") == "<array>");
    CHECK(resourceAt(out, "ColorSpace/DefaultRGB") == "/DeviceRGB");
    CHECK(resourceAt(out, "ColorSpace/DefaultGray") == "/DeviceGray");
    CHECK(resourceAt(out, "Font/T3") == "<dict>");
    CHECK(resourceAt(out, "XObject/Fm") == "<dict>");
    CHECK(resourceAt(out, "ExtGState/GS/SMask") == "<dict>");
#endif

    // 5. DefaultCMYK equal to DeviceCMYK is not a substitution: editing stays
    // admitted and the resource survives the save. A substituting DefaultCMYK is
    // refused at apply time for colour changes, while overprint-only proceeds.
    const auto deviceDefault = file("defaultcmyk-device.pdf");
    {
        tt::MiniPdf pdf;
        pdf.page("0.5 0 0 0 k 10 10 50 50 re f\n",
                 "/ColorSpace << /DefaultCMYK /DeviceCMYK >>");
        write(deviceDefault, pdf.build());
    }
    PageObjects deviceAdmitted = scan(deviceDefault);
    CHECK(deviceAdmitted.cmykAdmission.colourRestriction.empty());
    CHECK(hasDeviceCmykFill(deviceAdmitted));
    const auto deviceOut = file("defaultcmyk-device-out.pdf");
    CHECK(replaceColorsInFile(deviceDefault, deviceOut, {*rule}, -1, &stats, &error));
    PageObjects deviceAfter = scan(deviceOut);
    CHECK(deviceAfter.cmykAdmission.colourRestriction.empty());
    CHECK(!hasDeviceCmykFill(deviceAfter));
#if PDFFIX_HAVE_MUPDF
    CHECK(resourceAt(deviceOut, "ColorSpace/DefaultCMYK") == "/DeviceCMYK");
    // Mutation control: removing the resource from the saved file must be detected.
    const auto mutated = file("defaultcmyk-device-mutated.pdf");
    fs::copy_file(fs::u8path(deviceOut), fs::u8path(mutated));
    CHECK(resourceAt(mutated, "ColorSpace/DefaultCMYK") == "/DeviceCMYK");
    mutateDropDefaultCmyk(mutated);
    CHECK(resourceAt(mutated, "ColorSpace/DefaultCMYK") == "<missing>");
#endif

    const auto refusedOut = file("defaultcmyk-refused.pdf");
    CHECK(!replaceColorsInFile(defaultCmyk, refusedOut, {*rule}, -1, &stats, &error));
    CHECK(error.find("DefaultCMYK") != std::string::npos);
    CHECK(!fs::exists(fs::u8path(refusedOut)));

    const auto overprintDefault = file("defaultcmyk-overprint.pdf");
    {
        tt::MiniPdf pdf;
        pdf.page("0.5 0 0 0 k 10 10 20 20 re f\n",
                 "/ColorSpace << /DefaultCMYK /DeviceRGB >>");
        write(overprintDefault, pdf.build());
    }
    PageObjects overprintAdmitted = scan(overprintDefault);
    CHECK(!overprintAdmitted.cmykAdmission.colourRestriction.empty());
    CHECK(overprintAdmitted.cmykAdmission.overprintRestriction.empty());
    auto overprintRule = makeIntegratedCmykRule(
        {.5f, 0.f, 0.f, 0.f}, std::nullopt, .005f,
        ReplaceRule::OverprintChange::Enable, ReplaceRule::OverprintChange::Preserve,
        ReplaceRule::OpmChange::One, ReplaceRule::ChannelScope::FillOnly, &error);
    CHECK(overprintRule.has_value() && !overprintRule->changeColor);
    const auto overprintOut = file("defaultcmyk-overprint-out.pdf");
    CHECK(replaceColorsInFile(overprintDefault, overprintOut, {*overprintRule}, -1, &stats, &error));
    PageObjects overprintAfter = scan(overprintOut);
    bool sawOverprint = false;
    for (const auto& object : overprintAfter.objects) {
        if (object.kind == ObjKind::Path && object.fill.present && object.fillOverprint) sawOverprint = true;
    }
    CHECK(sawOverprint);
#if PDFFIX_HAVE_MUPDF
    // Overprint-only editing of the substituting-DefaultCMYK page leaves both the
    // DefaultCMYK resource and the DeviceCMYK operand untouched.
    CHECK(resourceAt(overprintOut, "ColorSpace/DefaultCMYK") == "/DeviceRGB");
#endif
    CHECK(hasDeviceCmykFill(overprintAfter));

    fs::remove_all(folder);
    std::puts("OE-5B eligibility: all passed");
    return 0;
}
