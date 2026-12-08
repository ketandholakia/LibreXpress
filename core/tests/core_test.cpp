// Qt-free tests for the desktop core. Builds with or without MuPDF.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <chrono>
#include <filesystem>

#include "ColorManagement.h"
#include "ColorReplace.h"
#include "Fixups.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"
#include "PlateCompositor.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "PreflightReport.h"
#include "PageBoxes.h"
#include "TextOutline.h"
#include "SpotPlateCompare.h"
#include "PlateRegionCompare.h"

using namespace pdffix;

static int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

static InkPlane makePlane(InkKind kind, const char* name, RgbF solid, std::vector<uint8_t> px) {
    InkPlane p;
    p.kind = kind;
    p.name = name;
    p.rgb = solid;
    p.pixels = std::move(px);
    return p;
}

// 3 x 1 page. Pixel 0: nothing. Pixel 1: 100% C. Pixel 2: 100% C + 100% M.
static PageSeparation makePage() {
    PageSeparation page;
    page.widthPx = 3;
    page.heightPx = 1;
    page.pageWidthPt = 3.f;
    page.pageHeightPt = 1.f;
    page.planes.push_back(makePlane(kInkCyan, "Cyan", {0.f, 1.f, 1.f}, {0, 255, 255}));
    page.planes.push_back(makePlane(kInkMagenta, "Magenta", {1.f, 0.f, 1.f}, {0, 0, 255}));
    page.planes.push_back(makePlane(kInkYellow, "Yellow", {1.f, 1.f, 0.f}, {0, 0, 0}));
    page.planes.push_back(makePlane(kInkBlack, "Black", {0.05f, 0.05f, 0.05f}, {0, 0, 0}));
    page.planes.push_back(
        makePlane(kInkSpot, "PANTONE 485 C", {0.86f, 0.16f, 0.1f}, {0, 0, 0}));
    return page;
}

static void testPlateRegionComparison() {
    auto before = makePage();
    auto after = before;
    after.widthPx = 5;
    after.heightPx = 1;
    for (auto& plane : after.planes) {
        plane.pixels = {253, plane.pixels[0], plane.pixels[1], plane.pixels[2], 197};
    }
    auto same = comparePlateRegions(before, {0, 0, 3, 1}, after, {1, 0, 3, 1}, 0);
    CHECK(same.comparable && same.worstDiffPercent == 0.f);
    auto changed = comparePlateRegions(before, {0, 0, 3, 1}, after, {0, 0, 3, 1}, 0);
    CHECK(changed.comparable && changed.worstDiffPercent > 0.f);
    CHECK(!comparePlateRegions(before, {0, 0, 4, 1}, after, {1, 0, 4, 1}, 0).comparable);
}

static void testMirroredRegionComparison() {
    // One plane, asymmetric pixels so every flip direction is observable.
    PageSeparation render;
    render.widthPx = 4;
    render.heightPx = 2;
    render.pageWidthPt = 4.f;
    render.pageHeightPt = 2.f;
    render.planes.push_back(makePlane(kInkCyan, "Cyan", {0.f, 1.f, 1.f}, {10, 20, 30, 40,
                                                                          1, 2, 3, 4}));
    // flipX of the left half {10,20} equals the right half {30,40} reversed only
    // when the halves mirror each other; first prove a mismatch reports a diff.
    auto mismatch = compareMirroredPlateRegions(render, {0, 0, 2, 1}, {2, 0, 2, 1}, true, false, 0);
    CHECK(mismatch.comparable && mismatch.worstDiffPercent > 0.f);
    // Symmetric render: identical rows {30,40,40,30} — flipX of {30,40} equals
    // {40,30} and flipY of the top row equals the bottom row.
    render.planes[0].pixels = {30, 40, 40, 30, 30, 40, 40, 30};
    auto flipX = compareMirroredPlateRegions(render, {0, 0, 2, 1}, {2, 0, 2, 1}, true, false, 0);
    CHECK(flipX.comparable && flipX.worstDiffPercent == 0.f);
    // flipY: top row mirrored equals the bottom row.
    auto flipY = compareMirroredPlateRegions(render, {0, 0, 4, 1}, {0, 1, 4, 1}, false, true, 0);
    CHECK(flipY.comparable && flipY.worstDiffPercent == 0.f);
    // flipXY: pixel {0,0} mirrored equals pixel {3,1}.
    auto flipXY = compareMirroredPlateRegions(render, {0, 0, 1, 1}, {3, 1, 1, 1}, true, true, 0);
    CHECK(flipXY.comparable && flipXY.worstDiffPercent == 0.f);
    // Asymmetric bottom row still mismatches under flipY.
    render.planes[0].pixels = {30, 40, 40, 30, 1, 2, 3, 4};
    CHECK(compareMirroredPlateRegions(render, {0, 0, 4, 1}, {0, 1, 4, 1}, false, true, 0)
              .worstDiffPercent > 0.f);
    // Without flips it degenerates to the plain region compare.
    auto plain = compareMirroredPlateRegions(render, {0, 0, 2, 1}, {0, 0, 2, 1}, false, false, 0);
    CHECK(plain.comparable && plain.worstDiffPercent == 0.f);
    // Size and bounds validation still applies.
    CHECK(!compareMirroredPlateRegions(render, {0, 0, 2, 1}, {2, 0, 3, 1}, true, false, 0).comparable);
    CHECK(!compareMirroredPlateRegions(render, {0, 0, 2, 2}, {3, 0, 2, 2}, true, false, 0).comparable);
}

static void testCompositeBasic() {
    PageSeparation page = makePage();
    std::vector<PlateState> states(page.planes.size());
    auto styles = makePlateStyles(page, states);

    uint8_t out[3 * 4] = {};
    CHECK(compositeRgba(page, styles, CompositeOptions{}, out, sizeof(out)));
    CHECK(out[0] == 255 && out[1] == 255 && out[2] == 255 && out[3] == 255);  // paper
    CHECK(out[4] == 0 && out[5] == 255 && out[6] == 255);                      // cyan
    CHECK(out[8] == 0 && out[9] == 0 && out[10] == 255);                       // blue overprint
}

static void testHideAndSolo() {
    PageSeparation page = makePage();
    std::vector<PlateState> states(page.planes.size());
    states[1].visible = false;  // hide magenta
    auto styles = makePlateStyles(page, states);
    CHECK(!styles[1].enabled);

    uint8_t out[12] = {};
    CHECK(compositeRgba(page, styles, CompositeOptions{}, out, sizeof(out)));
    CHECK(out[8] == 0 && out[9] == 255 && out[10] == 255);  // only cyan remains

    // Solo magenta: cyan must vanish even though it is "visible".
    states[1].visible = true;
    states[1].solo = true;
    styles = makePlateStyles(page, states);
    CHECK(!styles[0].enabled && styles[1].enabled);
    CHECK(compositeRgba(page, styles, CompositeOptions{}, out, sizeof(out)));
    CHECK(out[4] == 255 && out[5] == 255 && out[6] == 255);  // cyan-only pixel is blank
    CHECK(out[8] == 255 && out[9] == 0 && out[10] == 255);   // magenta only
}

static void testTacHighlight() {
    PageSeparation page = makePage();
    // Make pixel 2 a 400% rich black build.
    page.planes[2].pixels[2] = 255;
    page.planes[3].pixels[2] = 255;
    std::vector<PlateState> states(page.planes.size());
    states[0].visible = false;  // TAC must ignore visibility
    auto styles = makePlateStyles(page, states);

    CompositeOptions opt;
    opt.tacThresholdPercent = 300.f;
    opt.highlightStrength = 1.f;
    uint8_t out[12] = {};
    CHECK(compositeRgba(page, styles, opt, out, sizeof(out)));
    CHECK(out[8] == 255 && out[9] == 46 && out[10] == 115);  // highlight colour
    CHECK(!(out[4] == 255 && out[5] == 46));                 // pixel 1 is only 100%
}

static void testBadInput() {
    PageSeparation page = makePage();
    std::vector<PlateState> states(page.planes.size());
    auto styles = makePlateStyles(page, states);
    uint8_t out[12] = {};
    CHECK(!compositeRgba(page, styles, CompositeOptions{}, nullptr, 12));
    CHECK(!compositeRgba(page, styles, CompositeOptions{}, out, 8));  // stride too small
    styles.pop_back();
    CHECK(!compositeRgba(page, styles, CompositeOptions{}, out, 12));
}

static void testWireFormat() {
    PageSeparation page = makePage();
    std::vector<uint8_t> wire = page.toWireFormat();
    CHECK(wire.size() > 24);
    CHECK(wire[0] == 'P' && wire[1] == 'D' && wire[2] == 'F' && wire[3] == 'X');
    CHECK(wire[7] == 1);  // version 1, big-endian
}

static void testLabAnalytic() {
    RgbF white = labToSrgbAnalytic({100.f, 0.f, 0.f});
    RgbF black = labToSrgbAnalytic({0.f, 0.f, 0.f});
    CHECK(white.r > 0.99f && white.g > 0.99f && white.b > 0.99f);
    CHECK(black.r < 0.01f && black.g < 0.01f && black.b < 0.01f);
}

static void testEngineWithoutDocument() {
    PdfSeparationEngine engine;
    CHECK(engine.pageCount() == 0);
    PageSeparation page;
    std::string err;
    CHECK(!engine.extractPage(0, 800, &page, &err));
    CHECK(!err.empty());
    InkSample sample;
    CHECK(!engine.sampleInk(0, 0, 0, false, &sample));

    std::string openErr;
    CHECK(!engine.loadDocument("this-file-does-not-exist.pdf", &openErr));
    CHECK(!openErr.empty());
}


// ---------------------------------------------------------------------------
// Object model
// ---------------------------------------------------------------------------

static ObjColor cmyk(float c, float m, float y, float k) {
    ObjColor col;
    col.present = true;
    col.kind = ColorSpaceKind::Cmyk;
    col.csName = "DeviceCMYK";
    col.comps = {c, m, y, k};
    return col;
}

