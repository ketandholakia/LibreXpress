// Merging one ink into another: acceptance tests IM-01 to IM-21 of docs/prepress/INK_MERGE_SPEC.md.
// Fixtures: testdata/generate_ink_merge.py. Built a second and third time with a wrong formula in InkMerge.cpp
// (INK_MERGE_MUTANT); those builds run the table of section 5.3 only and pass when it fails.
#include "InkMerge.h"
#include "ObjectModel.h"
#include "SpotInkUse.h"
#include "export_tiff_test_support.h"

extern "C" {
#include <mupdf/pdf.h>
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>

#ifndef PDFFIX_TESTDATA_DIR
#error "PDFFIX_TESTDATA_DIR must name the testdata folder"
#endif

namespace {
using namespace pdffix;
namespace fs = std::filesystem;

int failures = 0;
#define CHECK(x) do { if (!(x)) { ++failures; std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); } } while (0)
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

const std::string kRed = "Brand Red", kPms = "PANTONE 485 C", kBlue = "Brand Blue", kGold = "Gold";
using Names = std::vector<std::string>;
using Tints = std::vector<float>;

std::string testdata(const std::string& name) { return std::string(PDFFIX_TESTDATA_DIR) + "/" + name; }
std::string fixture(const std::string& name) { return testdata("ink_merge/" + name + ".pdf"); }

struct Folder {
    fs::path path;
    Folder() {
        path = fs::temp_directory_path() / ("ink_merge_test_" + std::to_string(pexport::currentProcessId()));
        fs::remove_all(path);
        REQUIRE(fs::create_directory(path));
    }
    ~Folder() { std::error_code ignored; fs::remove_all(path, ignored); }
    std::string file(const std::string& name) const { return (path / name).u8string(); }
    size_t entries() const {
        return static_cast<size_t>(std::distance(fs::directory_iterator(path), fs::directory_iterator{}));
    }
};
const Folder& folder() { static const Folder shared; return shared; }

InkMergeRequest request(std::map<std::string, std::string> inks = {{kRed, kPms}}) { return {std::move(inks)}; }

std::string text(const std::vector<std::string>& lines) {
    std::string out;
    for (const auto& line : lines) out += line + "\n";
    return out;
}

/** Merges and returns the path of the result. The preview must agree. */
std::string merged(const std::string& input, const InkMergeRequest& what = request(), InkMergeReport* report = nullptr) {
    static int number = 0;
    const auto output = folder().file("merged_" + std::to_string(++number) + ".pdf");
    InkMergeReport preview, applied;
    std::string error;
    if (!previewInkMerge(input, what, &preview, &error) || !preview.blockers.empty()) {
        std::fprintf(stderr, "%s: preview: %s %s\n", input.c_str(), error.c_str(), text(preview.blockers).c_str());
        std::exit(1);
    }
    PdfPublishResult result;
    if (!applyInkMerge(input, output, what, {}, pexport::makeWinFileOps(), nullptr, &applied, &result, &error)) {
        std::fprintf(stderr, "%s: apply: %s\n", input.c_str(), error.c_str());
        std::exit(1);
    }
    CHECK(result.committed && result.status == PdfPublishStatus::Published && error.empty());
    CHECK(preview.plainColours == applied.plainColours && preview.mixedColours == applied.mixedColours &&
          preview.combined == applied.combined);
    if (report) *report = applied;
    return output;
}

/** The refusal text. The apply step must refuse as well and leave no file. */
std::string refused(const std::string& input, const InkMergeRequest& what = request()) {
    const auto before = tt::readFile(input);
    const size_t entries = folder().entries();
    InkMergeReport report;
    std::string error;
    CHECK(previewInkMerge(input, what, &report, &error));
    if (report.blockers.empty()) {
        ++failures;
        std::fprintf(stderr, "%s was not refused\n", input.c_str());
    }
    PdfPublishResult result;
    CHECK(!applyInkMerge(input, folder().file("refused.pdf"), what, {}, pexport::makeWinFileOps(), nullptr, nullptr,
                         &result, &error));
    CHECK(!result.committed && !error.empty() && folder().entries() == entries && tt::readFile(input) == before);
    return text(report.blockers);
}
bool contains(const std::string& all, const std::string& part) {
    if (all.find(part) != std::string::npos) return true;
    std::fprintf(stderr, "expected \"%s\" in: %s\n", part.c_str(), all.c_str());
    return false;
}

std::vector<PageObject> objects(const std::string& path, int page = 0) {
    PdfSeparationEngine engine;
    PageObjects found;
    std::string error;
    REQUIRE(engine.loadDocument(path, &error) && engine.scanObjects(page, &found, &error) && !found.truncated);
    return found.objects;
}
bool colour(const ObjColor& actual, const Names& inks, const Tints& tints) {
    const auto kind = inks.size() == 1 ? ColorSpaceKind::Separation : ColorSpaceKind::DeviceN;
    bool same = actual.present && actual.kind == kind && actual.colorants == inks && actual.comps.size() == tints.size();
    for (size_t i = 0; same && i < tints.size(); ++i) same = std::fabs(actual.comps[i] - tints[i]) < 1e-4f;
    if (!same) {
        std::fprintf(stderr, "colour is");
        for (const auto& ink : actual.colorants) std::fprintf(stderr, " \"%s\"", ink.c_str());
        for (const float tint : actual.comps) std::fprintf(stderr, " %.4f", tint);
        std::fprintf(stderr, "\n");
    }
    return same;
}

/** Plates of a page, read with the renderer the application shows, which is not the one the merge checks with. */
struct Plates {
    PageSeparation page;
    explicit Plates(const std::string& path, int index = 0) {
        PdfSeparationEngine engine;
        std::string error;
        REQUIRE(engine.loadDocument(path, &error) &&
                engine.extractPage(index, 800, &page, &error, false, RenderUsage::Print));
    }
    bool has(const std::string& ink) const {
        return std::any_of(page.planes.begin(), page.planes.end(), [&](const InkPlane& p) { return p.name == ink; });
    }
    /** 0 to 255 at a point given in PDF units on a 200 pt page, or -1 without such a plate. */
    int at(const std::string& ink, double x, double y) const {
        for (const auto& plane : page.planes)
            if (plane.name == ink)
                return plane.pixels[static_cast<size_t>((200 - y) * 4) * static_cast<size_t>(page.widthPx) +
                                    static_cast<size_t>(x * 4)];
        return -1;
    }
    bool prints(const std::string& ink, double x, double y, double tint) const {
        const int level = at(ink, x, y);
        if (level >= 0 && std::fabs(level - tint * 255) <= 2) return true;
        std::fprintf(stderr, "%s at %g, %g prints %d, expected %.1f\n", ink.c_str(), x, y, level, tint * 255);
        return false;
    }
};

/** The preview CMYK of a colour space in the page's resources. */
std::array<float, 4> previewColour(const std::string& path, const char* space, const Tints& tints) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    REQUIRE(ctx);
    std::array<float, 4> out{-1, -1, -1, -1};
    pdf_document* doc = nullptr;
    fz_colorspace* cs = nullptr;
    fz_var(doc); fz_var(cs);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path.c_str());
        pdf_obj* page = pdf_lookup_page_obj(ctx, doc, 0);
        cs = pdf_load_colorspace(ctx, pdf_dict_gets(ctx, pdf_dict_getp(ctx, page, "Resources/ColorSpace"), space));
        fz_convert_color(ctx, cs, tints.data(), fz_device_cmyk(ctx), out.data(), nullptr, fz_default_color_params);
    }
    fz_always(ctx) {
        fz_drop_colorspace(ctx, cs);
        pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) { fz_report_error(ctx); }
    fz_drop_context(ctx);
    return out;
}
bool near(const std::array<float, 4>& actual, const std::array<double, 4>& expected) {
    for (size_t i = 0; i < 4; ++i)
        if (std::fabs(actual[i] - expected[i]) > 0.012) {
            std::fprintf(stderr, "preview colour %.3f %.3f %.3f %.3f\n", actual[0], actual[1], actual[2], actual[3]);
            return false;
        }
    return true;
}

