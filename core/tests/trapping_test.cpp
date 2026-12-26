// Stage 1 trapping acceptance tests (docs/prepress/TRAPPING_SPEC.md section 11).
#include "StepRepeat.h"
#include "Trapping.h"
#include "export/ExportFileOps.h"
#include "export_tiff_test_support.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

namespace {
using namespace pdffix;
namespace fs = std::filesystem;

constexpr double kMm = 72.0 / 25.4;

int failures = 0;
std::string curTest = "setup";

void failed(int line, const char* expr) {
    ++failures;
    std::fprintf(stderr, "FAIL %s line %d: %s\n", curTest.c_str(), line, expr);
}
#define CHECK(x) do { if (!(x)) failed(__LINE__, #x); } while (0)
#define REQUIRE(x) do { if (!(x)) { failed(__LINE__, #x); std::exit(1); } } while (0)

struct Folder {
    fs::path path = fs::temp_directory_path() / ("trapping_test_" + std::to_string(pexport::currentProcessId()));
    Folder() { fs::remove_all(path); REQUIRE(fs::create_directory(path)); }
    ~Folder() { std::error_code ignored; fs::remove_all(path, ignored); }
};

const fs::path& testFolder() {
    static const Folder f;
    return f.path;
}

std::string writeFile(const std::string& bytes) {
    static int n = 0;
    const auto p = testFolder() / ("tr_" + std::to_string(++n) + ".pdf");
    std::ofstream(p, std::ios::binary) << bytes;
    return p.u8string();
}

std::string nextOut(const std::string& tag) {
    static int n = 0;
    return (testFolder() / (tag + "_" + std::to_string(++n) + ".pdf")).u8string();
}

std::string num(double v) {
    char b[40];
    std::snprintf(b, sizeof(b), "%.4f ", v);
    return b;
}

std::string rectPdf(double x, double y, double w, double h) {
    return num(x) + num(y) + num(w) + num(h) + "re ";
}

std::string pdfPage(const std::string& content, double w, double h,
                    const std::string& resources = "", const std::string& extra = "") {
    tt::MiniPdf file;
    const std::string defRes =
        "/ColorSpace << /Cut " + tt::sepCs("Die Cut", "0 1 0 0") +
        " /Wht " + tt::sepCs("White", "0.1 0 0 0") +
        " /SpY " + tt::sepCs("Spot Yellow", "0 0 1 0") +
        " /SpB " + tt::sepCs("Spot Dark Blue", "1 0.8 0.1 0.2") +
        " /SpG " + tt::sepCs("Spot Green", "0.9 0 0.9 0") +
        " /SpM " + tt::sepCs("Spot Teal", "0.8 0.1 0.5 0") + " >> "
        "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
    file.page(content, resources.empty() ? defRes : resources,
              "/MediaBox [0 0 " + num(w) + num(h) + "]", extra);
    return writeFile(file.build());
}

void writeAndVerify(const std::string& input, const TrappingOptions& o, TrappingPlan* outPlan,
                    const std::string& tag) {
    std::string err;
    CHECK(planTrapping(input, o, {}, {}, outPlan, &err));
    if (!err.empty()) std::fprintf(stderr, "  %s plan err: %s\n", tag.c_str(), err.c_str());
    CHECK(!outPlan->strips.empty());
    const std::string out = nextOut(tag);
    CHECK(writeTrapping(input, out, o, *outPlan, nullptr, {}, {}, nullptr, &err));
    if (!err.empty()) std::fprintf(stderr, "  %s write err: %s\n", tag.c_str(), err.c_str());
    CHECK(isPageMarkedTrapped(out, 0));
}

void allAcceptanceTests() {
    const double pw = 50 * kMm, ph = 35 * kMm;
    TrappingOptions o;
    o.widthMm = 0.15;
    TrappingPlan plan;
    std::string err;

    curTest = "TR-process-pair";
    // Yellow (lighter) touching Cyan (darker): Yellow spreads into Cyan.
    const std::string procPdf = pdfPage(
        "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
        "1 0 0 0 k " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f", pw, ph);
    writeAndVerify(procPdf, o, &plan, "proc");
    CHECK(plan.pairs.size() == 1);

    curTest = "TR-process-vs-spot";
    writeAndVerify(pdfPage(
        "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
        "/SpG cs 1 scn " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f", pw, ph),
        o, &plan, "proc_spot");
    CHECK(plan.pairs.size() == 1);

    curTest = "TR-two-spots";
    // Spot Amber (ND > 0.1) next to Spot Dark Blue (much darker).
    writeAndVerify(pdfPage(
        "/SpA cs 1 scn " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
        "/SpB cs 1 scn " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f", pw, ph,
        "/ColorSpace << /SpA " + tt::sepCs("Spot Amber", "0 0.3 1 0") +
        " /SpB " + tt::sepCs("Spot Dark Blue", "1 0.8 0.1 0.2") + " >>"),
        o, &plan, "two_spots");
    CHECK(plan.pairs.size() == 1);

    curTest = "TR-equal-density";
    // Spot Green vs Spot Teal have very similar neutral density -> listed as equalDensity, NOT trapped until user picks.
    const std::string eqPdf = pdfPage(
        "/SpG cs 1 scn " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
        "/SpM cs 1 scn " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f", pw, ph);
    CHECK(planTrapping(eqPdf, o, {}, {}, &plan, &err));
    CHECK(plan.pairs.size() == 1);
    if (!plan.pairs.empty() && plan.pairs[0].equalDensity) {
        CHECK(plan.strips.empty());
        // Overriding direction enables the trap!
        TrappingOptions oOv = o;
        oOv.pairOverrides[plan.pairs[0].key] = TrapDirection::AToB;
        TrappingPlan ovPlan;
        writeAndVerify(eqPdf, oOv, &ovPlan, "eq_override");
    }

    curTest = "TR-paper-no-trap";
    CHECK(planTrapping(pdfPage("1 0 0 0 k " + rectPdf(10 * kMm, 10 * kMm, 25 * kMm, 15 * kMm) + "f", pw, ph),
        o, {}, {}, &plan, &err));
    CHECK(plan.pairs.empty() && plan.strips.empty());

    curTest = "TR-shared-ink-no-trap";
    CHECK(planTrapping(pdfPage(
        "1 1 0 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
        "1 1 0.2 0 k " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f", pw, ph),
        o, {}, {}, &plan, &err));
    CHECK(plan.pairs.empty() && plan.strips.empty());

    curTest = "TR-thin-and-small-text";
    // Thin 0.2 mm line (< 3 * 0.15 = 0.45 mm) touching Yellow -> skipped and marked.
    CHECK(planTrapping(pdfPage(
        "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
        "1 0 0 0 k " + rectPdf(25 * kMm, 5 * kMm, 0.2 * kMm, 25 * kMm) + "f", pw, ph),
        o, {}, {}, &plan, &err));
    CHECK(plan.skippedThinCount > 0 && !plan.skippedThinRects.empty() && plan.strips.empty());
    // Small 5 pt text inside a solid box -> skipped and marked.
    CHECK(planTrapping(pdfPage(
        "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 40 * kMm, 25 * kMm) + "f "
        "1 0 0 0 k BT /F 5 Tf " + num(10 * kMm) + num(15 * kMm) + "Td (Hi) Tj ET", pw, ph),
        o, {}, {}, &plan, &err));
    CHECK(plan.skippedThinCount > 0 && plan.strips.empty());

    curTest = "TR-excluded-inks";
    CHECK(planTrapping(pdfPage(
        "/Cut cs 1 scn " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
        "/Wht cs 1 scn " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f", pw, ph),
        o, {}, {}, &plan, &err));
    CHECK(plan.pairs.empty() && plan.strips.empty());

    curTest = "TR-gradient-and-image";
    // Gradient
    CHECK(planTrapping(pdfPage(
        "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
        "q " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "W n /Sh sh Q",
        pw, ph,
        "/Shading << /Sh << /ShadingType 2 /ColorSpace /DeviceCMYK /Coords [70 15 127 15] "
        "/Extend [true true] /Function << /FunctionType 2 /Domain [0 1] /C0 [1 0 0 0] /C1 [0 1 0 0] /N 1 >> >> >>"),
        o, {}, {}, &plan, &err));
    CHECK(plan.skippedNonFlatCount > 0 && plan.strips.empty());
    // Inline image
    CHECK(planTrapping(pdfPage(
        "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
        "q " + num(20 * kMm) + "0 0 " + num(25 * kMm) + num(25 * kMm) + num(5 * kMm) +
        "cm BI /W 2 /H 1 /CS /DeviceCMYK /BPC 8 /F /AHx ID FF00000000FF0000> EI Q", pw, ph),
        o, {}, {}, &plan, &err));
    CHECK(plan.skippedNonFlatCount > 0 && plan.strips.empty());

    curTest = "TR-rotated-page";
    {
        tt::MiniPdf rot;
        rot.page("0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
                 "1 0 0 0 k " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f",
                 "", "/MediaBox [0 0 " + num(pw) + num(ph) + "] /Rotate 90");
        writeAndVerify(writeFile(rot.build()), o, &plan, "rot90");
    }

    curTest = "TR-refusals";
    // Non-CMYK page group
    CHECK(!planTrapping(pdfPage("1 0 0 0 k 10 10 30 30 re f", pw, ph, "", "/Group << /S /Transparency /CS /DeviceRGB >>"),
                        o, {}, {}, &plan, &err));
    // Already trapped page
    {
        TrappingPlan p1;
        CHECK(planTrapping(procPdf, o, {}, {}, &p1, &err));
        const std::string trapped = nextOut("refuse_already");
        CHECK(writeTrapping(procPdf, trapped, o, p1, nullptr, {}, {}, nullptr, &err));
        CHECK(!planTrapping(trapped, o, {}, {}, &plan, &err));
        // Existing output name must never be overwritten
        CHECK(!writeTrapping(procPdf, trapped, o, p1, nullptr, {}, {}, nullptr, &err));
    }
    // Step and repeat layout
    {
        StepRepeatOptions sr;
        sr.labelPt[2] = pw; sr.labelPt[3] = ph;
        sr.columns = 2; sr.rows = 1; sr.gapAcrossPt = 5;
        const std::string srPdf = nextOut("refuse_sr");
        CHECK(writeStepRepeat(procPdf, srPdf, sr, nullptr, {}, {}, nullptr, &err));
        CHECK(!planTrapping(srPdf, o, {}, {}, &plan, &err));
    }

    curTest = "TR-forged-checks";
    {
        TrappingPlan goodPlan;
        CHECK(planTrapping(procPdf, o, {}, {}, &goodPlan, &err));

        // 1. Missing trap (original file handed as output): Check 3 must refuse!
        CHECK(!checkTrapping(procPdf, procPdf, o, goodPlan, {}, {}, &err));

        // 2. Trap too wide (0.30 mm file checked against 0.15 mm plan): Check 2 must refuse!
        TrappingOptions oWide = o; oWide.widthMm = 0.30;
        TrappingPlan widePlan;
        CHECK(planTrapping(procPdf, oWide, {}, {}, &widePlan, &err));
        const std::string wideOut = nextOut("forged_wide");
        CHECK(writeTrapping(procPdf, wideOut, oWide, widePlan, nullptr, {}, {}, nullptr, &err));
        CHECK(!checkTrapping(procPdf, wideOut, o, goodPlan, {}, {}, &err));

        // 3. Trap too narrow (0.06 mm file checked against 0.15 mm plan): Check 3 must refuse!
        TrappingOptions oNarrow = o; oNarrow.widthMm = 0.06;
        TrappingPlan narrowPlan;
        CHECK(planTrapping(procPdf, oNarrow, {}, {}, &narrowPlan, &err));
        const std::string narrowOut = nextOut("forged_narrow");
        CHECK(writeTrapping(procPdf, narrowOut, oNarrow, narrowPlan, nullptr, {}, {}, nullptr, &err));
        CHECK(!checkTrapping(procPdf, narrowOut, o, goodPlan, {}, {}, &err));

        // 3b. Review fault 2: writeTrapping MUST refuse a plan made with widthMm=0.05 when options say 0.15!
        {
            TrappingOptions o05 = o; o05.widthMm = 0.05;
            TrappingPlan plan05;
            CHECK(planTrapping(procPdf, o05, {}, {}, &plan05, &err));
            const std::string badWidthOut = nextOut("forged_plan05_opt15");
            const bool accepted = writeTrapping(procPdf, badWidthOut, o, plan05, nullptr, {}, {}, nullptr, &err);
            if (accepted) std::fprintf(stderr, "  FAULT 2: writeTrapping accepted widthMm=0.05 plan under options.widthMm=0.15!\n");
            CHECK(!accepted);
        }

        // 4. Trap in the wrong ink (Magenta instead of Yellow): Check 2/3 must refuse!
        TrappingPlan wrongInkPlan = goodPlan;
        int magIdx = -1;
        for (size_t i = 0; i < wrongInkPlan.inks.size(); ++i)
            if (wrongInkPlan.inks[i].kind == kInkMagenta) magIdx = static_cast<int>(i);
        // Add Magenta strip by writing a forged file directly.
        if (magIdx < 0) {
            const std::string magIn = pdfPage(
                "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
                "1 0 0 0 k " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
                "0 0.01 0 0 k " + rectPdf(1 * kMm, 1 * kMm, 1 * kMm, 1 * kMm) + "f", pw, ph);
            TrappingPlan gp;
            CHECK(planTrapping(magIn, o, {}, {}, &gp, &err));
            TrappingPlan wp = gp;
            int mi = -1;
            for (size_t i = 0; i < wp.inks.size(); ++i)
                if (wp.inks[i].kind == kInkMagenta) mi = static_cast<int>(i);
            REQUIRE(mi >= 0);
            for (auto& st : wp.strips) st.inkIndex = mi;
            const std::string wrongOut = nextOut("forged_wrong_ink");
            CHECK(writeTrapping(magIn, wrongOut, o, wp, nullptr, {}, {}, nullptr, &err));
            CHECK(!checkTrapping(magIn, wrongOut, o, gp, {}, {}, &err));
        }
    }
}

void reviewFaultTests() {
    const double pw = 60 * kMm, ph = 40 * kMm;
    TrappingOptions o;
    o.widthMm = 0.15;
    std::string err;

    // Fault 1: Whole-word ink exclusion matching + never exclude process inks.
    curTest = "TR-review-ink-names";
    CHECK(!isTrapExcludedInkName("Black"));
    CHECK(!isTrapExcludedInkName("Cyan"));
    CHECK(!isTrapExcludedInkName("Magenta"));
    CHECK(!isTrapExcludedInkName("Yellow"));
    CHECK(!isTrapExcludedInkName("Metallic Gold"));
    CHECK(!isTrapExcludedInkName("Gallery Red"));
    CHECK(isTrapExcludedInkName("Opaque White"));
    CHECK(isTrapExcludedInkName("Die Cut"));
    CHECK(isTrapExcludedInkName("All"));
    CHECK(isTrapExcludedInkName("None"));
    CHECK(!isTrapExcludedInkName("All Over Blue"));
    CHECK(!isTrapExcludedInkName("None Such Red"));
    // Yellow next to Black MUST be trapped!
    {
        TrappingPlan p;
        const std::string ybPdf = pdfPage(
            "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
            "0 0 0 1 k " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f", pw, ph);
        CHECK(planTrapping(ybPdf, o, {}, {}, &p, &err));
        if (p.pairs.empty() || p.strips.empty())
            std::fprintf(stderr, "  FAULT 1: Yellow next to Black produced pairs=%zu strips=%zu\n", p.pairs.size(), p.strips.size());
        CHECK(!p.pairs.empty() && !p.strips.empty());
    }

    // Fault 3: Two touching flat rectangles drawn ON TOP of a full-page image MUST still be trapped.
    curTest = "TR-review-flat-over-image";
    {
        const std::string overImg = pdfPage(
            "q " + num(pw) + "0 0 " + num(ph) + "0 0 cm BI /W 2 /H 1 /CS /DeviceCMYK /BPC 8 /F /AHx ID 3333000000333300> EI Q "
            "0 0 1 0 k " + rectPdf(10 * kMm, 8 * kMm, 20 * kMm, 24 * kMm) + "f "
            "1 0 0 0 k " + rectPdf(30 * kMm, 8 * kMm, 20 * kMm, 24 * kMm) + "f",
            pw, ph);
        TrappingPlan p;
        CHECK(planTrapping(overImg, o, {}, {}, &p, &err));
        if (p.pairs.empty() || p.strips.empty())
            std::fprintf(stderr, "  FAULT 3: flat rects over image gave pairs=%zu strips=%zu skippedNonFlat=%d\n",
                         p.pairs.size(), p.strips.size(), p.skippedNonFlatCount);
        CHECK(!p.pairs.empty() && !p.strips.empty());
    }

    // Fault 4: Thin part MUST be counted and marked even when the SAME colour has a wide area in the same tile.
    curTest = "TR-review-thin-with-wide";
    {
        const std::string mixedThin = pdfPage(
            "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 50 * kMm, 30 * kMm) + "f "
            "1 0 0 0 k " + rectPdf(10 * kMm, 10 * kMm, 15 * kMm, 15 * kMm) + "f "   // wide cyan block
            "1 0 0 0 k " + rectPdf(35 * kMm, 10 * kMm, 0.2 * kMm, 15 * kMm) + "f", // thin cyan line (< 3*0.15 mm)
            pw, ph);
        TrappingPlan p;
        CHECK(planTrapping(mixedThin, o, {}, {}, &p, &err));
        if (p.skippedThinCount == 0 || p.skippedThinRects.empty())
            std::fprintf(stderr, "  FAULT 4: thin line with wide block gave skippedThinCount=%d rects=%zu\n",
                         p.skippedThinCount, p.skippedThinRects.size());
        CHECK(!p.strips.empty());         // wide block still trapped!
        CHECK(p.skippedThinCount > 0);    // thin line STILL counted!
        CHECK(!p.skippedThinRects.empty());
        // Fault 7: pair MUST remain active since the wide block IS trapped!
        CHECK(!p.pairs.empty() && p.pairs[0].active);
    }

    // Fault 5: Circle & square on a flat field with fractional-pixel edges: ZERO gap between spreading shape and trap.
    curTest = "TR-review-no-gap-fractional";
    {
        const double cx = 20.13 * kMm, cy = 20.07 * kMm, r = 10.0 * kMm;
        const double k = 0.5522847498 * r;
        const std::string circle =
            num(cx + r) + num(cy) + "m " +
            num(cx + r) + num(cy + k) + num(cx + k) + num(cy + r) + num(cx) + num(cy + r) + "c " +
            num(cx - k) + num(cy + r) + num(cx - r) + num(cy + k) + num(cx - r) + num(cy) + "c " +
            num(cx - r) + num(cy - k) + num(cx - k) + num(cy - r) + num(cx) + num(cy - r) + "c " +
            num(cx + k) + num(cy - r) + num(cx + r) + num(cy - k) + num(cx + r) + num(cy) + "c h f ";
        const std::string fracPdf = pdfPage(
            "1 0 0 0 k " + rectPdf(2 * kMm, 2 * kMm, 56 * kMm, 36 * kMm) + "f "
            "0 0 1 0 k " + circle +
            "0 0 1 0 k " + rectPdf(35.17 * kMm, 10.23 * kMm, 15.0 * kMm, 15.0 * kMm) + "f",
            pw, ph);
        TrappingPlan p;
        writeAndVerify(fracPdf, o, &p, "frac_circle_sq");
    }

    // Second review fault 1: Two plain touching rectangles & square inside a field give 0 skipped thin edges.
    // A real 0.3 mm line (< 3 * 0.15 mm) MUST still be counted and marked.
    curTest = "TR-r2-no-false-corner-skip";
    {
        const std::string twoRects = pdfPage(
            "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f "
            "1 0 0 0 k " + rectPdf(25 * kMm, 5 * kMm, 20 * kMm, 25 * kMm) + "f", pw, ph);
        TrappingPlan p1;
        CHECK(planTrapping(twoRects, o, {}, {}, &p1, &err));
        if (p1.skippedThinCount != 0)
            std::fprintf(stderr, "  R2-1 two rects: skippedThinCount=%d (expected 0)\n", p1.skippedThinCount);
        CHECK(p1.skippedThinCount == 0 && p1.skippedThinRects.empty());

        const std::string sqInField = pdfPage(
            "1 0 0 0 k " + rectPdf(5 * kMm, 5 * kMm, 50 * kMm, 30 * kMm) + "f "
            "0 0 1 0 k " + rectPdf(20 * kMm, 12 * kMm, 20 * kMm, 16 * kMm) + "f", pw, ph);
        TrappingPlan p2;
        CHECK(planTrapping(sqInField, o, {}, {}, &p2, &err));
        if (p2.skippedThinCount != 0)
            std::fprintf(stderr, "  R2-1 sq in field: skippedThinCount=%d (expected 0)\n", p2.skippedThinCount);
        CHECK(p2.skippedThinCount == 0 && p2.skippedThinRects.empty());

        // Real 0.3 mm line MUST still be counted and marked.
        const std::string realThin = pdfPage(
            "0 0 1 0 k " + rectPdf(5 * kMm, 5 * kMm, 50 * kMm, 30 * kMm) + "f "
            "1 0 0 0 k " + rectPdf(25 * kMm, 10 * kMm, 0.3 * kMm, 18 * kMm) + "f", pw, ph);
        TrappingPlan p3;
        CHECK(planTrapping(realThin, o, {}, {}, &p3, &err));
        CHECK(p3.skippedThinCount > 0 && !p3.skippedThinRects.empty());
    }

    // Second review fault 3: NO ink added on white paper where spreading shape touches paper.
    curTest = "TR-r2-no-ink-on-paper";
    {
        const std::string twoRects = pdfPage(
            "0 0 1 0 k " + rectPdf(10 * kMm, 10 * kMm, 15 * kMm, 15 * kMm) + "f "
            "1 0 0 0 k " + rectPdf(25 * kMm, 10 * kMm, 15 * kMm, 15 * kMm) + "f", pw, ph);
        TrappingPlan p;
        const std::string out = nextOut("r2_paper");
        CHECK(planTrapping(twoRects, o, {}, {}, &p, &err));
        CHECK(writeTrapping(twoRects, out, o, p, nullptr, {}, {}, nullptr, &err));
        // Sample paper 1 px (0.021 mm) outside the LEFT edge of Yellow (x = 10 mm -> 9.979 mm, y = 17.5 mm).
        PdfSeparationEngine eng;
        CHECK(eng.loadDocument(out, &err));
        const double scale = 1200.0 / 72.0;
        PageSeparation tile;
        CHECK(eng.extractRegionKeepingPage(0, static_cast<float>(9.5 * kMm), static_cast<float>(16.0 * kMm),
                                           static_cast<float>(10.5 * kMm), static_cast<float>(19.0 * kMm),
                                           static_cast<float>(scale), &tile, &err, RenderUsage::Print));
        int yellowIdx = -1;
        for (size_t i = 0; i < tile.planes.size(); ++i)
            if (tile.planes[i].kind == kInkYellow) yellowIdx = static_cast<int>(i);
        REQUIRE(yellowIdx >= 0);
        // Column at x = 9.95 mm (pure paper, 0.05 mm left of Yellow edge) and x = 9.97 mm (~1 px left) must be 0.
        const int checkX = static_cast<int>((9.97 - 9.5) * kMm * scale);
        const int midY = tile.heightPx / 2;
        const uint8_t yPaper = tile.planes[yellowIdx].pixels[static_cast<size_t>(midY) * tile.widthPx + checkX];
        if (yPaper > 0) std::fprintf(stderr, "  R2-3 ink leaked onto paper: Yellow=%u at 9.97 mm\n", yPaper);
        CHECK(yPaper == 0);
    }

    // Second review fault 4: Square knocked out of a field has no corner notch where trap fails to meet shape.
    curTest = "TR-r2-corner-notch";
    {
        // Yellow square inside Cyan field: check that at the top-left corner diagonal inside Cyan,
        // Yellow trap is present right up to the corner.
        const std::string sqInField = pdfPage(
            "1 0 0 0 k " + rectPdf(5 * kMm, 5 * kMm, 50 * kMm, 30 * kMm) + "f "
            "0 0 1 0 k " + rectPdf(20 * kMm, 12 * kMm, 20 * kMm, 16 * kMm) + "f", pw, ph);
        TrappingPlan p;
        const std::string out = nextOut("r2_corner");
        CHECK(planTrapping(sqInField, o, {}, {}, &p, &err));
        CHECK(writeTrapping(sqInField, out, o, p, nullptr, {}, {}, nullptr, &err));
        PdfSeparationEngine eng;
        CHECK(eng.loadDocument(out, &err));
        const double scale = 1200.0 / 72.0;
        // View top-left corner of Yellow square: x=20 mm, y = ph - (12+16) = 12 mm.
        const double bx0 = 19.0 * kMm, by0 = 11.0 * kMm, bx1 = 21.0 * kMm, by1 = 13.0 * kMm;
        PageSeparation tile;
        CHECK(eng.extractRegionKeepingPage(0, static_cast<float>(bx0), static_cast<float>(by0),
                                           static_cast<float>(bx1), static_cast<float>(by1),
                                           static_cast<float>(scale), &tile, &err, RenderUsage::Print));
        int yellowIdx = -1;
        for (size_t i = 0; i < tile.planes.size(); ++i)
            if (tile.planes[i].kind == kInkYellow) yellowIdx = static_cast<int>(i);
        REQUIRE(yellowIdx >= 0);
        // Check diagonal pixel 0.06 mm outside the corner tip (x=19.94, y=11.94 -> dist = 0.085 mm < 0.15 mm).
        const int cx = static_cast<int>((19.94 * kMm - bx0) * scale);
        const int cy = static_cast<int>((11.94 * kMm - by0) * scale);
        const uint8_t yCorner = tile.planes[yellowIdx].pixels[static_cast<size_t>(cy) * tile.widthPx + cx];
        if (yCorner < 200) std::fprintf(stderr, "  R2-4 corner notch: Yellow=%u at diagonal 0.085 mm\n", yCorner);
        CHECK(yCorner >= 200);
    }
}

void benchmarkFull(const char* label, double wMm, double hMm) {
    curTest = label;
    const double pw = wMm * kMm, ph = hMm * kMm;
    const std::string pdf = pdfPage(
        "0 0 1 0 k " + rectPdf(10 * kMm, 10 * kMm, (wMm * 0.45) * kMm, (hMm - 20) * kMm) + "f "
        "1 0 0 0 k " + rectPdf((10 + wMm * 0.45) * kMm, 10 * kMm, (wMm * 0.45) * kMm, (hMm - 20) * kMm) + "f "
        "0 1 0 0 k " + rectPdf(20 * kMm, 20 * kMm, 30 * kMm, 30 * kMm) + "f",
        pw, ph);
    TrappingOptions o;
    o.widthMm = 0.15;
    TrappingPlan plan;
    std::string err;
    const auto t0 = std::chrono::steady_clock::now();
    const bool okP = planTrapping(pdf, o, {}, {}, &plan, &err);
    const double planSecs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(okP);
    const std::string out = nextOut(label);
    const bool okW = okP && writeTrapping(pdf, out, o, plan, nullptr, {}, {}, nullptr, &err);
    if (!okW) std::fprintf(stderr, "  %s write FAIL: %s\n", label, err.c_str());
    CHECK(okW);
    const double totalSecs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    double peakMb = 0;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        peakMb = pmc.PeakWorkingSetSize / (1024.0 * 1024.0);
#endif
    std::printf("%s (%.0f x %.0f mm @ 1200 ppi plan=%.2f s, total=%.2f s), peak RSS %.1f MB\n",
                label, wMm, hMm, planSecs, totalSecs, peakMb);
}

}  // namespace

int main() {
    allAcceptanceTests();
    reviewFaultTests();
    benchmarkFull("bench_200x150", 200.0, 150.0);
    benchmarkFull("bench_400x400", 400.0, 400.0);
    std::printf(failures ? "%d checks failed\n" : "All trapping checks passed\n", failures);
    return failures ? 1 : 0;
}