static ObjColor spot(const char* name, float tint) {
    ObjColor col;
    col.present = true;
    col.kind = ColorSpaceKind::Separation;
    col.csName = "Separation";
    col.colorants = {name};
    col.comps = {tint};
    col.hasCmyk = true;
    col.cmyk[0] = 0.f;
    col.cmyk[1] = 0.91f;
    col.cmyk[2] = 0.76f;
    col.cmyk[3] = 0.f;
    return col;
}

static PolyLine rect(float x0, float y0, float x1, float y1, bool clockwise = true) {
    PolyLine p;
    p.closed = true;
    if (clockwise) {
        p.pts = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    } else {
        p.pts = {{x0, y0}, {x0, y1}, {x1, y1}, {x1, y0}};
    }
    return p;
}

static PageObject pathObject(float x0, float y0, float x1, float y1) {
    PageObject o;
    o.kind = ObjKind::Path;
    o.x0 = x0;
    o.y0 = y0;
    o.x1 = x1;
    o.y1 = y1;
    return o;
}

static void testHitTest() {
    PageObjects page;
    // 0: filled square 10..50, cyan
    PageObject a = pathObject(10, 10, 50, 50);
    a.fill = cmyk(1, 0, 0, 0);
    a.polys.push_back(rect(10, 10, 50, 50));
    // 1: overlapping filled square 30..70, spot (on top)
    PageObject b = pathObject(30, 30, 70, 70);
    b.fill = spot("PANTONE 485 C", 1.f);
    b.polys.push_back(rect(30, 30, 70, 70));
    // 2: horizontal stroke at y = 90, 2 pt wide
    PageObject c = pathObject(10, 89, 60, 91);
    c.stroke = cmyk(0, 0, 0, 1);
    c.strokeWidthPt = 2.f;
    PolyLine line;
    line.pts = {{10, 90}, {60, 90}};
    c.polys.push_back(line);
    // 3: donut: outer + inner square, same orientation (nonzero fills the hole)
    PageObject d = pathObject(100, 100, 200, 200);
    d.fill = cmyk(0, 1, 0, 0);
    d.polys.push_back(rect(100, 100, 200, 200));
    d.polys.push_back(rect(130, 130, 170, 170));
    // 4: same donut but even-odd (hole is empty)
    PageObject e = d;
    e.evenOdd = true;
    e.fill = cmyk(0, 0, 1, 0);
    e.x0 = 300; e.x1 = 400;
    e.polys.clear();
    e.polys.push_back(rect(300, 100, 400, 200));
    e.polys.push_back(rect(330, 130, 370, 170));
    page.objects = {a, b, c, d, e};

    CHECK(hitTest(page, 20, 20, 0.5f) == 0);          // only the first square
    CHECK(hitTest(page, 40, 40, 0.5f) == 1);          // overlap: topmost wins
    CHECK(hitTest(page, 250, 250, 0.5f) == -1);       // blank page area
    CHECK(hitTest(page, 30, 90.8f, 0.5f) == 2);       // on the stroke (within half width)
    CHECK(hitTest(page, 30, 93.5f, 0.5f) == -1);      // beside the stroke
    CHECK(hitTest(page, 150, 150, 0.5f) == 3);        // nonzero: hole is filled
    CHECK(hitTest(page, 350, 150, 0.5f) == -1);       // even-odd: hole is empty
    CHECK(hitTest(page, 310, 110, 0.5f) == 4);        // even-odd: ring is hit
    CHECK(hitTest(page, 52.0f, 20, 3.0f) == 0);       // tolerance reaches just outside the edge

    std::vector<int> all = hitTestAll(page, 40, 40, 0.5f);
    CHECK(all.size() == 2 && all[0] == 1 && all[1] == 0);
}

static void testSameColorAndTable() {
    PageObjects page;
    PageObject a = pathObject(0, 0, 10, 10);
    a.fill = cmyk(0, 0.91f, 0.76f, 0);
    a.stroke = cmyk(0, 0, 0, 1);
    PageObject b = pathObject(20, 0, 30, 10);
    b.fill = cmyk(0.0004f, 0.9102f, 0.7599f, 0);  // within 0.5 %, same 0.1 % bucket
    PageObject c = pathObject(40, 0, 50, 10);
    c.fill = spot("PANTONE 485 C", 1.f);
    c.stroke = cmyk(0, 0, 0, 1);
    PageObject d = pathObject(60, 0, 70, 10);
    d.fill = spot("PANTONE 300 C", 1.f);
    page.objects = {a, b, c, d};

    CHECK(sameColor(a.fill, b.fill, 0.005f));
    CHECK(!sameColor(a.fill, b.fill, 0.0001f));
    CHECK(!sameColor(c.fill, d.fill, 0.5f));  // different colorants never match
    CHECK(!sameColor(a.fill, c.fill, 0.5f));  // different families never match
    CHECK(!sameColor(a.fill, ObjColor{}, 0.5f));

    std::vector<int> fills = selectSameColor(page, page.objects[0], ColorRole::Fill, 0.005f);
    CHECK(fills.size() == 2 && fills[0] == 0 && fills[1] == 1);
    std::vector<int> strokes = selectSameColor(page, page.objects[0], ColorRole::Stroke, 0.005f);
    CHECK(strokes.size() == 2 && strokes[0] == 0 && strokes[1] == 2);
    CHECK(selectSameColor(page, page.objects[1], ColorRole::Stroke, 0.005f).empty());

    std::vector<ColorUsage> table = buildColorTable(page);
    CHECK(table.size() == 4);
    // Most used first: black stroke is used twice.
    CHECK(table[0].total() == 2);
    int totalUses = 0;
    for (const ColorUsage& u : table) totalUses += u.total();
    CHECK(totalUses == 6);  // 4 fills + 2 strokes
}

static void testDescribe() {
    CHECK(describeColor(cmyk(0, 0.91f, 0.76f, 0)) == "CMYK 0/91/76/0");
    CHECK(describeColor(cmyk(0, 0, 0, 1)) == "CMYK 0/0/0/100");
    CHECK(describeColor(ObjColor{}) == "none");

    const std::string s = describeColor(spot("PANTONE 485 C", 1.f));
    CHECK(s == "Spot \"PANTONE 485 C\" 100%  (~CMYK 0/91/76/0)");

    ObjColor gray;
    gray.present = true;
    gray.kind = ColorSpaceKind::Gray;
    gray.csName = "DeviceGray";
    gray.comps = {0.f};
    CHECK(describeColor(gray) == "Gray K 100%");

    ObjColor rgb;
    rgb.present = true;
    rgb.kind = ColorSpaceKind::Rgb;
    rgb.csName = "DeviceRGB";
    rgb.comps = {1.f, 0.f, 0.5f};
    CHECK(describeColor(rgb) == "RGB 255/0/128");

    PageObject o = pathObject(0, 0, 1, 1);
    o.fill = cmyk(0, 0, 0, 1);
    o.overprint = true;
    CHECK(describeObject(o) == "Path  Fill: CMYK 0/0/0/100  [overprint]");
}

static void testScanWithoutDocument() {
    PdfSeparationEngine engine;
    PageObjects objects;
    std::string err;
    CHECK(!engine.scanObjects(0, &objects, &err));
    CHECK(!err.empty());
}

static void testReplaceRules() {
    ReplaceRule exact;
    exact.source = cmyk(0, 0.91f, 0.76f, 0);
    exact.cmyk[0] = 0.f; exact.cmyk[1] = 1.f; exact.cmyk[2] = 1.f; exact.cmyk[3] = 0.f;

    ReplaceRule spotAnyTint;
    spotAnyTint.mode = ReplaceRule::Mode::ConvertToCmyk;
    spotAnyTint.anyTint = true;
    spotAnyTint.source = spot("PANTONE 485 C", 1.f);

    ReplaceRule allSpots;
    allSpots.mode = ReplaceRule::Mode::ConvertToCmyk;
    allSpots.anySpot = true;

    std::vector<ReplaceRule> rules = {exact, spotAnyTint, allSpots};

    // exact CMYK match (within tolerance)
    CHECK(firstMatchingRule(rules, cmyk(0.001f, 0.912f, 0.759f, 0)) == &rules[0]);
    CHECK(firstMatchingRule(rules, cmyk(0.2f, 0.912f, 0.759f, 0)) == nullptr);
    // the 485 spot at any tint hits the specific rule, other spots fall through to "all spots"
    CHECK(firstMatchingRule(rules, spot("PANTONE 485 C", 0.4f)) == &rules[1]);
    CHECK(firstMatchingRule(rules, spot("PANTONE 300 C", 1.f)) == &rules[2]);
    // a missing colour never matches
    CHECK(firstMatchingRule(rules, ObjColor{}) == nullptr);
    // process colours are not "spots"
    CHECK(firstMatchingRule({allSpots}, cmyk(0, 0, 0, 1)) == nullptr);

    CHECK(describeRule(exact) == "CMYK 0/91/76/0  ->  CMYK 0/100/100/0");
    CHECK(describeRule(allSpots) == "All spot colors  ->  CMYK (from the spot alternate)");
    CHECK(describeRule(spotAnyTint) ==
          "Spot \"PANTONE 485 C\" (any tint)  ->  CMYK (from the spot alternate)");
}

static void testReplaceFileErrors() {
    ReplaceStats stats;
    std::string err;
    std::vector<ReplaceRule> rules(1);
    rules[0].source = cmyk(0, 0, 0, 1);
    CHECK(!replaceColorsInFile("this-file-does-not-exist.pdf", "out.pdf", rules, -1, &stats, &err));
    CHECK(!err.empty());
    CHECK(!replaceColorsInFile("a.pdf", "a.pdf", rules, -1, &stats, &err));  // same in/out
    CHECK(!replaceColorsInFile("a.pdf", "b.pdf", {}, -1, &stats, &err));      // no rules
}


static ObjColor rgbColor(float r, float g, float b) {
    ObjColor col;
    col.present = true;
    col.kind = ColorSpaceKind::Rgb;
    col.comps = {r, g, b};
    col.hasCmyk = true;
    col.cmyk[3] = 0.1f;
    return col;
}