/** Every string the uncompressed objects of a file contain, to search for an ink name. */
bool mentions(const std::string& path, const std::string& written) {
    const auto bytes = tt::readFile(path);
    return std::string(bytes.begin(), bytes.end()).find(written) != std::string::npos;
}

// ---- IM-14, also run by the mutants ------------------------------------------------------------------------------

struct Row { float source, second, target, result; };  // second < 0: only one source
const Row kTable[] = {{.4f, -1, 0, .4f}, {.25f, -1, .25f, .4375f}, {.5f, -1, .3f, .65f},
                      {.8f, -1, .6f, .92f}, {1, -1, .2f, 1}, {.5f, .5f, .5f, .875f}};

int wrongTableRows() {
    const auto output = merged(fixture("mix_table"), request({{kRed, kPms}, {kGold, kPms}}));
    const auto found = objects(output);
    const Plates plates(output);
    REQUIRE(found.size() == 12);
    int wrong = 0;
    for (size_t row = 0; row < 6; ++row) {
        const float result = kTable[row].result;
        const double y = 20.0 + 30.0 * static_cast<double>(row);
        const bool mixed = colour(found[row * 2].fill, {kPms, kBlue}, {result, .25f}) &&
                           plates.prints(kPms, 20, y, result) && plates.prints(kBlue, 20, y, .25);
        const bool plain = colour(found[row * 2 + 1].fill, {kPms}, {result}) && plates.prints(kPms, 60, y, result);
        wrong += !(mixed && plain);
    }
    return wrong;
}

