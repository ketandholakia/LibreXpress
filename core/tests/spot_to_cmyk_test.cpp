// A spot ink given CMYK values: scaled tints, nested artwork, what stays in the spot, and refusals.
#include "ColorReplace.h"
#include "Fixups.h"
#include "SpotInkUse.h"
#include "export_tiff_test_support.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
using namespace pdffix;
namespace fs = std::filesystem;

std::string ref(int object) { return std::to_string(object) + " 0 R"; }

struct Folder {
    fs::path path = fs::temp_directory_path() / ("spot_to_cmyk_test_" + std::to_string(std::rand()));
    Folder() { fs::remove_all(path); CHECK(fs::create_directory(path)); }
    ~Folder() { std::error_code ignored; fs::remove_all(path, ignored); }
    std::string file(const std::string& name) const { return (path / name).u8string(); }
};

void write(const std::string& path, const std::string& pdf) {
    std::ofstream out(fs::u8path(path), std::ios::binary);
    out << pdf;
    CHECK(out.good());
}

ReplaceRule goldRule(float c, float m, float y, float k, const std::string& ink = "Gold") {
    ReplaceRule rule;
    rule.mode = ReplaceRule::Mode::SetCmyk;
    rule.anyTint = true;
    rule.source.present = true;
    rule.source.kind = ColorSpaceKind::Separation;
    rule.source.colorants = {ink};
    rule.source.comps = {1.f};
    const float cmyk[4] = {c, m, y, k};
    std::copy(cmyk, cmyk + 4, rule.cmyk);
    return rule;
}

ReplaceRule convertRule(bool everySpot) {
    ReplaceRule rule = goldRule(0, 0, 0, 0);
    rule.mode = ReplaceRule::Mode::ConvertToCmyk;
    if (everySpot) {
        rule.anySpot = true;
        rule.anyTint = false;
        rule.source = {};
    }
    return rule;
}

PageObjects scan(const std::string& path, int page) {
    PdfSeparationEngine engine;
    PageObjects objects;
    std::string error;
    CHECK(engine.loadDocument(path, &error) && engine.scanObjects(page, &objects, &error));
    return objects;
}

bool cmyk(const ObjColor& color, float c, float m, float y, float k) {
    const float expected[4] = {c, m, y, k};
    if (color.kind != ColorSpaceKind::Cmyk || color.comps.size() != 4) return false;
    for (size_t i = 0; i < 4; ++i)
        if (std::fabs(color.comps[i] - expected[i]) > 1e-3f) return false;
    return true;
}

bool spot(const ObjColor& color, const std::string& ink, float tint) {
    return color.kind == ColorSpaceKind::Separation && color.colorants == std::vector<std::string>{ink} &&
           std::fabs(color.comps[0] - tint) < 1e-3f;
}

/** The tint transform most design programs do not use, and the spot tint editor refuses. */
std::string calculatorSpace(tt::MiniPdf& pdf) {
    const int function = pdf.stream("/FunctionType 4 /Domain [0 1] /Range [0 1 0 1 0 1 0 1]",
                                    "{ dup .2 mul exch dup .4 mul exch .8 mul 0 }");
    return "[/Separation /Gold /DeviceCMYK " + ref(function) + "]";
}