static const PreflightFinding* findCode(const std::vector<PreflightFinding>& v, const char* code) {
    for (const PreflightFinding& f : v) if (f.code == code) return &f;
    return nullptr;
}

static void testPreflight() {
    CHECK(std::fabs(colorTacPercent(cmyk(1, 1, 1, 1)) - 400.f) < 0.01f);
    CHECK(colorTacPercent(spot("PANTONE 485 C", 1.f)) < 0.f);
    CHECK(colorTacPercent(ObjColor()) < 0.f);
    CHECK(std::fabs(colorTacPercent(rgbColor(0, 0, 0)) - 10.f) < 0.01f);

    PageObjects page;
    PageObject a;  // heavy ink
    a.id = 0; a.fill = cmyk(1, 1, 1, 0.8f);
    PageObject b;  // RGB fill
    b.id = 1; b.fill = rgbColor(1, 0, 0);
    PageObject c;  // hairline stroke
    c.id = 2; c.stroke = cmyk(0, 0, 0, 1); c.strokeWidthPt = 0.f;
    PageObject d;  // low-res RGB image
    d.id = 3; d.kind = ObjKind::Image; d.imageColorspace = "DeviceRGB"; d.imagePpiX = 72; d.imagePpiY = 72;
    PageObject e;  // small rich-black text
    e.id = 4; e.kind = ObjKind::Text; e.fill = cmyk(0.6f, 0.4f, 0.4f, 1); e.y0 = 0; e.y1 = 8;
    PageObject f;  // white overprint
    f.id = 5; f.fill = cmyk(0, 0, 0, 0); f.overprint = true;
    PageObject g1, g2;  // spots
    g1.id = 6; g1.fill = spot("PANTONE 485 C", 1.f);
    g2.id = 7; g2.fill = spot("PANTONE 485 C", 0.5f);
    page.objects = {a, b, c, d, e, f, g1, g2};

    PreflightLimits lim;
    std::vector<PreflightFinding> r = runPreflight(page, lim);
    CHECK(!r.empty());
    CHECK(r[0].severity == Severity::Error && r[0].code == "white-overprint");
    CHECK(findCode(r, "tac") && findCode(r, "tac")->objectIds.size() == 1);  // only a (380%)
    CHECK(findCode(r, "rgb-color") && findCode(r, "rgb-color")->objectIds.size() == 1);
    CHECK(findCode(r, "rgb-image"));
    CHECK(findCode(r, "low-res-image"));
    CHECK(findCode(r, "hairline") && findCode(r, "hairline")->objectIds.size() == 1);
    CHECK(findCode(r, "rich-black-text"));
    const PreflightFinding* sp = findCode(r, "spot-color");
    CHECK(sp && sp->objectIds.size() == 2);
    CHECK(r.back().severity == Severity::Info);
    for (size_t i = 1; i < r.size(); ++i) CHECK(r[i - 1].severity >= r[i].severity);

    // Relaxed limits remove the findings.
    lim.maxTacPercent = 500; lim.minLineWidthPt = 0; lim.minImagePpi = 50; lim.flagRgb = false;
    r = runPreflight(page, lim);
    CHECK(!findCode(r, "tac") && !findCode(r, "hairline") && !findCode(r, "low-res-image"));
    CHECK(!findCode(r, "rgb-color") && !findCode(r, "rgb-image"));

    PageObjects empty;
    CHECK(runPreflight(empty, PreflightLimits()).empty());
    CHECK(formatReport({}).find("No problems") != std::string::npos);
    CHECK(formatReport(runPreflight(page, PreflightLimits())).find("[ERROR]") == 0);
    PreflightProfile profile = labelFlexoProfile();
    profile.rules["tac"].enabled = false;
    profile.rules["rgb-color"].severity = Severity::Error;
    const auto profiled = runPreflight(page, profile);
    CHECK(!findCode(profiled, "tac"));
    CHECK(findCode(profiled, "rgb-color") && findCode(profiled, "rgb-color")->severity == Severity::Error);
    empty.truncated = true;
    CHECK(findCode(runPreflight(empty, PreflightLimits()), "incomplete-scan"));
}

static void testPreflightDocument() {
    PdfSeparationEngine engine;  // no document loaded
    PreflightLimits lim;
    int calls = 0;
    std::vector<PageReport> r = preflightDocument(engine, lim, nullptr, [&](int, int) { ++calls; });
    CHECK(r.empty() && calls == 0);
    std::atomic<bool> cancel(true);
    CHECK(preflightDocument(engine, lim, &cancel, nullptr).empty());

    std::vector<PageReport> pages(3);
    pages[0].pageIndex = 0; pages[0].scanned = true;
    pages[1].pageIndex = 1; pages[1].scanned = true;
    PreflightFinding f; f.severity = Severity::Warning; f.code = "tac"; f.message = "1 object exceeds 300% total ink";
    pages[1].findings.push_back(f);
    pages[2].pageIndex = 2; pages[2].scanned = false; pages[2].error = "boom";
    const std::string text = formatDocumentReport(pages);
    CHECK(text.find("Page 2\n  [WARN] 1 object exceeds") != std::string::npos);
    CHECK(text.find("Page 3: could not be checked (boom)") != std::string::npos);
    CHECK(text.find("1 page(s) without findings.") != std::string::npos);
    CHECK(text.find("Page 1") == std::string::npos);
    CHECK(formatDocumentReport({}).find("No pages") != std::string::npos);
}

static void testGeometryChecks() {
    PageGeometry g;
    g.available = true;
    g.hasTrim = true; g.hasBleed = true;
    float trim[4] = {100, 100, 500, 400};
    float bleed[4] = {97, 97, 503, 403};  // 3 pt: smaller than 3 mm
    for (int i = 0; i < 4; ++i) { g.trim[i] = trim[i]; g.bleed[i] = bleed[i]; }
    FontInfo a; a.name = "ABCDEF+Arial"; a.embedded = true;
    FontInfo b; b.name = "Helvetica"; b.embedded = false;
    FontInfo t3; t3.name = "T3"; t3.type3 = true; t3.embedded = true;
    g.fonts = {a, b, t3};

    PageObjects page;
    PageObject edge;   // touches the left trim edge, no bleed
    edge.id = 0; edge.fill = cmyk(0, 1, 1, 0); edge.x0 = 100; edge.x1 = 200; edge.y0 = 150; edge.y1 = 250;
    PageObject full;   // extends 10 pt into the bleed
    full.id = 1; full.fill = cmyk(1, 0, 0, 0); full.x0 = 90; full.x1 = 510; full.y0 = 90; full.y1 = 410;
    PageObject inner;  // well inside
    inner.id = 2; inner.fill = cmyk(0, 0, 0, 1); inner.x0 = 150; inner.x1 = 250; inner.y0 = 150; inner.y1 = 250;
    PageObject white;  // white at the edge is ignored
    white.id = 3; white.fill = cmyk(0, 0, 0, 0); white.x0 = 100; white.x1 = 150; white.y0 = 100; white.y1 = 150;
    page.objects = {edge, full, inner, white};

    PreflightLimits lim;
    std::vector<PreflightFinding> r = runPreflight(page, lim, &g);
    const PreflightFinding* font = findCode(r, "font-not-embedded");
    CHECK(font && font->severity == Severity::Error);
    CHECK(font && font->message.find("Helvetica") != std::string::npos);
    CHECK(font && font->message.find("Arial") == std::string::npos && font->message.find("T3") == std::string::npos);
    CHECK(findCode(r, "bleed-box-small"));
    // `edge` stops at the left trim edge, but `full` reaches 10 pt beyond it and spans
    // the edge object's extent, so the coverage-aware rule no longer reports it.
    CHECK(!findCode(r, "bleed-missing"));
    CHECK(!findCode(r, "no-trim-box") && !findCode(r, "no-bleed-box"));

    lim.minBleedPt = 0;  // bleed checks off
    r = runPreflight(page, lim, &g);
    CHECK(!findCode(r, "bleed-box-small") && !findCode(r, "bleed-missing"));
    CHECK(findCode(r, "font-not-embedded"));

    PageGeometry none; none.available = true;
    r = runPreflight(page, PreflightLimits(), &none);
    CHECK(findCode(r, "no-trim-box"));
    g.hasBleed = false;
    r = runPreflight(page, PreflightLimits(), &g);
    CHECK(findCode(r, "no-bleed-box") && !findCode(r, "bleed-box-small"));
    PageGeometry unavailable;  // e.g. not a PDF
    CHECK(!findCode(runPreflight(page, PreflightLimits(), &unavailable), "no-trim-box"));
    CHECK(!findCode(runPreflight(page, PreflightLimits(), nullptr), "no-trim-box"));
}