#ifndef INK_MERGE_MUTANT

// ---- stage 1 -----------------------------------------------------------------------------------------------------

void im01_plain() {
    InkMergeReport report;
    const auto output = merged(fixture("plain"), request(), &report);
    CHECK(report.plainColours == 3 && report.mixedColours == 0 && report.combined == 0 && report.warnings.empty());
    const auto found = objects(output);
    REQUIRE(found.size() == 6);
    CHECK(colour(found[0].fill, {kPms}, {0}) && colour(found[1].fill, {kPms}, {.4f}) && colour(found[2].fill, {kPms}, {1}));
    CHECK(colour(found[3].fill, {kPms}, {.6f}) && colour(found[4].fill, {kBlue}, {.3f}));
    const Plates plates(output);
    CHECK(!plates.has(kRed) && !mentions(output, "Brand#20Red"));
    CHECK(plates.at(kPms, 20, 20) == 0 && plates.prints(kPms, 50, 20, .4) && plates.at(kPms, 80, 20) == 255 &&
          plates.prints(kPms, 110, 20, .6) && plates.prints(kBlue, 140, 20, .3));
    // The moved artwork looks like the target ink now.
    CHECK(near(previewColour(output, "R", {1}), {0, 1, .9, 0}));
}

void im02_artwork() {
    InkMergeReport report;
    const auto output = merged(fixture("artwork"), request(), &report);
    CHECK(report.plainColours == 11);  // seven on page 1, one on page 2 and one in each Form
    for (int page = 0; page < 3; ++page) {
        const auto before = objects(fixture("artwork"), page), after = objects(output, page);
        REQUIRE(before.size() == after.size() && !after.empty());
        int moved = 0;
        for (size_t i = 0; i < after.size(); ++i)
            for (const auto& [was, now] : {std::make_pair(&before[i].fill, &after[i].fill),
                                           std::make_pair(&before[i].stroke, &after[i].stroke)}) {
                if (!was->present) continue;
                const bool red = was->colorants == Names{kRed};
                moved += red;
                CHECK(now->colorants == (red ? Names{kPms} : was->colorants) && now->comps == was->comps);
            }
        CHECK(moved == (page == 0 ? 10 : page == 1 ? 2 : 0));
        CHECK(!Plates(output, page).has(kRed));
    }
    const auto after = objects(output, 0);
    CHECK(after[5].fillOverprint && after[5].opm == 1 && std::fabs(after[7].alpha - .5f) < .01f);
    CHECK(!mentions(output, "Brand#20Red") && mentions(output, "/Rotate 90"));
}