void complexArtwork(const Folder& folder) {
    tt::MiniPdf pdf;
    const auto gold = calculatorSpace(pdf);
    const auto spaces = "/ColorSpace << /G " + gold + " /O " + tt::sepCs("Other", "0 0 1 0") + " >>";
    const auto inner = ref(pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 50 50] /Resources << " + spaces + " >>",
                                      "/G cs .4 scn 0 0 10 10 re f /O cs 1 scn 20 0 10 10 re f"));
    const auto shared = ref(pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 50 50] /Resources << " + spaces +
                                       " /XObject << /In " + inner + " >> >>",
                                       "/G CS .5 SCN 2 w 5 30 m 40 30 l S /In Do"));
    const auto tile = ref(pdf.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 10 10] "
                                     "/XStep 10 /YStep 10 /Resources << " + spaces + " >>",
                                     "/G cs .5 scn 0 0 5 5 re f"));
    const auto image = ref(pdf.stream("/Type /XObject /Subtype /Image /Width 1 /Height 1 /BitsPerComponent 8 "
                                      "/ColorSpace /DeviceCMYK", std::string("\x10\x20\x30\x40", 4)));
    const auto layer = ref(pdf.add("<< /Type /OCG /Name (Artwork) >>"));
    pdf.rootExtra = "/OCProperties << /OCGs [" + layer + "] /D << /Order [" + layer + "] /ON [" + layer + "] >> >>";
    const auto resources = spaces + " /XObject << /Sh " + shared + " /Im " + image + " >> /Pattern << /T " + tile +
        " >> /Properties << /L " + layer + " >> /ExtGState << /Op << /OP true /op true /OPM 1 >> >>"
        " /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
    pdf.page("0 1 0 0 k 0 0 20 20 re f\n"
             "/OC /L BDC /G cs 1 scn 30 0 20 20 re f EMC\n"
             "/Op gs .25 scn 60 0 20 20 re f\n"
             "/G cs 90 0 20 20 re f\n"  // no tint set: the initial tint is 100%
             "/O cs .5 scn 120 0 20 20 re f\n"
             "BT /F 12 Tf /G cs .5 scn 20 60 Td (Gold) Tj ET\n"
             "q 1 0 0 1 20 100 cm /Sh Do Q\n"
             "q 20 0 0 20 150 100 cm /Im Do Q\n"
             "/Pattern cs /T scn 100 150 40 40 re f", resources);
    pdf.page("q 1 0 0 1 20 100 cm /Sh Do Q", resources);
    const auto source = folder.file("complex.pdf");
    const auto result = folder.file("complex-out.pdf");
    write(source, pdf.build());

    std::string error;
    CHECK(!inspectSpotTintEligibility(source).eligible());  // the tint editor cannot take this PDF
    SpotInkReport report;
    CHECK(inspectSpotInks(source, &report, &error) && !report.substitutesDeviceCmyk);
    CHECK(report.inks.size() == 2 && report.inks.count("Gold") && report.inks.count("Other"));
    const auto& use = report.inks["Gold"];
    CHECK(use.hasSolidCmyk && !use.outsideReplacement());
    CHECK(std::fabs(use.solidCmyk[0] - .2f) < 1e-3f && std::fabs(use.solidCmyk[1] - .4f) < 1e-3f &&
          std::fabs(use.solidCmyk[2] - .8f) < 1e-3f && use.solidCmyk[3] < 1e-3f);

    const auto before = scan(source, 0);
    ReplaceStats stats;
    if (!replaceColorsInFile(source, result, {goldRule(0, .4f, 1, .2f)}, -1, &stats, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        CHECK(false);
    }
    CHECK(stats.pagesProcessed == 2 && stats.spotsLeft.empty() && stats.unreadableColors == 0);
    const auto after = scan(result, 0);
    CHECK(after.objects.size() == before.objects.size() && after.patternArtwork.size() == before.patternArtwork.size());
    int full = 0, half = 0, quarter = 0, nested = 0, other = 0, process = 0;
    const auto count = [&](const ObjColor& color) {
        CHECK(!color.present || !(color.kind == ColorSpaceKind::Separation && color.colorants[0] == "Gold"));
        full += cmyk(color, 0, .4f, 1, .2f);
        half += cmyk(color, 0, .2f, .5f, .1f);
        quarter += cmyk(color, 0, .1f, .25f, .05f);
        nested += cmyk(color, 0, .16f, .4f, .08f);
        process += cmyk(color, 0, 1, 0, 0);
        other += spot(color, "Other", .5f) || spot(color, "Other", 1);
    };
    for (const auto& object : after.objects) { count(object.fill); count(object.stroke); }
    CHECK(full == 2 && half == 2 && quarter == 1 && nested == 1 && other == 2 && process == 1);
    CHECK(!after.patternArtwork.empty() && cmyk(after.patternArtwork[0].fill, 0, .2f, .5f, .1f));
    CHECK(after.objects[2].fillOverprint && after.objects[2].opm == 1);
    // The second page shows the same shared artwork, changed once.
    const auto second = scan(result, 1);
    CHECK(second.objects.size() == 3 && cmyk(second.objects[0].stroke, 0, .2f, .5f, .1f));

    CHECK(inspectSpotInks(result, &report, &error) && report.inks.size() == 1 && report.inks.count("Other"));
    const auto bytes = tt::readFile(result);
    CHECK(std::string(bytes.begin(), bytes.end()).find("/OCG") != std::string::npos);  // the layer is still there

    // Convert to CMYK on the same artwork: the PDF's own equivalent, for one spot or for all of them.
    for (const bool every : {false, true}) {
        const auto converted = folder.file(every ? "all-converted.pdf" : "one-converted.pdf");
        CHECK(replaceColorsInFile(source, converted, {convertRule(every)}, -1, nullptr, &error));
        const auto objects = scan(converted, 0).objects;
        CHECK(objects.size() == before.objects.size() && cmyk(objects[1].fill, .2f, .4f, .8f, 0));
        int others = 0;
        for (const auto& object : objects) others += spot(object.fill, "Other", .5f) || spot(object.fill, "Other", 1);
        CHECK(others == (every ? 0 : 2));
        CHECK(inspectSpotInks(converted, &report, &error) && report.inks.size() == (every ? 0u : 1u));
    }

    // Saving goes through the same checks and publishes one file.
    const auto ops = pexport::makeWinFileOps();
    pexport::FileStat stamp;
    CHECK(ops->stat(source, &stamp).ok);
    const auto saved = folder.file("complex-saved.pdf");
    CHECK(saveVerifiedReplacement(source, saved, stamp, 2, {goldRule(0, .4f, 1, .2f)}, {}, ops, &stats, &error));
    CHECK(stats.colorsReplaced > 0 && scan(saved, 0).objects.size() == before.objects.size());
}