// Coverage-aware bleed-missing: an edge object that stops at a trim edge is fine when
// OTHER painting objects reach the required depth beyond that edge and cover its extent
// along the edge (what mirrored automatic-bleed copies do).
static void testBleedCoverage() {
    PageGeometry g;
    g.available = true;
    g.hasTrim = true; g.hasBleed = true;
    const float trim[4] = {100, 100, 500, 400};
    const float bleed[4] = {90, 90, 510, 410};  // 10 pt beyond trim: the box check passes
    for (int i = 0; i < 4; ++i) { g.trim[i] = trim[i]; g.bleed[i] = bleed[i]; }
    PreflightLimits lim;
    lim.minBleedPt = 10.f;  // round numbers: a cover must reach x0 <= 90.5 / x1 >= 509.5

    auto report = [&](const std::vector<PageObject>& objects) {
        PageObjects page;
        page.objects = objects;
        for (size_t i = 0; i < page.objects.size(); ++i) page.objects[i].id = static_cast<int>(i);
        return runPreflight(page, lim, &g);
    };
    auto edge = [&](float x0, float y0, float x1, float y1) {
        PageObject o = pathObject(x0, y0, x1, y1);
        o.fill = cmyk(0, 1, 1, 0);
        return o;
    };

    // Edge object on the left trim edge, short there only.
    // 1) Full-width covering objects: no finding.
    {
        std::vector<PageObject> objects = {edge(100, 150, 200, 250)};
        objects.push_back(edge(90, 90, 510, 410));  // full-bleed background
        CHECK(!findCode(report(objects), "bleed-missing"));
        // Same with two strips that together span the edge object's y extent.
        objects.resize(1);
        objects.push_back(edge(90, 140, 110, 200));
        objects.push_back(edge(90, 200, 110, 260));
        CHECK(!findCode(report(objects), "bleed-missing"));
    }
    // 2) Partial coverage with a gap above tolerance: finding.
    {
        std::vector<PageObject> objects = {edge(100, 150, 200, 250),
                                           edge(90, 140, 110, 190), edge(90, 220, 110, 260)};
        const std::vector<PreflightFinding> findings = report(objects);
        const PreflightFinding* miss = findCode(findings, "bleed-missing");
        CHECK(miss && miss->objectIds.size() == 1 && miss->objectIds[0] == 0);
    }
    // 3) Covering object that does not reach the required depth: finding. The
    // cover itself crosses the trim edge but stops inside the bleed, so both
    // objects are listed.
    {
        std::vector<PageObject> objects = {edge(100, 150, 200, 250), edge(95, 90, 510, 410)};
        const std::vector<PreflightFinding> findings = report(objects);
        const PreflightFinding* miss = findCode(findings, "bleed-missing");
        CHECK(miss && miss->objectIds.size() == 2 && miss->objectIds[0] == 0 && miss->objectIds[1] == 1);
    }
    // 4) An edge object with no other painting objects: finding.
    {
        const std::vector<PreflightFinding> findings = report({edge(100, 150, 200, 250)});
        const PreflightFinding* miss = findCode(findings, "bleed-missing");
        CHECK(miss && miss->objectIds.size() == 1 && miss->objectIds[0] == 0);
    }
    // 5) Corner cases.
    {   // Depth exactly at the tolerance boundary (9.5 pt beyond) still covers...
        std::vector<PageObject> objects = {edge(100, 150, 200, 250), edge(90.5f, 140, 110, 260)};
        CHECK(!findCode(report(objects), "bleed-missing"));
        // ...0.1 pt short of it does not.
        objects[1] = edge(90.6f, 140, 110, 260);
        CHECK(findCode(report(objects), "bleed-missing"));
    }
    {   // Spans abutting within the 0.5 pt tolerance merge into one coverage...
        std::vector<PageObject> objects = {edge(100, 150, 200, 250),
                                           edge(90, 140, 110, 200), edge(90, 200.4f, 110, 260)};
        CHECK(!findCode(report(objects), "bleed-missing"));
        // ...a 0.6 pt gap between them stays a finding.
        objects[2] = edge(90, 200.6f, 110, 260);
        CHECK(findCode(report(objects), "bleed-missing"));
    }
    {   // A white cover paints nothing and does not count.
        std::vector<PageObject> objects = {edge(100, 150, 200, 250)};
        PageObject white = edge(90, 90, 510, 410);
        white.fill = cmyk(0, 0, 0, 0);
        objects.push_back(white);
        const std::vector<PreflightFinding> findings = report(objects);
        const PreflightFinding* miss = findCode(findings, "bleed-missing");
        CHECK(miss && miss->objectIds.size() == 1 && miss->objectIds[0] == 0);
    }
    {   // A stroke-only cover counts.
        std::vector<PageObject> objects = {edge(100, 150, 200, 250)};
        PageObject stroked = edge(90, 90, 510, 410);
        stroked.fill = ObjColor();
        stroked.stroke = cmyk(0, 0, 0, 1);
        objects.push_back(stroked);
        CHECK(!findCode(report(objects), "bleed-missing"));
    }
    {   // An object does not cover itself: it reaches beyond the left edge but is
        // short on the right edge with no other painting objects.
        const std::vector<PreflightFinding> findings = report({edge(90, 150, 500, 250)});
        const PreflightFinding* miss = findCode(findings, "bleed-missing");
        CHECK(miss && miss->objectIds.size() == 1 && miss->objectIds[0] == 0);
    }
    {   // A cover on the far side of the page does not cover this edge.
        std::vector<PageObject> objects = {edge(100, 150, 200, 250), edge(300, 90, 510, 410)};
        CHECK(findCode(report(objects), "bleed-missing"));
    }
    {   // Coverage that misses one end of the edge object's extent: finding.
        std::vector<PageObject> objects = {edge(100, 150, 200, 250), edge(90, 160, 110, 240)};
        CHECK(findCode(report(objects), "bleed-missing"));
    }
    {   // Images and shadings paint without fill/stroke and count as coverage.
        std::vector<PageObject> objects = {edge(100, 150, 200, 250)};
        PageObject image = pathObject(90, 90, 510, 410);
        image.kind = ObjKind::Image;
        objects.push_back(image);
        CHECK(!findCode(report(objects), "bleed-missing"));
        objects[1] = pathObject(90, 90, 510, 410);
        objects[1].kind = ObjKind::Shading;
        CHECK(!findCode(report(objects), "bleed-missing"));
    }
    {   // Two short objects, only one of them covered: just the uncovered one is listed.
        std::vector<PageObject> objects = {edge(100, 150, 200, 250), edge(300, 150, 500, 250),
                                           edge(300, 90, 510, 410)};  // covers object 1 on the right
        const std::vector<PreflightFinding> findings = report(objects);
        const PreflightFinding* miss = findCode(findings, "bleed-missing");
        CHECK(miss && miss->objectIds.size() == 1 && miss->objectIds[0] == 0);
    }
}

static void testPreflightProfiles() {
    const std::vector<PreflightProfile> builtins = builtInProfiles();
    CHECK(builtins.size() == 3);
    CHECK(builtins[0].name == "Label flexo");
    CHECK(std::fabs(builtins[0].limits.maxTacPercent - 300.f) < 0.001f);
    CHECK(std::fabs(builtins[0].limits.minLineWidthPt - 0.25f) < 0.001f);
    CHECK(std::fabs(builtins[0].limits.minPositiveTextPt - 5.f) < 0.001f);
    CHECK(std::fabs(builtins[0].limits.minReverseTextPt - 6.f) < 0.001f);
    CHECK(std::fabs(builtins[0].limits.minColorImagePpi - 300.f) < 0.001f);
    CHECK(std::fabs(builtins[0].limits.minBitmapImagePpi - 600.f) < 0.001f);
    CHECK(std::fabs(builtins[1].limits.minLineWidthPt - 0.15f) < 0.001f);
    CHECK(std::fabs(builtins[2].limits.maxTacPercent - 320.f) < 0.001f);
    CHECK(std::fabs(builtins[2].limits.minColorImagePpi - 200.f) < 0.001f);

    const char* path = "profile_roundtrip_test.json";
    std::remove(path);
    PreflightProfile profile = labelFlexoProfile();
    profile.name = "Round trip";
    profile.limits.maxTacPercent = 287.5f;
    profile.limits.minPositiveTextPt = 4.75f;
    profile.rules["text-too-small"].enabled = false;
    profile.rules["text-too-small"].severity = Severity::Error;
    profile.fixups["hairline"] = true;
    profile.spotMappings["Pantone 185C"] = "PANTONE 185 C";
    std::string error;
    CHECK(savePreflightProfile(profile, path, &error));
    PreflightProfile loaded;
    CHECK(loadPreflightProfile(path, &loaded, &error));
    CHECK(loaded.name == profile.name);
    CHECK(std::fabs(loaded.limits.maxTacPercent - 287.5f) < 0.001f);
    CHECK(std::fabs(loaded.limits.minPositiveTextPt - 4.75f) < 0.001f);
    CHECK(!loaded.rules["text-too-small"].enabled);
    CHECK(loaded.rules["text-too-small"].severity == Severity::Error);
    CHECK(loaded.fixups["hairline"]);
    CHECK(loaded.spotMappings["Pantone 185C"] == "PANTONE 185 C");

    {
        std::ofstream hand(path, std::ios::binary | std::ios::trunc);
        hand << R"({"name":"Hand edited","unknown":{"ignored":true},"parameters":{"maxTacPercent":275},"rules":{"tac":{"enabled":false,"severity":"Info","parameters":{"maxPercent":260}},"not-a-rule":{"enabled":false}},"fixups":{"hairline":true,"future-fix":true},"spotMappings":{"Pantone 185C":"PANTONE 185 C"}})";
    }
    CHECK(loadPreflightProfile(path, &loaded, &error));
    CHECK(loaded.name == "Hand edited");
    CHECK(std::fabs(loaded.limits.maxTacPercent - 260.f) < 0.001f);
    CHECK(std::fabs(loaded.limits.minLineWidthPt - 0.25f) < 0.001f);
    CHECK(!loaded.rules["tac"].enabled && loaded.rules["tac"].severity == Severity::Info);
    CHECK(loaded.fixups["hairline"] && loaded.fixups.count("future-fix") == 0);
    CHECK(loaded.spotMappings["Pantone 185C"] == "PANTONE 185 C");
    std::remove(path);
}