void im03_case() {
    const auto output = merged(fixture("case"));
    const auto found = objects(output);
    REQUIRE(found.size() == 3);
    CHECK(colour(found[0].fill, {kPms}, {.5f}) && colour(found[1].fill, {"brand red"}, {.5f}));
    CHECK(contains(refused(fixture("case"), request({{"BRAND RED", kPms}})), "\"BRAND RED\" is not a spot ink"));
}

void im04_requests() {
    const auto file = fixture("mix_table");
    CHECK(contains(refused(file, request({{kRed, kPms}, {kPms, kBlue}})), "both removed and used as a target"));
    CHECK(contains(refused(file, request({{kRed, kRed}})), "into itself"));
    CHECK(contains(refused(file, request({{"Missing", kPms}})), "\"Missing\" is not a spot ink"));
    CHECK(contains(refused(file, request({{kRed, "Missing"}})), "\"Missing\" is not a spot ink"));
    refused(file, request({}));
    refused(file, request({{"", kPms}}));
}

void im05_special() {
    const auto file = fixture("special_names");
    for (const char* special : {"Cyan", "Magenta", "Yellow", "Black", "All", "None"}) {
        CHECK(!isMergeableInk(special));
        CHECK(contains(refused(file, request({{special, kPms}})), "cannot be merged"));
        CHECK(contains(refused(file, request({{kRed, special}})), "cannot be merged"));
    }
    merged(file);  // their presence is no obstacle: a solid /All mark is solid on the target plate before and after
    // A tinted /All mark prints on both plates, so on the merged plate rule 3 of section 7 expects more ink than it has.
    CHECK(contains(refused(fixture("tinted_registration")), "overlaps PANTONE 485 C here"));
}

void im06_definitions() {
    CHECK(contains(refused(fixture("two_definitions")), "\"Brand Red\" has two different colour definitions"));
    // As the target it is just as unclear which definition to use.
    CHECK(contains(refused(fixture("two_definitions"), request({{kPms, kRed}})), "two different colour definitions"));
    // Different definitions of two different inks are normal, and equal definitions in several objects are one.
}

void im07_im08_overlaps() {
    for (const char* file : {"overlap_apart", "overlap_knockout", "overlap_multiply", "overlap_solid_overprint"})
        merged(fixture(file));
    const Plates multiplied(merged(fixture("overlap_multiply")));
    CHECK(multiplied.prints(kPms, 80, 80, .65) && multiplied.prints(kPms, 30, 80, .5) &&
          multiplied.prints(kPms, 80, 40, .3));

    const auto reason = refused(fixture("overlap_half_overprint"));
    CHECK(contains(reason, "Brand Red overlaps PANTONE 485 C here. Merging them would change the printed result."));
    // The overlap starts 60 pt from the left and, on a 200 pt page, 100 pt from the top.
    double left = 0, top = 0;
    CHECK(std::sscanf(reason.c_str(), "Page 1, %lf mm from the left and %lf mm from the top", &left, &top) == 2);
    CHECK(std::fabs(left - 60 * 25.4 / 72) < .2 && std::fabs(top - 100 * 25.4 / 72) < .2);
    CHECK(contains(refused(fixture("overlap_opacity")), "overlaps PANTONE 485 C here"));
}

void im09_shared_edge() {
    const Plates plates(merged(fixture("shared_edge")));
    CHECK(plates.prints(kPms, 40, 50, .5) && plates.prints(kPms, 130, 50, .3) && plates.at(kPms, 140, 165) == 255);
}

void im10_unsupported() {
    const std::pair<const char*, const char*> kinds[] = {
        {"gradient", "in a gradient"}, {"gradient_pattern", "in a gradient"}, {"image", "in an image"},
        {"pattern", "in a tiling pattern"}, {"type3", "in a Type 3 font"}, {"soft_mask", "in a soft mask"},
        {"annotation", "in an annotation"}};
    for (const auto& [kind, words] : kinds) {
        const auto reason = refused(fixture(std::string("source_in_") + kind));
        CHECK(contains(reason, std::string("\"Brand Red\" is used ") + words + " on page 2"));
        // The same artwork in an ink that stays does not block the merge.
        if (std::string(kind) != "soft_mask") merged(fixture(std::string("other_in_") + kind));
    }
    const auto indexed = refused(fixture("source_in_indexed"));
    CHECK(contains(indexed, "in an indexed colour on page 1") && contains(indexed, "in an image on page 1"));
    CHECK(contains(refused(fixture("source_halftone")), "\"Brand Red\" has its own halftone screen"));
}