void usesThatStay(const Folder& folder) {
    tt::MiniPdf pdf;
    const auto gold = calculatorSpace(pdf);
    const auto ramp = ref(pdf.add("<< /FunctionType 2 /Domain [0 1] /C0 [0] /C1 [1] /N 1 >>"));
    const auto image = ref(pdf.stream("/Type /XObject /Subtype /Image /Width 1 /Height 1 /BitsPerComponent 8 "
                                      "/ColorSpace " + gold, std::string("\x80", 1)));
    const auto mix = ref(pdf.stream("/FunctionType 4 /Domain [0 1 0 1] /Range [0 1 0 1 0 1 0 1]", "{ 0 0 }"));
    const auto look = ref(pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 20 20] /Resources << /ColorSpace << /N " +
                                     tt::sepCs("Note", "1 0 0 0") + " >> >>", "/N cs 1 scn 0 0 20 20 re f"));
    pdf.page("/G cs 1 scn 0 0 20 20 re f\n"
             "q 30 0 20 20 re W n /Ax sh Q\n"
             "q 20 0 0 20 60 0 cm /Im Do Q\n"
             "/Mix cs .5 .5 scn 90 0 20 20 re f",
             "/ColorSpace << /G " + gold + " /Mix [/DeviceN [/Gold /Black] /DeviceCMYK " + mix + "] >> /Shading << /Ax "
             "<< /ShadingType 2 /ColorSpace " + gold + " /Coords [30 0 50 0] /Function " + ramp + " >> >> "
             "/XObject << /Im " + image + " >>",
             "/MediaBox [0 0 200 200]",
             "/Annots [<< /Type /Annot /Subtype /Stamp /Rect [150 150 170 170] /F 4 /AP << /N " + look + " >> >>]");
    const auto source = folder.file("stay.pdf");
    const auto result = folder.file("stay-out.pdf");
    write(source, pdf.build());
    std::string error;
    SpotInkReport report;
    CHECK(inspectSpotInks(source, &report, &error));
    const auto& use = report.inks["Gold"];
    CHECK(use.gradients && use.images && use.mixedInks && !use.annotations);
    CHECK(report.inks["Note"].annotations && !report.inks["Note"].images);
    CHECK(describeUsesOutsideReplacement(use) == "gradients, images, colours mixed with other inks");
    ReplaceStats stats;
    if (!replaceColorsInFile(source, result, {goldRule(1, 0, 0, 0)}, -1, &stats, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        CHECK(false);
    }
    CHECK(cmyk(scan(result, 0).objects[0].fill, 1, 0, 0, 0));
    CHECK(stats.unreadableColors == 0 && stats.spotsLeft.size() == 1);
    CHECK(stats.spotsLeft[0] == "Gold (gradients, images, colours mixed with other inks)");
    // An ink only an annotation uses: nothing changes, and the result says why.
    CHECK(replaceColorsInFile(source, folder.file("note-out.pdf"), {goldRule(1, 0, 0, 0, "Note")}, -1, &stats, &error));
    CHECK(stats.colorsReplaced == 0 && stats.spotsLeft == std::vector<std::string>{"Note (annotations)"});
}