static void testNewPreflightRules() {
    PreflightProfile profile = labelFlexoProfile();
    profile.limits.minSafeMarginPt = 5.f;
    PageObjects page;
    page.pageWidthPt = 100.f;
    page.pageHeightPt = 100.f;

    PageObject small;
    small.id = 1; small.kind = ObjKind::Text; small.fill = cmyk(1, 0, 0, 0);
    small.fontSizePt = 3.5f; small.x0 = 40; small.x1 = 50; small.y0 = 40; small.y1 = 44;
    PageObject reverse = small;
    reverse.id = 2; reverse.fill = cmyk(0, 0, 0, 0); reverse.fontSizePt = 5.5f;
    reverse.x0 = 60; reverse.x1 = 70; reverse.y0 = 40; reverse.y1 = 46;
    PageObject black = small;
    black.id = 3; black.fill = cmyk(0, 0, 0, 1); black.fontSizePt = 8.f; black.overprint = false;
    PageObject reg = small;
    reg.id = 4; reg.kind = ObjKind::Path; reg.fontSizePt = 0.f; reg.fill = cmyk(1, 1, 1, 1);
    PageObject regSpot = reg;
    regSpot.id = 13; regSpot.fill = spot("All", 1.f);
    PageObject spot1 = small;
    spot1.id = 5; spot1.kind = ObjKind::Path; spot1.fill = spot("Pantone 185C", 1.f);
    PageObject spot2 = spot1;
    spot2.id = 6; spot2.fill = spot("PANTONE 185 C", 0.5f);
    PageObject dieline = spot1;
    dieline.id = 7; dieline.fill = spot("Die Cut", 1.f);
    PageObject indexed = small;
    indexed.id = 8; indexed.kind = ObjKind::Image; indexed.imageIndexed = true;
    indexed.imageColorSpaceKind = ColorSpaceKind::Indexed;
    indexed.imagePpiX = indexed.imagePpiY = 100.f;
    PageObject icc = indexed;
    icc.id = 9; icc.imageIndexed = false; icc.imageColorSpaceKind = ColorSpaceKind::Rgb;
    icc.imageIccBased = true; icc.imageBitsPerComponent = 8;
    PageObject outside = small;
    outside.id = 10; outside.kind = ObjKind::Path; outside.x0 = 95; outside.x1 = 99; outside.y0 = 95; outside.y1 = 99;
    PageObject safe = small;
    safe.id = 11; safe.fontSizePt = 10.f; safe.x0 = 11; safe.x1 = 14; safe.y0 = 40; safe.y1 = 45;
    PageObject bitmap = indexed;
    bitmap.id = 12; bitmap.imageIndexed = false; bitmap.imageColorSpaceKind = ColorSpaceKind::Gray;
    bitmap.imageBitsPerComponent = 1; bitmap.imagePpiX = bitmap.imagePpiY = 200.f;
    PageObject gray = indexed;
    gray.id = 14; gray.imageIndexed = false; gray.imageColorSpaceKind = ColorSpaceKind::Gray;
    gray.imageBitsPerComponent = 8; gray.imagePpiX = gray.imagePpiY = 200.f;
    PageObject fullBleed = reg;
    fullBleed.id = 15; fullBleed.fill = cmyk(0, 1, 0, 0);
    fullBleed.x0 = 0; fullBleed.y0 = 0; fullBleed.x1 = 100; fullBleed.y1 = 100;
    PageObject overprintingDieline = dieline;
    overprintingDieline.id = 16; overprintingDieline.fill = spot("DieCut", 1.f);
    overprintingDieline.overprint = true;
    page.objects = {small, reverse, black, reg, spot1, spot2, dieline, indexed, icc, outside, safe, bitmap,
                    regSpot, gray, fullBleed, overprintingDieline};

    PageGeometry geometry;
    geometry.available = true; geometry.hasTrim = true; geometry.hasBleed = true;
    geometry.trim[0] = 10; geometry.trim[1] = 10; geometry.trim[2] = 90; geometry.trim[3] = 90;
    geometry.transparencyUsed = true;
    PageSeparation raster;
    raster.widthPx = 100; raster.heightPx = 100; raster.pageWidthPt = 100; raster.pageHeightPt = 100;
    InkPlane blackPlane;
    blackPlane.pixels.assign(10000, 255);
    raster.planes.push_back(blackPlane);

    const auto findings = runPreflight(page, profile, &geometry, &raster);
    for (const char* code : {"text-too-small", "reverse-text-small", "black-text-no-overprint",
                             "registration-color", "spot-duplicates", "dieline-not-overprint",
                             "image-colorspace", "low-res-image-bitmap", "object-outside-trim",
                             "low-res-image", "low-res-image-gray", "safe-margin", "transparency-used"})
        CHECK(findCode(findings, code) != nullptr);
    CHECK(findCode(findings, "text-too-small")->objectIds.size() == 1);
    CHECK(findCode(findings, "reverse-text-small")->objectIds == std::vector<int>{2});
    CHECK(findCode(findings, "black-text-no-overprint")->objectIds == std::vector<int>{3});
    CHECK(findCode(findings, "spot-duplicates")->objectIds.size() == 2);
    CHECK(findCode(findings, "dieline-not-overprint")->message.find("used as a fill") != std::string::npos);
    CHECK(findCode(findings, "image-colorspace")->objectIds.size() == 2);
    CHECK(findCode(findings, "registration-color")->objectIds.size() == 2);
    CHECK(findCode(findings, "low-res-image-gray")->objectIds == std::vector<int>{14});
    CHECK(findCode(findings, "low-res-image-bitmap")->objectIds == std::vector<int>{12});
    CHECK(findCode(findings, "safe-margin")->objectIds == std::vector<int>{11});
    CHECK(findCode(findings, "dieline-not-overprint")->objectIds == std::vector<int>{7});
}

static void testSpotUnused() {
    PageGeometry g;
    g.available = true;
    g.spotNames = {"PANTONE 485 C", "Pantone 300 C", "DieCut"};
    PageObjects page;
    page.pageWidthPt = 100.f;
    page.pageHeightPt = 100.f;
    PageObject painted;
    painted.id = 0; painted.fill = spot("PANTONE 485 C", 1.f);
    painted.x0 = 10; painted.x1 = 20; painted.y0 = 10; painted.y1 = 20;
    page.objects = {painted};

    const std::vector<PreflightFinding> findings = runPreflight(page, PreflightLimits(), &g);
    const PreflightFinding* unused = findCode(findings, "spot-unused");
    // "PANTONE 485 C" is painted; "Pantone 300 C" and "DieCut" are declared but unused.
    CHECK(unused && unused->severity == Severity::Info);
    CHECK(unused && unused->message.find("\"Pantone 300 C\"") != std::string::npos);
    CHECK(unused && unused->message.find("\"DieCut\"") != std::string::npos);
    CHECK(unused && unused->message.find("485") == std::string::npos);
    CHECK(unused && unused->objectIds.empty());

    // Normalisation matches case, spaces and the C/U/M suffix: "Pantone 485 C" counts as painted.
    g.spotNames = {"Pantone 485 C"};
    CHECK(!findCode(runPreflight(page, PreflightLimits(), &g), "spot-unused"));

    // Nothing declared, or no geometry: no finding.
    g.spotNames.clear();
    CHECK(!findCode(runPreflight(page, PreflightLimits(), &g), "spot-unused"));
    CHECK(!findCode(runPreflight(page, PreflightLimits(), nullptr), "spot-unused"));

    // An incomplete scan cannot prove a spot unused.
    g.spotNames = {"DieCut"};
    PageObjects truncated = page;
    truncated.truncated = true;
    CHECK(!findCode(runPreflight(truncated, PreflightLimits(), &g), "spot-unused"));

    // A Separation image cannot be attributed to a colorant name, so the rule stays quiet.
    PageObject image;
    image.id = 1; image.kind = ObjKind::Image; image.imageColorSpaceKind = ColorSpaceKind::Separation;
    image.x0 = 30; image.x1 = 40; image.y0 = 30; image.y1 = 40;
    PageObjects withImage = page;
    withImage.objects.push_back(image);
    CHECK(!findCode(runPreflight(withImage, PreflightLimits(), &g), "spot-unused"));

    // The profile switches the rule off.
    PreflightProfile profile = labelFlexoProfile();
    CHECK(findCode(runPreflight(page, profile, &g), "spot-unused"));
    profile.rules["spot-unused"].enabled = false;
    CHECK(!findCode(runPreflight(page, profile, &g), "spot-unused"));
}

static void testPreflightExportFormats() {
    PageReport page;
    page.pageIndex = 1;
    page.scanned = true;
    PreflightFinding finding;
    finding.severity = Severity::Warning;
    finding.code = "text-too-small";
    finding.message = "Text < 5 pt & needs review";
    finding.objectIds = {2, 7};
    page.findings.push_back(finding);
    const std::string html = formatHtmlReport("Label <Flexo>", "2026-12-07", {page});
    CHECK(html.find("Label &lt;Flexo&gt;") != std::string::npos);
    CHECK(html.find("Text &lt; 5 pt &amp; needs review") != std::string::npos);
    CHECK(html.find("class=\"warning\"") != std::string::npos);
    const std::string csv = formatCsvReport({page});
    CHECK(csv.find("page,severity,code,message,object count") == 0);
    CHECK(csv.find("\"Text < 5 pt & needs review\"") != std::string::npos);
    CHECK(csv.find(",2\r\n") != std::string::npos);
    const PreflightFinding special{Severity::Info, "spot-color",
        "Spot color \"Test & \"A\" <B>\" on 1 object", {4}};
    page.findings = {special};
    const auto escaped = formatHtmlReport("Label flexo", "2026-12-07", {page});
    CHECK(escaped.find("Test &amp; &quot;A&quot; &lt;B&gt;") != std::string::npos);
    const auto quoted = formatCsvReport({page});
    CHECK(quoted.find("Test & \"\"A\"\" <B>") != std::string::npos);
}

#if PDFFIX_HAVE_MUPDF
static void testIccImageFixture() {
    PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(std::string(PDFFIX_TESTDATA_DIR) + "/image_icc.pdf", &error));
    PageObjects objects;
    CHECK(engine.scanObjects(0, &objects, &error));
    CHECK(objects.objects.size() == 5);
    if (objects.objects.size() != 5) return;
    const auto& images = objects.objects;
    CHECK(images[0].imageIccBased && images[0].imageColorSpaceKind == ColorSpaceKind::Rgb);
    CHECK(images[1].imageIccBased && images[1].imageColorSpaceKind == ColorSpaceKind::Cmyk);
    CHECK(images[2].imageIndexed && images[2].imageColorSpaceKind == ColorSpaceKind::Indexed);
    CHECK(images[3].imageColorSpaceKind == ColorSpaceKind::Gray && images[3].imageBitsPerComponent == 8);
    CHECK(images[4].imageColorSpaceKind == ColorSpaceKind::Gray && images[4].imageBitsPerComponent == 1);
    const auto findings = runPreflight(objects, labelFlexoProfile());
    CHECK(findCode(findings, "image-colorspace")->objectIds == std::vector<int>({0, 2}));
    CHECK(findCode(findings, "rgb-image")->objectIds == std::vector<int>({0, 2}));
    CHECK(findCode(findings, "low-res-image-bitmap")->objectIds == std::vector<int>({4}));

    PdfSeparationEngine dieline;
    CHECK(dieline.loadDocument(std::string(PDFFIX_TESTDATA_DIR) + "/diecut_overprint.pdf", &error));
    PageObjects spotObjects;
    CHECK(dieline.scanObjects(0, &spotObjects, &error));
    CHECK(!findCode(runPreflight(spotObjects, labelFlexoProfile()), "dieline-not-overprint"));
}