void im11_unused() {
    CHECK(Plates(fixture("unused")).has(kRed));
    InkMergeReport report;
    const auto output = merged(fixture("unused"), request(), &report);
    CHECK(report.plainColours == 0 && report.mixedColours == 0);
    CHECK(!Plates(output).has(kRed) && !mentions(output, "Brand#20Red") && objects(output).size() == 1);
}

void im12_no_tint() {
    InkMergeReport report;
    const auto output = merged(fixture("no_tint"), request(), &report);
    CHECK(report.plainColours == 2 && report.mixedColours == 2 && report.combined == 1);
    const auto found = objects(output);
    REQUIRE(found.size() == 5);
    CHECK(colour(found[0].fill, {kPms}, {1}) && colour(found[1].stroke, {kPms}, {1}));
    CHECK(colour(found[2].fill, {kPms, kBlue}, {1, 1}) && colour(found[3].fill, {kPms, kBlue}, {1, 1}));
    const Plates plates(output);
    for (const double x : {20., 55., 90., 120.}) CHECK(plates.at(kPms, x, 20) == 255);
}

// ---- stage 2 -----------------------------------------------------------------------------------------------------

void im13_source_only() {
    InkMergeReport report;
    const auto output = merged(fixture("mix_source_only"), request(), &report);
    CHECK(report.plainColours == 0 && report.mixedColours == 2 && report.combined == 0);
    const auto found = objects(output);
    REQUIRE(found.size() == 3);
    CHECK(colour(found[0].fill, {kPms, kBlue}, {.5f, .25f}) && colour(found[1].stroke, {kPms, kBlue}, {1, .5f}));
    // Section 5.4: the old transform without the source, combined with the target's own colour at the new tint.
    // Blue is 1/.6/0/0 and PANTONE 485 C is 0/1/.9/0.
    CHECK(near(previewColour(output, "M", {.5f, .5f}), {.5, 1 - .5 * .7, .45, 0}));
    CHECK(near(previewColour(output, "M", {1, 0}), {0, 1, .9, 0}) && near(previewColour(output, "M", {0, 1}), {1, .6, 0, 0}));
}

void im14_table() {
    CHECK(wrongTableRows() == 0);
    InkMergeReport report;
    merged(fixture("mix_table"), request({{kRed, kPms}, {kGold, kPms}}), &report);
    CHECK(report.mixedColours == 12 && report.combined == 12);
    // Wherever the target stands in the mix, the result goes there.
    const auto found = objects(merged(fixture("mix_positions")));
    REQUIRE(found.size() == 4);
    CHECK(colour(found[0].fill, {kBlue, kPms}, {.25f, .65f}) && colour(found[1].fill, {kPms, kBlue}, {.65f, .25f}));
    CHECK(colour(found[2].fill, {kPms, kBlue, kGold}, {.65f, .25f, .2f}) &&
          colour(found[3].fill, {kGold, kPms, kBlue}, {.2f, .5f, .25f}));
}

void im14_state() {
    const auto output = merged(fixture("mix_state"));
    const auto found = objects(output);
    REQUIRE(found.size() == 7);
    CHECK(colour(found[0].fill, {kBlue}, {.4f}) && found[1].fill.kind == ColorSpaceKind::Cmyk);
    CHECK(colour(found[2].fill, {kBlue}, {.4f}) && colour(found[3].fill, {kPms, kBlue}, {.65f, .2f}));
    CHECK(colour(found[4].fill, {kPms, kBlue}, {.4375f, 0}) && found[5].kind == ObjKind::Text);
    CHECK(colour(found[5].fill, {kPms, kBlue}, {.4375f, 0}) && colour(found[6].fill, {kPms, kBlue}, {.65f, .1f}));
}