void refusals(const Folder& folder) {
    std::string error;
    // Nested artwork that paints with the colour of the page around it.
    {
        tt::MiniPdf pdf;
        const auto gold = calculatorSpace(pdf);
        const auto form = ref(pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 50 50] /Resources << >>",
                                         "0 0 20 20 re f"));
        pdf.page("/G cs 1 scn /Fm Do", "/ColorSpace << /G " + gold + " >> /XObject << /Fm " + form + " >>");
        write(folder.file("inherit.pdf"), pdf.build());
    }
    const auto result = folder.file("refused.pdf");
    CHECK(!replaceColorsInFile(folder.file("inherit.pdf"), result, {goldRule(1, 0, 0, 0)}, -1, nullptr, &error));
    CHECK(error.find("page 1") != std::string::npos && !fs::exists(fs::u8path(result)));
    // Convert to CMYK used to turn that artwork black without a word.
    for (const bool every : {false, true}) {
        error.clear();
        CHECK(!replaceColorsInFile(folder.file("inherit.pdf"), result, {convertRule(every)}, -1, nullptr, &error));
        CHECK(error.find("page 1") != std::string::npos && !fs::exists(fs::u8path(result)));
    }
    // CMYK values that mean something else.
    {
        tt::MiniPdf pdf;
        pdf.page("/G cs 1 scn 0 0 20 20 re f", "/ColorSpace << /DefaultCMYK /DeviceRGB /G " +
                 tt::sepCs("Gold", "0 .4 1 0") + " >>");
        write(folder.file("default.pdf"), pdf.build());
    }
    CHECK(!replaceColorsInFile(folder.file("default.pdf"), result, {goldRule(1, 0, 0, 0)}, -1, nullptr, &error));
    CHECK(error.find("DefaultCMYK") != std::string::npos && !fs::exists(fs::u8path(result)));
    // Rules that make no sense.
    for (const char* ink : {"", "All", "None"})
        CHECK(!replaceColorsInFile(folder.file("inherit.pdf"), result, {goldRule(1, 0, 0, 0, ink)}, -1, nullptr, &error));
    CHECK(!replaceColorsInFile(folder.file("inherit.pdf"), result, {goldRule(1.5f, 0, 0, 0)}, -1, nullptr, &error));
    CHECK(!replaceColorsInFile(folder.file("inherit.pdf"), result, {goldRule(NAN, 0, 0, 0)}, -1, nullptr, &error));
    CancellationSource cancel;
    cancel.requestCancel();
    CHECK(!replaceColorsInFile(folder.file("inherit.pdf"), result, {goldRule(1, 0, 0, 0)}, -1, nullptr, &error,
                               cancel.token()));
    CHECK(!fs::exists(fs::u8path(result)));
    SpotInkReport report;
    CHECK(!inspectSpotInks(folder.file("missing.pdf"), &report, &error) && !error.empty());
}

void descriptions() {
    CHECK(describeRule(goldRule(0, .4f, 1, .2f)) == "Spot \"Gold\" (any tint)  ->  CMYK 0/40/100/20 at 100% tint");
    PreflightProfile profile;
    profile.dielineSpotNames = {"CutContour"};
    CHECK(isDielineSpot("Cut Contour", profile) && !isDielineSpot("Gold", profile));
}
}  // namespace

int main() {
    const Folder folder;
    descriptions();
    complexArtwork(folder);
    usesThatStay(folder);
    refusals(folder);
    std::printf("spot_to_cmyk_test: all passed\n");
    return 0;
}