static void testLazyReverseRaster() {
    PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(std::string(PDFFIX_TESTDATA_DIR) + "/preflight_big.pdf", &error));
    int rasterCount = 0;
    auto profile = labelFlexoProfile();
    const auto reports = preflightDocument(engine, profile, nullptr, {},
        [&](int, const char* phase, double) {
            if (std::strcmp(phase, "raster") == 0) ++rasterCount;
        });
    CHECK(reports.size() == 150 && rasterCount == 0);
    PdfSeparationEngine reverse;
    CHECK(reverse.loadDocument(std::string(PDFFIX_TESTDATA_DIR) + "/reverse_small.pdf", &error));
    rasterCount = 0;
    const auto enabled = preflightDocument(reverse, profile, nullptr, {},
        [&](int, const char* phase, double) {
            if (std::strcmp(phase, "raster") == 0) ++rasterCount;
        });
    CHECK(rasterCount == 1 && enabled.size() == 1);
    CHECK(findCode(enabled[0].findings, "reverse-text-small"));
    profile.rules["reverse-text-small"].enabled = false;
    rasterCount = 0;
    const auto disabled = preflightDocument(reverse, profile, nullptr, {},
        [&](int, const char* phase, double) {
            if (std::strcmp(phase, "raster") == 0) ++rasterCount;
        });
    CHECK(rasterCount == 0 && disabled.size() == 1);
    CHECK(!findCode(disabled[0].findings, "reverse-text-small"));
}

static void testSpotUnusedFixture() {
    PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(std::string(PDFFIX_TESTDATA_DIR) + "/spot_unused.pdf", &error));
    PageObjects objects;
    CHECK(engine.scanObjects(0, &objects, &error));
    PageGeometry geometry;
    CHECK(engine.pageGeometry(0, &geometry, &error));
    CHECK(geometry.spotNames.size() == 2);
    const auto findings = runPreflight(objects, labelFlexoProfile(), &geometry);
    const PreflightFinding* unused = findCode(findings, "spot-unused");
    CHECK(unused && unused->message.find("\"PANTONE 300 C\"") != std::string::npos);
    CHECK(unused && unused->message.find("485") == std::string::npos);
}

static void testPageBoxes() {
    const float trim[4] = {10.f, 20.f, 100.f, 200.f};
    float bleed[4] = {};
    bleedFromTrim(trim, 72.f / 25.4f * 3.f, bleed);
    CHECK(std::fabs(bleed[0] - (trim[0] - 72.f / 25.4f * 3.f)) < 0.001f);
    CHECK(std::fabs(bleed[3] - (trim[3] + 72.f / 25.4f * 3.f)) < 0.001f);
    CHECK(validPageBox(trim));
    const float bad[4] = {10.f, 20.f, 10.f, 200.f};
    CHECK(!validPageBox(bad));
    float safe[4] = {};
    CHECK(insetPageBox(trim, 8.504f, safe));
    CHECK(std::fabs(safe[0] - 18.504f) < 0.001f);
    CHECK(std::fabs(safe[3] - 191.496f) < 0.001f);
    CHECK(!insetPageBox(trim, 60.f, safe));
    const std::string fixture = std::string(PDFFIX_TESTDATA_DIR) + "/page_boxes_phase2.pdf";
    PdfSeparationEngine before;
    std::string error;
    CHECK(before.loadDocument(fixture, &error));
    PageGeometry original;
    CHECK(before.pageGeometry(0, &original, &error));
    CHECK(original.available && original.hasTrim && original.hasBleed && original.hasArt);
    CHECK(std::fabs(original.cropWidthPt - 270.f) < 0.01f);
    CHECK(std::fabs(original.cropHeightPt - 380.f) < 0.01f);
    CHECK(std::fabs(original.crop[2] - 270.f) < 0.01f);
    CHECK(std::fabs(original.media[0] + 30.f) < 0.01f);
    CHECK(std::fabs(original.media[1] + 20.f) < 0.01f);
    CHECK(std::fabs(original.trim[0] - 17.f) < 0.01f);
    CHECK(std::fabs(original.trim[1] - 15.f) < 0.01f);
    CHECK(std::fabs(original.trim[2] - 254.f) < 0.01f);
    CHECK(std::fabs(original.trim[3] - 355.f) < 0.01f);
    std::printf("Rotated boxes: media %.2f %.2f %.2f %.2f, trim %.2f %.2f %.2f %.2f\n",
                original.media[0], original.media[1], original.media[2], original.media[3],
                original.trim[0], original.trim[1], original.trim[2], original.trim[3]);
    BoxChange edit;
    edit.pageIndex = 0;
    edit.setTrim = edit.setBleed = edit.setArt = true;
    for (int i = 0; i < 4; ++i) {
        edit.trim[i] = original.trim[i];
        edit.art[i] = original.art[i];
    }
    edit.trim[0] += 2; edit.trim[1] += 3;
    edit.trim[2] -= 4; edit.trim[3] -= 5;
    bleedFromTrim(edit.trim, 6.f, edit.bleed);
    edit.art[0] += 1; edit.art[1] += 2;
    const std::string output = "page_boxes_roundtrip_test.pdf";
    std::remove(output.c_str());
    CHECK(writePageBoxes(fixture, output, {edit}, &error));
    {
        PdfSeparationEngine after;
        CHECK(after.loadDocument(output, &error));
        PageGeometry result;
        CHECK(after.pageGeometry(0, &result, &error));
        for (int i = 0; i < 4; ++i) {
            CHECK(std::fabs(result.trim[i] - edit.trim[i]) < 0.025f);
            CHECK(std::fabs(result.bleed[i] - edit.bleed[i]) < 0.025f);
            CHECK(std::fabs(result.art[i] - edit.art[i]) < 0.025f);
            CHECK(std::fabs(result.media[i] - original.media[i]) < 0.025f);
            CHECK(std::fabs(result.crop[i] - original.crop[i]) < 0.025f);
        }
        PageObjects oldObjects, newObjects;
        CHECK(before.scanObjects(0, &oldObjects, &error));
        CHECK(after.scanObjects(0, &newObjects, &error));
        CHECK(oldObjects.objects.size() == newObjects.objects.size());
    }
    auto contentBytes = [](const std::string& path) {
        const std::string bytes = [&]() {
            std::ifstream file(path, std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        }();
        const auto stream = bytes.find("stream\n");
        return stream == std::string::npos ? std::string() : bytes.substr(stream + 7, 27);
    };
    CHECK(!contentBytes(fixture).empty() && contentBytes(fixture) == contentBytes(output));
    CHECK(!writePageBoxes(fixture, output, {edit}, &error));
    CHECK(error.find("exists") != std::string::npos);
    std::remove(output.c_str());

    PdfSeparationEngine rotated;
    CHECK(rotated.loadDocument(std::string(PDFFIX_TESTDATA_DIR) + "/rotated.pdf", &error));
    PageGeometry rotatedGeometry;
    CHECK(rotated.pageGeometry(0, &rotatedGeometry, &error));
    CHECK(rotatedGeometry.crop[0] == 0.f && rotatedGeometry.crop[1] == 0.f);
    CHECK(rotatedGeometry.crop[2] == rotatedGeometry.cropWidthPt);

    PdfSeparationEngine missing;
    const std::string missingFile = std::string(PDFFIX_TESTDATA_DIR) + "/page_boxes_missing.pdf";
    CHECK(missing.loadDocument(missingFile, &error));
    PageGeometry empty;
    CHECK(missing.pageGeometry(0, &empty, &error));
    CHECK(!empty.hasTrim && !empty.hasBleed && !empty.hasArt);
    BoxChange create;
    create.setTrim = create.setBleed = create.setArt = true;
    const float newTrim[4] = {20.f, 25.f, 350.f, 245.f};
    for (int i = 0; i < 4; ++i) create.trim[i] = create.art[i] = newTrim[i];
    bleedFromTrim(create.trim, 5.f, create.bleed);
    const std::string createdPath = "page_boxes_created_test.pdf";
    std::remove(createdPath.c_str());
    CHECK(writePageBoxes(missingFile, createdPath, {create}, &error));
    {
        PdfSeparationEngine created;
        CHECK(created.loadDocument(createdPath, &error));
        PageGeometry made;
        CHECK(created.pageGeometry(0, &made, &error));
        CHECK(made.hasTrim && made.hasBleed && made.hasArt);
        CHECK(std::fabs(made.bleed[0] - 15.f) < 0.025f);
    }
    std::remove(createdPath.c_str());
}
#endif

static PageSeparation makeSep(int w, int h, uint8_t fill) {
    PageSeparation p;
    p.widthPx = w; p.heightPx = h;
    for (int i = 0; i < 2; ++i) {
        InkPlane plane;
        plane.name = i == 0 ? "Black" : "PANTONE 485 C";
        plane.pixels.assign(static_cast<size_t>(w) * h, fill);
        p.planes.push_back(plane);
    }
    return p;
}

static void testSpotPlateMapping() {
    PageSeparation original = makePage();
    original.planes.back().name = "Pantone 185C";
    original.planes.back().pixels = {30, 90, 0};
    original.planes.push_back(makePlane(kInkSpot, "PANTONE 185 C", {}, {80, 20, 70}));
    PageSeparation merged = original;
    merged.planes.pop_back();
    merged.planes.back().name = "PANTONE 185 C";
    merged.planes.back().pixels = {80, 90, 70};
    const std::map<std::string, std::string> merge{{"Pantone 185C", "PANTONE 185 C"}};
    CHECK(!comparePlates(original, merged, 0).comparable);
    CHECK(compareMappedPlates(original, merged, merge, 0).comparable);
    CHECK(compareMappedPlates(original, merged, merge, 0).worstDiffPercent == 0.f);
    merged.planes.back().pixels[1] = 0;
    CHECK(compareMappedPlates(original, merged, merge, 0).worstDiffPercent > 0.f);
    CHECK(!compareMappedPlates(original, merged, {{"missing", "new"}}, 0).comparable);
    CHECK(!compareMappedPlates(original, merged, {{"Black", "Cyan"}}, 0).comparable);

    original.planes.pop_back();
    merged = original;
    merged.planes.back().name = "PDFFIX 185";
    const std::map<std::string, std::string> rename{{"Pantone 185C", "PDFFIX 185"}};
    CHECK(compareMappedPlates(original, merged, rename, 0).comparable);
    CHECK(compareMappedPlates(original, merged, rename, 0).worstDiffPercent == 0.f);
    merged.planes.front().pixels[1] = 0;
    merged.planes.front().pixels[2] = 0;
    CHECK(compareMappedPlates(original, merged, rename, 0).worstDiffPercent > 0.f);
}

static void testTextOutline() {
    PageSeparation a = makeSep(10, 10, 0), b = makeSep(10, 10, 0);
    PlaneComparison c = comparePlates(a, b, 96);
    CHECK(c.comparable && c.worstDiffPercent == 0.f);
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 5; ++x) b.planes[1].pixels[static_cast<size_t>(y) * 10 + x] = 200;  // strong 5x5 block
    b.planes[0].pixels[77] = 50;  // weak difference, below the level
    c = comparePlates(a, b, 96);
    // The other image has no ink that matches the block, so all 25 pixels count.
    CHECK(c.comparable && std::fabs(c.worstDiffPercent - 25.f) < 1e-4f && c.worstPlane == "PANTONE 485 C");
    CHECK(!comparePlates(a, makeSep(11, 10, 0), 96).comparable);

    // Even a one-pixel-wide stroke is tolerated only when its shift is within the neighbourhood.
    PageSeparation bar = makeSep(40, 10, 0), moved1 = makeSep(40, 10, 0), moved5 = makeSep(40, 10, 0);
    for (int y = 0; y < 10; ++y) {
        const size_t row = static_cast<size_t>(y) * 40;
        bar.planes[0].pixels[row + 10] = 255;
        moved1.planes[0].pixels[row + 11] = 255;
        moved5.planes[0].pixels[row + 15] = 255;
    }
    CHECK(comparePlates(bar, moved1, 96).worstDiffPercent == 0.f);
    CHECK(comparePlates(bar, moved5, 96).worstDiffPercent == 5.f);
    PageSeparation d = makeSep(10, 10, 0);
    d.planes.pop_back();
    CHECK(!comparePlates(a, d, 96).comparable);
    d = makeSep(10, 10, 0);
    d.planes[1].name = "Other";
    CHECK(!comparePlates(a, d, 96).comparable);

    TextOutlineStats stats;
    std::string err;
    CHECK(!outlineTextInFile("", "x.pdf", TextOutlineOptions(), &stats, &err));
    CHECK(!outlineTextInFile("a.pdf", "a.pdf", TextOutlineOptions(), &stats, &err));
    CHECK(!outlineTextInFile("does-not-exist.pdf", "out.pdf", TextOutlineOptions(), &stats, &err));
    CHECK(!err.empty());
    stats.pagesConverted = 2; stats.pagesSkipped = 1; stats.verifyFailures = 1;
    const std::string text = describeOutlineResult(stats);
    CHECK(text.find("2 page(s) converted") != std::string::npos && text.find("differ") != std::string::npos);
}