void im15_one_ink_left() {
    const auto found = objects(merged(fixture("mix_table"), request({{kRed, kPms}, {kGold, kPms}})));
    REQUIRE(found.size() == 12);
    for (size_t i = 1; i < 12; i += 2) CHECK(found[i].fill.kind == ColorSpaceKind::Separation);
}

void im16_order() {
    // All three inks meet in one mix; which source is named first in the space or the request makes no difference.
    for (const auto& target : {kPms, kBlue}) {
        const auto one = objects(merged(fixture("mix_table"), request({{kRed, target}, {kGold, target}})));
        const auto two = objects(merged(fixture("mix_table"), request({{kGold, target}, {kRed, target}})));
        REQUIRE(one.size() == two.size());
        for (size_t i = 0; i < one.size(); ++i)
            CHECK(one[i].fill.colorants == two[i].fill.colorants && one[i].fill.comps == two[i].fill.comps);
    }
    // The sources swapped: Gold .2 and Brand Red .5 give the same ink whichever stands first.
    const auto found = objects(merged(fixture("mix_positions"), request({{kGold, kPms}, {kRed, kPms}})));
    REQUIRE(found.size() == 4);
    CHECK(colour(found[2].fill, {kPms, kBlue}, {.72f, .25f}) && colour(found[3].fill, {kPms, kBlue}, {.6f, .25f}));
    // Several targets in one request.
    const auto split = objects(merged(fixture("mix_positions"), request({{kGold, kBlue}, {kRed, kPms}})));
    CHECK(colour(split[2].fill, {kPms, kBlue}, {.65f, .4f}) && colour(split[3].fill, {kPms, kBlue}, {.5f, .4f}));
}

void im17_attributes() {
    const auto output = merged(fixture("nchannel"));
    CHECK(!mentions(output, "Brand#20Red") && mentions(output, "/NChannel") && mentions(output, "/PrintingOrder"));
    const auto found = objects(output);
    REQUIRE(found.size() == 2);
    CHECK(colour(found[0].fill, {kPms, kBlue}, {.5f, .25f}) && found[1].fill.colorants == Names{kBlue});
    CHECK(contains(refused(fixture("source_under_process")), "listed as a process colour"));

    const auto taken = merged(fixture("target_in_colorants"));
    CHECK(colour(objects(taken)[0].fill, {kPms}, {.5f}) && near(previewColour(taken, "R", {1}), {0, 1, .9, 0}));
    CHECK(contains(refused(fixture("target_undefined")), "does not say how \"PANTONE 485 C\" looks"));
    CHECK(contains(refused(fixture("mix_rgb")), "not defined in CMYK"));
    CHECK(contains(refused(fixture("mix_too_many")), "too many inks"));
}

void im18_zero_mix() { CHECK(contains(refused(fixture("overlap_zero_mix")), "overlaps PANTONE 485 C here")); }

void im19_inherited() {
    CHECK(contains(refused(fixture("form_inherits_tints")), "takes from the page around it"));
    const auto found = objects(merged(fixture("form_inherits_plain")));
    REQUIRE(found.size() == 3);
    CHECK(colour(found[1].fill, {kPms}, {.5f}) && colour(found[2].fill, {kPms}, {.3f}));
}

// ---- all stages --------------------------------------------------------------------------------------------------

