// Marks and distortion: acceptance tests MD-01 to MD-16 of docs/prepress/MARKS_DISTORTION_SPEC.md that need no window.
// Built again with a deliberate mistake: LAYOUT_MARKS_MUTANT names the test that must notice it, and LAYOUT_MARKS_PART
// the only part that runs. layout_marks_test <folder> keeps the layouts there, to check them in another renderer.
#include "step_repeat_test_support.h"

namespace {

constexpr double kMm = 72 / 25.4;
const LayoutInk kBlackInk{kInkBlack, "", {}}, kRedInk{kInkSpot, "Brand Red", {.8f, .1f, .2f}}, kBlueInk{kInkSpot, "Brand Blue", {0, .4f, 1}};

/** kLabel prints in black and two spot inks; cyan, magenta and yellow are only on the job sheet around it. */
StepRepeatOptions marked(int columns = 2, int rows = 3) {
    auto o = options(columns, rows, 3 * kMm, 1.5 * kMm);
    o.sideMarginPt = 8.5 * kMm;
    o.marks.registerMarks = o.marks.inkNames = o.marks.patches = true;
    o.marks.inks = {kBlackInk, kRedInk, kBlueInk};
    return o;
}
int count(const StepRepeatPlan& p, LayoutMark::Kind kind) {
    return static_cast<int>(std::count_if(p.marks.begin(), p.marks.end(), [&](const auto& mark) { return mark.kind == kind; }));
}
/** The page as drawn on the finished print: heights divided by the factor. */
class Printed {
public:
    Printed(const std::string& path, double factor) : factor_(factor) {
        std::string error;
        REQUIRE(engine_.loadDocument(path, &error));
    }
    int ink(const LayoutInk& ink, double x, double y) {
        PageSeparation at;
        std::string error;
        const double x0 = std::max(0.0, x - 8), y0 = std::max(0.0, y - 8);
        REQUIRE(engine_.extractRegionKeepingPage(0, float(x0), float(y0 * factor_), float(x + 8), float((y + 8) * factor_), 10, &at, &error,
                                                 RenderUsage::Print, nullptr, 1 / factor_));
        const int px = std::min(at.widthPx - 1, int((x - x0) * 10)), py = std::min(at.heightPx - 1, int((y - y0) * 10));
        for (const auto& plane : at.planes)
            if (LayoutInk{plane.kind, plane.name, {}} == ink) return plane.pixels[size_t(py) * at.widthPx + px];
        return -1;
    }
private:
    PdfSeparationEngine engine_;
    double factor_;
};

void planning() {
    test = "MD-02";
    const double k = plateK(1.14, 0.18), factor = heightFactorFromK(k, 300);
    CHECK(std::abs(k - 6.0319) < 1e-4 && std::abs(factor - 0.979894) < 1e-6);
    CHECK(std::abs(heightFactorFromPercent(100 * k / 300) - factor) < 1e-12);
    CHECK(std::abs(heightFactorFromK(k * kMm, 300 * kMm) - factor) < 1e-12);

    test = "MD-03";
    auto o = options();
    for (const double bad : {0.8499, 0.0, -1.0, 1.0001, std::nan("")}) {
        o.heightFactor = bad;
        CHECK(contains(planError(o), "Type the distortion"));
    }
    o.heightFactor = kMinHeightFactor;
    CHECK(close(plan(o).pageHeightPt, plan(options()).pageHeightPt));  // the plan is in printed size

    test = "MD-11";
    o = marked();
    CHECK(count(plan(o), LayoutMark::Kind::Register) == 2 && count(plan(o), LayoutMark::Kind::InkName) == 3 &&
          count(plan(o), LayoutMark::Kind::Patch) == 6);
    o.sideMarginPt = 8.4 * kMm;
    CHECK(contains(planError(o), "The marks need a side margin of at least 8.5 mm."));
    o = marked();
    o.marks.inks.clear();
    CHECK(contains(planError(o), "at least one ink"));
    o = marked();
    o.marks.tintsPercent = {101};
    CHECK(contains(planError(o), "tints"));

    test = "places";
    for (const int each : {1, 2}) {
        o = marked(2, 4);
        o.marks.registerMarksPerSide = each;
        o.marks.text = "Job 12 g";
        const auto p = plan(o);
        CHECK(count(p, LayoutMark::Kind::Register) == 2 * each && count(p, LayoutMark::Kind::Text) == 1);
        CHECK(close((p.marks[0].rectPt[1] + p.marks[0].rectPt[3]) / 2, p.pageHeightPt / (2 * each)));
        for (size_t i = 0; i < p.marks.size(); ++i) {
            const auto& a = p.marks[i].rectPt;
            const auto apart = [&](const double* b) {
                return std::max({b[0] - a[2], a[0] - b[2], b[1] - a[3], a[1] - b[3]}) > kLayoutMarkClearPt - 0.01;
            };
            test = "MD-14";
            CHECK(a[1] > kLayoutMarkClearPt - 0.01 && a[3] < p.pageHeightPt - kLayoutMarkClearPt + 0.01);
            test = "places";
            CHECK(a[0] > kLayoutMarkClearPt - 0.01 && a[2] < p.pageWidthPt - kLayoutMarkClearPt + 0.01);
            for (size_t j = 0; j < i; ++j) CHECK(apart(p.marks[j].rectPt));
            for (const auto& copy : p.copies) CHECK(apart(copy.clipPt));
            for (size_t v = 0; v + 1 < p.marks[i].path.xy.size(); v += 2)
                CHECK(p.marks[i].path.xy[v] > a[0] - 0.01 && p.marks[i].path.xy[v] < a[2] + 0.01 &&
                      p.marks[i].path.xy[v + 1] > a[1] - 0.01 && p.marks[i].path.xy[v + 1] < a[3] + 0.01);
        }
    }

    {
        // The name of an ink and its patches are neighbours when there is room.
        const auto roomy = plan(marked(2, 5));
        for (size_t i = 0; i + 1 < roomy.marks.size(); ++i)
            if (roomy.marks[i].kind == LayoutMark::Kind::InkName)
                CHECK(roomy.marks[i + 1].inks == roomy.marks[i].inks && close(roomy.marks[i + 1].rectPt[1] - roomy.marks[i].rectPt[3], kLayoutMarkClearPt));
    }

    test = "MD-12";
    o = marked(2, 6);
    for (int i = 4; i <= 12; ++i) o.marks.inks.push_back({kInkSpot, "Spot " + std::to_string(i), {}});
    const auto p = plan(o);
    CHECK(count(p, LayoutMark::Kind::Patch) == 24);
    const auto onTheLeft = std::count_if(p.marks.begin(), p.marks.end(), [&](const auto& mark) { return mark.rectPt[0] < p.pageWidthPt / 2; });
    CHECK(onTheLeft > 1);
    o.rows = 2;
    CHECK(contains(planError(o), "do not fit into the side margins"));
    o = marked(2, 1);
    o.labelPt[3] = o.labelPt[1] + 5;
    CHECK(contains(planError(o), "too short for the register marks"));

    test = "MD-16";
    o = marked();
    o.marks.inks[1].name = "\xE7\x99\xBD";  // a letter that Helvetica does not have
    auto named = plan(o);
    CHECK(named.notes.size() == 1 && contains(named.notes[0], "Ink 2"));
    o.marks.inks[1].name = "Gr\xC3\xBCn";
    CHECK(plan(o).notes.empty());
    o.marks.text = "\xE7\x99\xBD";
    CHECK(contains(planError(o), "cannot be drawn: \"\xE7\x99\xBD\""));
    o.marks.text = "   ";
    CHECK(contains(planError(o), "no letters"));
}

const std::string kMixed = "0 .3 .3 0 k 10 100 120 80 re f /O gs /R cs .8 scn 30 120 50 30 re f /B cs 1 scn 60 115 30 40 re f\n"
                           "/M gs /R cs 1 scn 50 130 60 30 re f 1 0 0 0 k 80 112 20 50 re f /N gs\n";

void distortion() {
    const auto label = pdf(kSheet + kLabel);
    test = "MD-04";
    for (const int rotation : {0, 90, 180, 270}) {
        auto o = options(3, 2, 10, 5, rotation);
        o.heightFactor = 0.97123;
        const auto layout = make(label, o, __LINE__, "short_" + std::to_string(rotation));
        if (layout.empty()) continue;
        const auto p = plan(o);
        PdfSeparationEngine engine;
        PageSeparation size;
        std::string error;
        REQUIRE(engine.loadDocument(layout, &error) && engine.extractPage(0, 100, &size, &error, false));
        CHECK(close(size.pageWidthPt, p.pageWidthPt) && close(size.pageHeightPt, p.pageHeightPt * 0.97123));
        // The red corner of the last copy, on the print.
        Printed print(layout, o.heightFactor);
        const auto& l = p.copies.back().labelPt;
        const double corners[4][2] = {{l[0] + 5, l[1] + 5}, {l[2] - 5, l[1] + 5}, {l[2] - 5, l[3] - 5}, {l[0] + 5, l[3] - 5}};
        CHECK(print.ink(kRedInk, corners[rotation / 90][0], corners[rotation / 90][1]) == 255);
    }

    test = "MD-05";
    for (const std::string& group : {std::string("/Group << /S /Transparency /CS /DeviceCMYK >>"), std::string("/Group << /S /Transparency /CS /DeviceRGB /I true >>")}) {
        auto o = options(3, 2, 10, 5, 90);
        o.heightFactor = 0.9;
        CHECK(!make(pdf(kMixed + kLabel, kSpaces, "/MediaBox [0 0 200 200]", group), o, __LINE__, "short_mixed_" + std::to_string(group.size())).empty());
    }
    auto whole = options(2, 2, 4.8, 0, 90);
    const double area[4] = {4.8, 4.8, 194.4, 194.4};
    std::copy(area, area + 4, whole.labelPt);
    whole.heightFactor = 0.985;
    whole.pageIndex = 1;
    for (const char* name : {"artwork", "source_in_gradient", "source_in_image", "source_in_type3"})
        CHECK(!make(std::string(PDFFIX_TESTDATA_DIR) + "/ink_merge/" + name + ".pdf", whole, __LINE__, std::string("short_") + name).empty());

    auto o = options();
    o.heightFactor = 0.97123;
    const auto layout = make(label, o, __LINE__);
    REQUIRE(!layout.empty());
    const auto content = [&](const std::string& from, const std::string& to) {
        return checkError(label, edited(layout, [&](fz_context* ctx, pdf_document* doc, pdf_obj* p) {
            rewrite(ctx, doc, pdf_dict_get(ctx, p, PDF_NAME(Contents)), [&](std::string& t) { t.replace(t.find(from), from.size(), to); });
        }), o);
    };
    test = "MD-06";
    CHECK(contains(content("0.9712300", "0.9717300"), "planned height"));
    // The plates alone see it too: a layout with another factor and the wrong entry.
    auto other = o;
    other.heightFactor = 0.97173;
    CHECK(!checkError(label, make(label, other, __LINE__), o).empty());
    CHECK(contains(checkError(label, edited(layout, [](fz_context* ctx, pdf_document*, pdf_obj* p) {
        pdf_dict_put_rect(ctx, p, PDF_NAME(MediaBox), fz_make_rect(0, 0, 330, 140)); }), o), "not built as planned"));

    test = "MD-07";
    CHECK(std::abs(recordedHeightFactor(layout, 0) - 0.97123) < 1e-6 && recordedHeightFactor(label, 0) == 1);
    auto again = options(2, 1, 0, 0);
    again.heightFactor = 0.98;
    CHECK(contains(refused(layout, again), "already distorted (97.12%)"));
    again.heightFactor = 1;
    const auto repeated = make(layout, again, __LINE__);  // allowed, and still marked as distorted
    CHECK(!repeated.empty() && std::abs(recordedHeightFactor(repeated, 0) - 0.97123) < 1e-6);
}

void marks() {
    const auto label = pdf(kSheet + kLabel);
    test = "MD-01";
    const auto plain = make(label, options(), __LINE__);
    edited(plain, [](fz_context* ctx, pdf_document*, pdf_obj* p) {
        CHECK(pdf_dict_len(ctx, pdf_dict_get(ctx, p, PDF_NAME(Resources))) == 1 && !pdf_dict_get(ctx, p, PDF_NAME(PieceInfo)));
    });

    test = "MD-09";
    std::vector<LayoutInk> inks;
    std::string error;
    CHECK(findLayoutInks(label, options(), {}, &inks, &error));
    CHECK((inks == std::vector<LayoutInk>{kBlackInk, kRedInk, kBlueInk}));
    auto o = marked();
    o.marks.inks.push_back({kInkMagenta, "", {}});  // only on the job sheet
    CHECK(contains(refused(label, o), "use Magenta, which does not print in the label"));

    for (const double factor : {1.0, 0.97123}) {
        test = "MD-08";
        o = marked();
        o.marks.text = "Job 12";
        o.heightFactor = factor;
        const auto layout = make(label, o, __LINE__, factor < 1 ? "marks_short" : "marks");
        if (layout.empty()) continue;
        Page whole(layout);
        CHECK(whole.isEmpty("Cyan") && whole.isEmpty("Magenta") && whole.isEmpty("Yellow"));
        Printed print(layout, factor);
        const auto p = plan(o);
        for (const auto& mark : p.marks) {
            const double x = (mark.rectPt[0] + mark.rectPt[2]) / 2, y = (mark.rectPt[1] + mark.rectPt[3]) / 2;
            if (mark.kind == LayoutMark::Kind::Patch)
                for (int i = 0; i < 3; ++i)
                    CHECK(std::abs(print.ink(o.marks.inks[size_t(i)], x, y) - (i == mark.inks[0] ? std::lround(255 * mark.tintPercent / 100.0) : 0)) <= 1);
            if (mark.kind != LayoutMark::Kind::Register) continue;
            test = "MD-13";
            const double r = o.marks.registerSizePt * 0.3, slant = r * std::sqrt(0.5);
            for (const auto& ink : o.marks.inks) {
                CHECK(print.ink(ink, x, y) > 200 && print.ink(ink, x + slant, y + slant) > 100 && print.ink(ink, x - slant, y + slant) > 100);
                CHECK(print.ink(ink, x + slant * 1.2, y + slant * 1.2) == 0 && print.ink(ink, x + slant * 0.8, y + slant * 0.8) == 0);
            }
            test = "MD-08";
        }
    }

    test = "MD-15";
    const auto rgb = pdf(kLabel, kSpaces, "/MediaBox [0 0 200 200]", "/Group << /S /Transparency /CS /DeviceRGB >>");
    CHECK(contains(refused(rgb, marked()), "does not blend its colours in CMYK"));
    auto shorter = options();
    shorter.heightFactor = 0.98;
    CHECK(!make(rgb, shorter, __LINE__).empty());
    CHECK(!make(pdf(kLabel, kSpaces, "/MediaBox [0 0 200 200]", "/Group << /S /Transparency /CS /DeviceCMYK >>"), marked(), __LINE__, "marks_group").empty());

    test = "DeviceN";  // inks that the label has only as parts of a DeviceN space
    auto devicen = marked();
    devicen.marks.inks.clear();
    const auto mixed = std::string(PDFFIX_TESTDATA_DIR) + "/ink_merge/nchannel.pdf";
    devicen.labelPt[0] = devicen.labelPt[1] = 5;
    devicen.labelPt[2] = devicen.labelPt[3] = 194;
    CHECK(findLayoutInks(mixed, devicen, {}, &devicen.marks.inks, &error) && devicen.marks.inks.size() > 1);
    CHECK(!make(mixed, devicen, __LINE__, "marks_devicen").empty());

    test = "overprint";  // process and spot inks together, all four rotations
    for (const int rotation : {90, 270}) {
        auto turned = marked(3, 3);
        turned.rotation = rotation;
        turned.marks.registerMarksPerSide = 2;
        turned.heightFactor = 0.96;
        const auto input = pdf(kMixed + kLabel);
        CHECK(findLayoutInks(input, turned, {}, &turned.marks.inks, &error) && turned.marks.inks.size() == 6);
        CHECK(!make(input, turned, __LINE__, "marks_six_" + std::to_string(rotation)).empty());
    }
}

void damagedLayouts() {
    test = "mutations";
    const auto label = pdf(kSheet + kLabel);
    auto o = marked();
    o.heightFactor = 0.97123;
    const auto layout = make(label, o, __LINE__);
    REQUIRE(!layout.empty() && checkError(label, layout, o).empty());
    const auto page = [&](auto change) {
        return checkError(label, edited(layout, [&](fz_context* ctx, pdf_document* doc, pdf_obj* p) {
            rewrite(ctx, doc, pdf_dict_get(ctx, p, PDF_NAME(Contents)), change);
        }), o);
    };
    CHECK(contains(page([](std::string& t) { t.replace(t.find("q /MarkOverprint gs"), 1, "q 1 0 0 1 1.4 0 cm"); }), "not drawn as planned"));
    CHECK(contains(page([](std::string& t) { t.replace(t.find("/MarkInk2 CS"), 12, "/MarkInk1 CS"); }), "not drawn as planned"));
    CHECK(!page([](std::string& t) { t.insert(t.rfind("Q\n"), "0 0 0 1 k 3 3 4 4 re f\n"); }).empty());
    CHECK(contains(checkError(label, edited(layout, [](fz_context* ctx, pdf_document*, pdf_obj* p) {
        pdf_dict_del(ctx, p, PDF_NAME(PieceInfo)); }), o), "not built as planned"));
    // The page draws what is planned, but an ink is another one: only the plates can tell.
    CHECK(contains(checkError(label, edited(layout, [](fz_context* ctx, pdf_document*, pdf_obj* p) {
        pdf_obj* spaces = pdf_dict_getp(ctx, p, "Resources/ColorSpace");
        pdf_dict_puts(ctx, spaces, "MarkInk2", pdf_dict_gets(ctx, spaces, "MarkInk1")); }), o), "Brand"));
    CHECK(!checkError(label, edited(layout, [](fz_context* ctx, pdf_document*, pdf_obj* p) {
        pdf_dict_put_bool(ctx, pdf_dict_getp(ctx, p, "Resources/ExtGState/MarkOverprint"), PDF_NAME(OP), 0); }), o).empty());
    // A layout with marks is not a layout without them.
    auto none = o;
    none.marks = {};
    CHECK(!checkError(label, layout, none).empty());
}

}  // namespace

int main(int argc, char** argv) {
#ifdef LAYOUT_MARKS_MUTANT
    (void)argc;
    (void)argv;
    LAYOUT_MARKS_PART();
    const int noticed = failuresOf[LAYOUT_MARKS_MUTANT];
    std::printf("%s noticed the mistake %d time(s)\n", LAYOUT_MARKS_MUTANT, noticed);
    return noticed > 0 ? 0 : 1;
#else
    if (argc > 1) keepIn = argv[1];
    for (void (*part)() : {planning, distortion, marks, damagedLayouts}) {
        const auto start = std::chrono::steady_clock::now();
        part();
        std::printf("%s done after %.1f s\n", test.c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    }
    std::printf(failures ? "%d checks failed\n" : "All marks and distortion checks passed\n", failures);
    return failures ? 1 : 0;
#endif
}