#if PDFFIX_HAVE_MUPDF
static std::string uniqueFixupPath(const char* name) {
    namespace fs = std::filesystem;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    return (fs::temp_directory_path() /
            (std::string("pdffix_fixup_") + std::to_string(stamp) + "_" + name)).u8string();
}
static const FixupCount* fixupOf(const FixupReport& report, const char* name) {
    for (const auto& fix : report.fixes) if (fix.name == name) return &fix;
    return nullptr;
}
static void testFixups() {
    const std::string data = PDFFIX_TESTDATA_DIR;
    PreflightProfile profile = labelFlexoProfile();
    FixupReport report;
    std::string error;

    // Black text inside a shared form: the single form is rewritten so both pages lose the
    // finding, and the saved file is re-opened and verified before it is published.
    {
        FixupSelection choice;
        choice.blackText = true;
        CHECK(previewFixups(data + "/phase3_black_text_form.pdf", profile, choice, &report, &error));
        CHECK(report.pages == 2);
        CHECK(report.fixes.size() == 1);
        CHECK(report.fixes[0].name == "black-text-overprint");
        CHECK(report.fixes[0].willChange == 2);
        CHECK(report.fixes[0].changed == 0 && !report.fixes[0].verified);

        const std::string out = uniqueFixupPath("black_form.pdf");
        CHECK(applyFixups(data + "/phase3_black_text_form.pdf", out, profile, choice, &report, &error));
        const FixupCount* fix = fixupOf(report, "black-text-overprint");
        CHECK(fix && fix->changed == 2 && fix->skipped == 0 && fix->verified);
        CHECK(!fix->verification.empty());

        {
        PdfSeparationEngine saved;
        CHECK(saved.loadDocument(out, &error));
        CHECK(saved.pageCount() == 2);
        for (int page = 0; page < 2; ++page) {
            PageObjects objects;
            CHECK(saved.scanObjects(page, &objects, &error));
            CHECK(objects.objects.size() == 1);
            CHECK(!findCode(runPreflight(objects, profile), "black-text-no-overprint"));
        }
        }
        // Save As is new-file-only; the same path must be refused and left untouched.
        FixupReport repeat;
        const bool repeated = applyFixups(data + "/phase3_black_text_form.pdf", out, profile, choice, &repeat, &error);
        CHECK(!repeated);
        CHECK(error.find("new, unused") != std::string::npos);
        std::filesystem::remove(std::filesystem::u8path(out));
    }

    // Black text that overlaps magenta: the Black plate must stay identical and the Magenta
    // plate may only change underneath black ink (the knockout is removed by overprinting).
    {
        FixupSelection choice;
        choice.blackText = true;
        const std::string out = uniqueFixupPath("black_overlap.pdf");
        CHECK(applyFixups(data + "/phase3_black_overlap.pdf", out, profile, choice, &report, &error));
        const FixupCount* fix = fixupOf(report, "black-text-overprint");
        CHECK(fix && fix->changed == 1 && fix->verified);
        {
            PdfSeparationEngine saved;
            CHECK(saved.loadDocument(out, &error));
        }
        std::filesystem::remove(std::filesystem::u8path(out));
    }

    // Text clipping render modes must retain their clip. Non-painting modes are
    // skipped; the changed paint operation is verified against the ink plates.
    {
        FixupSelection choice;
        choice.blackText = true;
        const std::string out = uniqueFixupPath("black_modes.pdf");
        CHECK(previewFixups(data + "/phase3_black_modes.pdf", profile, choice, &report, &error));
        const FixupCount* preview = fixupOf(report, "black-text-overprint");
        CHECK(preview && preview->willChange == 1 && preview->skipped == 1 &&
              !preview->reasons.empty());
        CHECK(applyFixups(data + "/phase3_black_modes.pdf", out, profile, choice, &report, &error));
        const FixupCount* fix = fixupOf(report, "black-text-overprint");
        CHECK(fix && fix->willChange == 1 && fix->changed == 1 &&
              fix->skipped == 1 && fix->verified && !fix->reasons.empty());
        {
            PdfSeparationEngine saved;
            CHECK(saved.loadDocument(out, &error));
        }
        std::filesystem::remove(std::filesystem::u8path(out));
    }

    // Hairlines: only the two narrow strokes change; the 2 pt stroke keeps its width.
    {
        FixupSelection choice;
        choice.hairlines = true;
        PreflightProfile lines = profile;
        lines.limits.minLineWidthPt = 1.5f;
        CHECK(previewFixups(data + "/phase3_hairlines.pdf", lines, choice, &report, &error));
        const FixupCount* preview = fixupOf(report, "hairline");
        CHECK(preview && preview->willChange == 2);

        const std::string out = uniqueFixupPath("hairlines.pdf");
        CHECK(applyFixups(data + "/phase3_hairlines.pdf", out, lines, choice, &report, &error));
        CHECK(report.appearanceExpectedToChange);
        const FixupCount* fix = fixupOf(report, "hairline");
        CHECK(fix && fix->changed == 2 && fix->skipped == 0 && fix->verified);

        {
        PdfSeparationEngine saved;
        CHECK(saved.loadDocument(out, &error));
        PageObjects objects;
        CHECK(saved.scanObjects(0, &objects, &error));
        int narrow = 0, wide = 0;
        for (const auto& object : objects.objects) {
            if (object.kind != ObjKind::Path || !object.stroke.present) continue;
            CHECK(object.strokeWidthPt >= lines.limits.minLineWidthPt - 0.001f);
            if (std::fabs(object.strokeWidthPt - 2.f) < 0.01f) ++wide;
            if (std::fabs(object.strokeWidthPt - 1.5f) < 0.01f) ++narrow;
        }
        CHECK(narrow == 2 && wide == 1);
        }
        // A second preview of the saved file finds nothing left to change.
        CHECK(previewFixups(out, lines, choice, &report, &error));
        CHECK(fixupOf(report, "hairline")->willChange == 0);
        std::filesystem::remove(std::filesystem::u8path(out));
    }

    // Die-line spots and 100% K black text are different overprint targets.
    {
        FixupSelection choice;
        choice.dielines = true;
        CHECK(previewFixups(data + "/phase3_dieline.pdf", profile, choice, &report, &error));
        CHECK(fixupOf(report, "dieline-overprint")->willChange == 1);
        const std::string out = uniqueFixupPath("dieline.pdf");
        CHECK(applyFixups(data + "/phase3_dieline.pdf", out, profile, choice, &report, &error));
        const FixupCount* fix = fixupOf(report, "dieline-overprint");
        CHECK(fix && fix->changed == 1 && fix->verified);
        {
        PdfSeparationEngine saved;
        CHECK(saved.loadDocument(out, &error));
        PageObjects objects;
        CHECK(saved.scanObjects(0, &objects, &error));
        CHECK(!findCode(runPreflight(objects, profile), "dieline-not-overprint"));
        }
        std::filesystem::remove(std::filesystem::u8path(out));
    }

    // Type 3 glyph programs cannot receive overprint safely: they are reported, not guessed.
    {
        FixupSelection choice;
        choice.blackText = true;
        CHECK(previewFixups(data + "/text_type3.pdf", profile, choice, &report, &error));
        const FixupCount* preview = fixupOf(report, "black-text-overprint");
        CHECK(preview && preview->willChange == 0 && preview->skipped == 1);
        CHECK(!preview->reasons.empty());

        const std::string out = uniqueFixupPath("type3.pdf");
        CHECK(applyFixups(data + "/text_type3.pdf", out, profile, choice, &report, &error));
        const FixupCount* fix = fixupOf(report, "black-text-overprint");
        CHECK(fix && fix->changed == 0 && fix->skipped == 1 && fix->verified);
        {
            PdfSeparationEngine saved;
            CHECK(saved.loadDocument(out, &error));
        }
        std::filesystem::remove(std::filesystem::u8path(out));
    }

    // A missing spot mapping is rejected before anything is written.
    {
        FixupSelection choice;
        choice.spotMapping = true;
        const std::string out = uniqueFixupPath("no_mapping.pdf");
        CHECK(!applyFixups(data + "/phase3_spot_rename.pdf", out, profile, choice, &report, &error));
        CHECK(error.find("explicit source") != std::string::npos);
        CHECK(!std::filesystem::exists(std::filesystem::u8path(out)));
    }

    // Explicit rename: the mapped plate keeps its appearance and the old name is gone.
    {
        FixupSelection choice;
        choice.spotMapping = true;
        choice.spotNames["Pantone 185C"] = "PDFFIX 185";
        CHECK(previewFixups(data + "/phase3_spot_rename.pdf", profile, choice, &report, &error));
        const FixupCount* preview = fixupOf(report, "spot-mapping");
        CHECK(preview && preview->willChange == 1);
        const std::string out = uniqueFixupPath("spot_rename.pdf");
        CHECK(applyFixups(data + "/phase3_spot_rename.pdf", out, profile, choice, &report, &error));
        const FixupCount* fix = fixupOf(report, "spot-mapping");
        CHECK(fix && fix->changed == 1 && fix->skipped == 0 && fix->verified);
        {
        PdfSeparationEngine saved;
        CHECK(saved.loadDocument(out, &error));
        PageObjects objects;
        CHECK(saved.scanObjects(0, &objects, &error));
        bool oldName = false, newName = false;
        for (const auto& object : objects.objects)
            for (const auto& ink : object.fill.colorants) {
                if (ink == "Pantone 185C") oldName = true;
                if (ink == "PDFFIX 185") newName = true;
            }
        CHECK(!oldName && newName);
        }
        std::filesystem::remove(std::filesystem::u8path(out));
    }

    // Explicit merge/alias into an already-used spot. The source object count is one,
    // not the duplicate finding's two objects; mapped-plate coverage stays identical.
    {
        FixupSelection choice;
        choice.spotMapping = true;
        choice.spotNames["Pantone 185C"] = "PANTONE 185 C";
        const std::string out = uniqueFixupPath("spot_merge.pdf");
        CHECK(previewFixups(data + "/phase3_spot_merge.pdf", profile, choice, &report, &error));
        CHECK(fixupOf(report, "spot-mapping")->willChange == 1);
        CHECK(applyFixups(data + "/phase3_spot_merge.pdf", out, profile, choice, &report, &error));
        const FixupCount* fix = fixupOf(report, "spot-mapping");
        CHECK(fix && fix->changed == 1 && fix->verified);
        {
            PdfSeparationEngine saved;
            CHECK(saved.loadDocument(out, &error));
            PageObjects objects;
            CHECK(saved.scanObjects(0, &objects, &error));
            CHECK(objects.objects.size() == 2);
            for (const auto& object : objects.objects)
                CHECK(object.fill.colorants == std::vector<std::string>({"PANTONE 185 C"}));
        }
        std::filesystem::remove(std::filesystem::u8path(out));
    }

    // MuPDF's recursive cleaner also enters tiling patterns. Do not guess at how many
    // painted cells they represent; report the unsupported stream and copy unchanged.
    {
        FixupSelection choice;
        choice.hairlines = true;
        profile.limits.minLineWidthPt = 1.5f;
        const std::string input = data + "/phase3_tiling_pattern.pdf";
        CHECK(previewFixups(input, profile, choice, &report, &error));
        const FixupCount* preview = fixupOf(report, "hairline");
        CHECK(preview && preview->willChange == 0 && preview->skipped == 1);
        CHECK(preview && !preview->reasons.empty());
        const std::string out = uniqueFixupPath("pattern.pdf");
        CHECK(applyFixups(input, out, profile, choice, &report, &error));
        const FixupCount* fix = fixupOf(report, "hairline");
        CHECK(fix && fix->changed == 0 && fix->skipped == 1 && fix->verified);
        {
            PdfSeparationEngine saved;
            CHECK(saved.loadDocument(out, &error));
        }
        std::filesystem::remove(std::filesystem::u8path(out));
    }

    // One shared form rendered at two scales cannot use a single rewritten width
    // without also changing an already-wide stroke. Refuse the result, leave no PDF.
    {
        FixupSelection choice;
        choice.hairlines = true;
        const std::string out = uniqueFixupPath("scaled_form.pdf");
        CHECK(!applyFixups(data + "/phase3_scaled_form.pdf", out, profile,
                           choice, &report, &error));
        CHECK(error.find("scaled Form XObject") != std::string::npos);
        CHECK(error.find("Unshare the form or correct each scaled use") != std::string::npos);
        CHECK(!std::filesystem::exists(std::filesystem::u8path(out)));
        const auto outputPath = std::filesystem::u8path(out);
        const std::string prefix = outputPath.filename().u8string() + ".pdffix-";
        for (const auto& item : std::filesystem::directory_iterator(outputPath.parent_path()))
            CHECK(item.path().filename().u8string().find(prefix) != 0);
    }
}
#endif

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "save-profile") == 0) {
        std::string error;
        if (!savePreflightProfile(labelFlexoProfile(), argv[2], &error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        return 0;
    }
#if PDFFIX_HAVE_MUPDF
    if (argc == 2 && std::strcmp(argv[1], "fixups") == 0) {
        testFixups();
        std::printf("fixup tests: %s\n", g_failures ? "FAILED" : "all passed");
        return g_failures == 0 ? 0 : 1;
    }
#endif
    if (argc > 1) {
        PdfSeparationEngine engine;
        std::string error;
        if (!engine.loadDocument(argv[1], &error)) {
            std::fprintf(stderr, "Cannot open: %s\n", error.c_str());
            return 1;
        }
        if (argc > 2 && std::strcmp(argv[2], "geometry") == 0) {
            PageGeometry g;
            if (!engine.pageGeometry(0, &g, &error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                return 1;
            }
            for (const auto& box : {std::make_pair("MediaBox", g.media), std::make_pair("CropBox", g.crop),
                                     std::make_pair("BleedBox", g.bleed), std::make_pair("TrimBox", g.trim),
                                     std::make_pair("ArtBox", g.art)})
                std::printf("%s: %.3f %.3f %.3f %.3f\n", box.first,
                            box.second[0], box.second[1], box.second[2], box.second[3]);
            return 0;
        }
        auto profile = labelFlexoProfile();
        if (argc > 2 && std::strcmp(argv[2], "objects") == 0) {
            PageObjects objects;
            if (!engine.scanObjects(0, &objects, &error)) return 2;
            for (const auto& object : objects.objects)
                std::printf("object %d kind=%d image_cs=%s kind=%d icc=%d indexed=%d bpc=%d ppi=%.0f\n",
                    object.id, static_cast<int>(object.kind), object.imageColorspace.c_str(),
                    static_cast<int>(object.imageColorSpaceKind), object.imageIccBased,
                    object.imageIndexed, object.imageBitsPerComponent, object.imagePpiX);
            for (const auto& finding : runPreflight(objects, profile)) {
                std::printf("finding %s objects:", finding.code.c_str());
                for (int id : finding.objectIds) std::printf(" %d", id);
                std::puts("");
            }
            return 0;
        }
        if (argc > 2 && std::strcmp(argv[2], "no-reverse") == 0)
            profile.rules["reverse-text-small"].enabled = false;
        std::map<std::string, double> times;
        std::map<std::string, int> counts;
        auto start = std::chrono::steady_clock::now();
        const auto reports = preflightDocument(engine, profile, nullptr, {},
            [&](int, const char* phase, double ms) { times[phase] += ms; ++counts[phase]; });
        for (const auto& entry : times)
            std::printf("%s: %.2f ms (%d pages)\n", entry.first.c_str(), entry.second, counts[entry.first]);
        std::printf("total: %.2f ms (%zu pages)\n",
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(), reports.size());
        return 0;
    }
    testCompositeBasic();
    testPlateRegionComparison();
    testMirroredRegionComparison();
    testHideAndSolo();
    testTacHighlight();
    testBadInput();
    testWireFormat();
    testLabAnalytic();
    testEngineWithoutDocument();
    testHitTest();
    testSameColorAndTable();
    testDescribe();
    testScanWithoutDocument();
    testReplaceRules();
    testReplaceFileErrors();
    testPreflight();
    testPreflightDocument();
    testGeometryChecks();
    testBleedCoverage();
    testPreflightProfiles();
    testNewPreflightRules();
    testSpotUnused();
    testPreflightExportFormats();
#if PDFFIX_HAVE_MUPDF
    testIccImageFixture();
    testLazyReverseRaster();
    testSpotUnusedFixture();
    testPageBoxes();
    testFixups();
#endif
    testTextOutline();
    testSpotPlateMapping();
    if (g_failures == 0) std::puts("core_test: all passed");
    return g_failures == 0 ? 0 : 1;
}