void im20_cancel_and_change() {
    const auto input = folder().file("source.pdf");
    fs::copy_file(fs::u8path(fixture("mix_state")), fs::u8path(input));
    const auto original = tt::readFile(input);
    const auto output = folder().file("cancelled.pdf");
    const auto ops = pexport::makeWinFileOps();
    const size_t entries = folder().entries();

    std::map<std::string, int> steps;
    setInkMergeStepHookForTest([&](const char* step) { ++steps[step]; });
    const auto complete = merged(input);
    fs::remove(fs::u8path(complete));
    for (const char* step : {"open", "inspect", "rewrite", "write", "compare", "objects"}) CHECK(steps[step] > 0);

    for (const auto& [step, count] : steps) {
        CancellationSource cancel;
        setInkMergeStepHookForTest([&cancel, &name = step](const char* now) {
            if (name == now) cancel.requestCancel();
        });
        PdfPublishResult result;
        std::string error;
        CHECK(!applyInkMerge(input, output, request(), cancel.token(), ops, nullptr, nullptr, &result, &error));
        CHECK(!result.committed && !error.empty() && !fs::exists(fs::u8path(output)));
        CHECK(result.status == PdfPublishStatus::CancelledBeforePublish);
        CHECK(folder().entries() == entries && tt::readFile(input) == original);
        if (step == "objects") continue;  // only a finished file has that step
        CancellationSource again;
        setInkMergeStepHookForTest([&again, &name = step](const char* now) {
            if (name == now) again.requestCancel();
        });
        InkMergeReport report;
        CHECK(!previewInkMerge(input, request(), &report, &error, again.token()) && contains(error, "cancelled"));
    }

    // Someone saves the source while the merge is running.
    bool changed = false;
    setInkMergeStepHookForTest([&](const char* step) {
        if (changed || std::string(step) != "objects") return;
        changed = true;
        std::ofstream(fs::u8path(input), std::ios::binary | std::ios::app) << "\n% changed\n";
    });
    pexport::FileStat stamp;
    REQUIRE(ops->stat(input, &stamp).ok);
    PdfPublishResult result;
    std::string error;
    CHECK(!applyInkMerge(input, output, request(), {}, ops, &stamp, nullptr, &result, &error));
    setInkMergeStepHookForTest({});
    CHECK(changed && result.status == PdfPublishStatus::SourceChanged && !fs::exists(fs::u8path(output)));
    CHECK(folder().entries() == entries);
    CHECK(!applyInkMerge(input, output, request(), {}, ops, &stamp, nullptr, &result, &error));  // already different

    // An existing file is never replaced.
    std::ofstream(fs::u8path(output)) << "keep";
    CHECK(!applyInkMerge(input, output, request(), {}, ops, nullptr, nullptr, &result, &error));
    CHECK(result.status == PdfPublishStatus::DestinationCollision && fs::file_size(fs::u8path(output)) == 4);
    fs::remove(fs::u8path(output));
    InkMergeReport report;
    CHECK(!previewInkMerge(folder().file("missing.pdf"), request(), &report, &error) && !error.empty());
}

void im21_again() {
    for (const char* file : {"artwork", "mix_state"})
        CHECK(contains(refused(merged(fixture(file))), "\"Brand Red\" is not a spot ink in this PDF"));
}

/** Files made for other checks. They must be merged correctly or refused, and never crash. */
void existing_files() {
    for (const char* file : {"phase3_spot_merge", "oe2_inks/multi_spot", "oe2_inks/nchannel", "oe2_inks/similar_names",
                             "oe2_inks/special_all"}) {
        const auto path = testdata(std::string(file) + ".pdf");
        SpotInkReport found;
        std::string error;
        REQUIRE(inspectSpotInks(path, &found, &error));
        std::vector<std::string> inks;
        for (const auto& [ink, use] : found.inks)
            if (isMergeableInk(ink)) inks.push_back(ink);
        if (inks.size() < 2) {
            std::printf("%s: %d inks\n", file, static_cast<int>(inks.size()));
            continue;
        }
        for (const auto& pair : {std::make_pair(inks[0], inks[1]), std::make_pair(inks[1], inks[0])}) {
            InkMergeReport report;
            CHECK(previewInkMerge(path, request({pair}), &report, &error));
            std::printf("%s: %s -> %s: %s\n", file, pair.first.c_str(), pair.second.c_str(),
                        report.blockers.empty() ? "merged" : text(report.blockers).c_str());
            if (report.blockers.empty()) CHECK(!Plates(merged(path, request({pair}))).has(pair.first));
            else refused(path, request({pair}));
        }
    }
}

void plate_comparison() {
    using Kind = MergedPlateDifference::Kind;
    const auto page = [](std::vector<std::pair<std::string, std::vector<uint8_t>>> plates) {
        PageSeparation out;
        out.widthPx = 2;
        out.heightPx = 2;
        for (auto& [name, pixels] : plates) {
            InkPlane plane;
            plane.kind = name == "Cyan" ? kInkCyan : kInkSpot;
            plane.name = name;
            plane.pixels = pixels;
            out.planes.push_back(plane);
        }
        return out;
    };
    const std::map<std::string, std::string> map = {{"A", "T"}, {"B", "T"}};
    const auto original = page({{"Cyan", {1, 2, 3, 4}}, {"A", {128, 128, 0, 0}}, {"B", {0, 128, 0, 0}},
                                {"T", {0, 128, 77, 0}}, {"X", {0, 0, 0, 9}}});
    const auto result = [&](std::vector<uint8_t> t, std::vector<uint8_t> x = {0, 0, 0, 9}, std::vector<uint8_t> c = {1, 2, 3, 4}) {
        return page({{"Cyan", c}, {"T", t}, {"X", x}});
    };
    // 128 three times: 255 * (1 - (127/255)^3) = 223.5
    for (const int level : {222, 223, 224, 225})
        CHECK(compareMergedPlates(original, result({128, static_cast<uint8_t>(level), 77, 0}), map).kind == Kind::None);
    for (const int level : {221, 226, 255, 128}) {
        const auto found = compareMergedPlates(original, result({128, static_cast<uint8_t>(level), 77, 0}), map);
        CHECK(found.kind == Kind::TargetPlate && found.x == 1 && found.y == 0 && found.plate == "T");
    }
    // No tolerance where only one of the plates has ink, or none.
    CHECK(compareMergedPlates(original, result({129, 223, 77, 0}), map).kind == Kind::TargetPlate);
    CHECK(compareMergedPlates(original, result({128, 223, 76, 0}), map).kind == Kind::TargetPlate);
    CHECK(compareMergedPlates(original, result({128, 223, 77, 1}), map).kind == Kind::TargetPlate);
    CHECK(compareMergedPlates(original, result({128, 223, 77, 0}, {0, 0, 0, 8}), map).kind == Kind::OtherPlate);
    CHECK(compareMergedPlates(original, result({128, 223, 77, 0}, {0, 0, 0, 9}, {1, 2, 3, 5}), map).kind == Kind::OtherPlate);
    CHECK(compareMergedPlates(original, original, map).kind == Kind::SourceLeft);
    auto added = result({128, 223, 77, 0});
    added.planes.push_back(added.planes.back());
    CHECK(compareMergedPlates(original, added, map).kind == Kind::Layout);
    added.planes.back().name = "New";
    CHECK(compareMergedPlates(original, added, map).kind == Kind::PlateAdded);
    CHECK(compareMergedPlates(original, PageSeparation{}, map).kind == Kind::Layout);
}

#endif
}  // namespace

int main() {
#ifdef INK_MERGE_MUTANT
    const int wrong = wrongTableRows();
    std::printf("%d of 6 table rows are wrong with this formula\n", wrong);
    return wrong > 0 ? 0 : 1;
#else
    const std::pair<const char*, void (*)()> tests[] = {
        {"plate comparison", plate_comparison}, {"IM-01", im01_plain}, {"IM-02", im02_artwork}, {"IM-03", im03_case},
        {"IM-04", im04_requests}, {"IM-05", im05_special}, {"IM-06", im06_definitions},
        {"IM-07, IM-08", im07_im08_overlaps}, {"IM-09", im09_shared_edge}, {"IM-10", im10_unsupported},
        {"IM-11", im11_unused}, {"IM-12", im12_no_tint}, {"IM-13", im13_source_only}, {"IM-14", im14_table},
        {"IM-14, graphics state", im14_state}, {"IM-15", im15_one_ink_left}, {"IM-16", im16_order},
        {"IM-17", im17_attributes}, {"IM-18", im18_zero_mix}, {"IM-19", im19_inherited},
        {"IM-20", im20_cancel_and_change}, {"IM-21", im21_again}, {"existing files", existing_files}};
    for (const auto& [name, test] : tests) {
        const int before = failures;
        test();
        std::printf("%s: %s\n", name, failures == before ? "passed" : "FAILED");
        std::fflush(stdout);
    }
    std::printf("ink_merge_test: %d failures\n", failures);
    return failures ? 1 : 0;
#endif
}
