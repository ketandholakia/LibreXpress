// image_inspection_test: Qt-free regression test for the Phase 7 image-inspection foundation.
//
// Sections
//   meta        Known / ConfirmedAbsent / Unavailable / Unsupported / Malformed invariants
//   keys        resource-key conventions (XObject vs inline, container scopes), strict parsing
//   model       inventory validation: optional PageObject links, no fabricated identity, completeness
//   reuse       reuse counts with page/document scope and completeness
//   analytic    geometry against hand-derived closed forms (rotation, mirror, shear, singular, invalid)
//   corpus      geometry against the 4,110-case 120-digit reference (testdata/phase7_ppi_reference.csv)
//   fixture     geometry against the analytic expectations of testdata/phase7_images.pdf
//   manifest    SHA-256 of the committed fixtures (testdata/phase7_fixtures.sha256)
//   mupdf       every fixture page scans through the unchanged production scanner, repeated open/close
//   cancel      cancellation primitives, page-job runner, generation staleness, and a bounded experimental
//               multi-page scan workflow over real fixtures (same thread and cross-thread)
//
// Expected values never come from the code under test.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <mupdf/fitz.h>

#include "Cancellation.h"
#include "ImageGeometry.h"
#include "ImageInspection.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"

#ifndef PDFFIX_TESTDATA_DIR
#error "PDFFIX_TESTDATA_DIR must be defined"
#endif

using namespace pdffix;

namespace {

int g_checks = 0, g_failures = 0;
std::string g_section;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        if (g_failures <= 200) std::fprintf(stderr, "FAIL [%s] %s\n", g_section.c_str(), what.c_str());
    }
}

void section(const char* name) {
    g_section = name;
    std::printf("-- %s\n", name);
}

std::string dataPath(const std::string& name) { return std::string(PDFFIX_TESTDATA_DIR) + "/" + name; }

bool relClose(double got, double want, double tol) {
    if (want == 0) return std::fabs(got) <= tol;
    return std::fabs(got - want) <= tol * std::fabs(want);
}

std::string fmtd(double v) {
    char b[64];
    std::snprintf(b, sizeof b, "%.17g", v);
    return b;
}

std::vector<std::string> splitCsv(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    bool q = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (q) {
            if (ch == '"' && i + 1 < line.size() && line[i + 1] == '"') { cur += '"'; ++i; }
            else if (ch == '"') q = false;
            else cur += ch;
        } else if (ch == '"') q = true;
        else if (ch == ',') { out.push_back(cur); cur.clear(); }
        else if (ch != '\r') cur += ch;
    }
    out.push_back(cur);
    return out;
}

std::vector<std::map<std::string, std::string>> readCsv(const std::string& path) {
    std::vector<std::map<std::string, std::string>> rows;
    std::ifstream in(path, std::ios::binary);
    std::string line;
    if (!std::getline(in, line)) return rows;
    const auto header = splitCsv(line);
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        const auto f = splitCsv(line);
        std::map<std::string, std::string> r;
        for (size_t i = 0; i < header.size() && i < f.size(); ++i) r[header[i]] = f[i];
        rows.push_back(std::move(r));
    }
    return rows;
}

PlacementGeometry geo(double a, double b, double c, double d, double e, double f, int w, int h) {
    const double m[6] = {a, b, c, d, e, f};
    return computePlacementGeometry(m, w, h);
}

/** Every value a geometry reports must be finite; resolutions must be strictly positive. */
void checkNoMisleadingValues(const PlacementGeometry& g, const std::string& what) {
    auto fin = [&](const std::optional<double>& v, const char* n, bool positive) {
        if (!v) return;
        check(std::isfinite(*v) && (!positive || *v > 0), what + ": " + n + " = " + fmtd(*v));
    };
    fin(g.ppiU, "ppiU", true);
    fin(g.ppiV, "ppiV", true);
    fin(g.ppiMin, "ppiMin", true);
    fin(g.ppiMax, "ppiMax", true);
    fin(g.axisRatio, "axisRatio", true);
    fin(g.distortionRatio, "distortionRatio", true);
    fin(g.edgeUPt, "edgeU", false);
    fin(g.edgeVPt, "edgeV", false);
    fin(g.areaPt2, "area", false);
    fin(g.rotationDeg, "rotation", false);
    fin(g.skewDeg, "skew", false);
    for (const auto& c : g.corners)
        if (c) check(std::isfinite(c->x) && std::isfinite(c->y), what + ": corner not finite");
    const bool hasRes = g.ppiMin.has_value();
    check(hasRes == (g.cls != PlacementClass::Invalid), what + ": resolution present <=> not Invalid");
    check(g.ppiMax.has_value() == (g.cls == PlacementClass::Normal || g.cls == PlacementClass::NearSingular),
          what + ": ppiMax present <=> Normal/NearSingular");
    if (g.ppiMin && g.ppiMax) check(*g.ppiMin <= *g.ppiMax * (1 + 1e-15), what + ": ppiMin > ppiMax");
    if (g.ppiMin && g.ppiU && g.ppiV)
        check(*g.ppiMin <= std::min(*g.ppiU, *g.ppiV) * (1 + 1e-15), what + ": worst direction above an axis value");
}

// =============================================================================================
void testMeta() {
    section("meta");
    Meta<int> unset;
    check(unset.state() == MetaState::Unavailable && unset.reason() == MetaReason::NotReadYet && !unset.get(),
          "default is Unavailable(NotReadYet), no value");
    auto k = Meta<int>::known(0);
    check(k.isKnown() && k.value() == 0 && k.consistent(), "Known(0) keeps the value 0 distinct from absence");
    auto a = Meta<MaskKind>::absent();
    check(a.isConfirmedAbsent() && !a.get() && a.consistent(), "ConfirmedAbsent has no value");
    auto u = Meta<MaskKind>::unavailable(MetaReason::InlineDictionaryDiscarded);
    check(!u.isKnown() && !u.isConfirmedAbsent() && u.reason() == MetaReason::InlineDictionaryDiscarded,
          "Unavailable mask is not 'no mask'");
    auto s = Meta<std::string>::unsupported("JBIG2Globals");
    check(s.state() == MetaState::Unsupported && s.detail() == "JBIG2Globals", "Unsupported keeps its detail");
    auto m = Meta<int>::malformed("/Width -5");
    check(m.state() == MetaState::Malformed && !m.get(), "Malformed has no value");
    check(std::string(metaStateName(MetaState::ConfirmedAbsent)) == "ConfirmedAbsent", "state names");
}

void testKeys() {
    section("keys");
    check(xobjectKey(45) == "x45", "xobject key");
    check(inlineKey(pageContainer(3), 0) == "i:p3:0", "inline key on page");
    check(inlineKey(formContainer(12), 2) == "i:f12:2", "inline key in form");
    check(inlineKey(kUnscopedContainer, 0) == "i:?:0", "inline key in unnamed scope");
    auto px = parseImageKey("x45");
    check(px && px->origin == ImageOrigin::XObject && px->xref == 45, "parse xobject");
    auto pi = parseImageKey("i:f12:2");
    check(pi && pi->origin == ImageOrigin::Inline && pi->container == "f12" && pi->ordinal == 2, "parse inline");
    for (const char* bad : {"", "x", "x0", "x-3", "x+3", "x03", "y4", "i:", "i:p3", "i:p3:", "i:q3:0", "i:f0:1",
                            "i:p3:-1", "i:p:0", "i:p3:01", "X45", "x45 ", "inline:p3:n2"})
        check(!parseImageKey(bad), std::string("rejects key '") + bad + "'");
}

ImageInventory goodInventory() {
    ImageInventory inv;
    inv.generation = 7;
    inv.requestedPages = {0, 1};
    inv.pageStates = {PageScanState::Scanned, PageScanState::Scanned};
    inv.status = InventoryStatus::Complete;
    ImageResource x;
    x.key = xobjectKey(4);
    x.origin = ImageOrigin::XObject;
    x.xref = 4;
    x.widthPx = Meta<int>::known(300);
    x.heightPx = Meta<int>::known(300);
    x.filterChain = Meta<std::vector<std::string>>::known({"FlateDecode"});
    x.mask = Meta<MaskKind>::absent();
    ImageResource in;
    in.key = inlineKey(pageContainer(0), 0);
    in.origin = ImageOrigin::Inline;
    in.filterChain = Meta<std::vector<std::string>>::unavailable(MetaReason::InlineDictionaryDiscarded);
    in.mask = Meta<MaskKind>::unavailable(MetaReason::InlineDictionaryDiscarded);
    inv.resources = {x, in};
    auto obs = [](int page, int ord, std::optional<int> id, std::optional<std::string> key, ImageOrigin o,
                  ObservationDisposition d) {
        ImageObservation ob;
        ob.pageIndex = page;
        ob.paintOrdinal = ord;
        ob.disposition = d;
        ob.objectId = id;
        if (id) ob.clippedBounds = BoundsPt{0, 0, 10, 10};
        ob.resourceKey = std::move(key);
        ob.origin = o;
        ob.formPath = Meta<std::vector<int>>::known({});
        ob.placement.geometry = geo(72, 0, 0, 72, 0, 0, 300, 300);
        return ob;
    };
    inv.observations = {
        obs(0, 0, 0, xobjectKey(4), ImageOrigin::XObject, ObservationDisposition::Selectable),
        obs(0, 1, std::nullopt, xobjectKey(4), ImageOrigin::XObject, ObservationDisposition::ClippedAway),
        obs(0, 2, 1, inlineKey(pageContainer(0), 0), ImageOrigin::Inline, ObservationDisposition::Selectable),
        obs(1, 0, std::nullopt, xobjectKey(4), ImageOrigin::XObject, ObservationDisposition::InsidePatternTile),
        obs(1, 1, 0, std::nullopt, ImageOrigin::Unknown, ObservationDisposition::Selectable),  // identity unavailable
    };
    return inv;
}

bool hasProblem(const ImageInventory& inv, const std::string& needle) {
    for (const auto& p : validateInventory(inv))
        if (p.find(needle) != std::string::npos) return true;
    return false;
}

void testModel() {
    section("model");
    ImageInventory inv = goodInventory();
    const auto problems = validateInventory(inv);
    for (const auto& p : problems) std::fprintf(stderr, "  unexpected: %s\n", p.c_str());
    check(problems.empty(), "reference inventory is valid (observations without PageObjects, Unknown origin)");
    check(inv.isComplete(), "complete inventory reports complete");

    {   // a PageObject id must never be attached to an unrecorded paint
        auto b = inv; b.observations[1].objectId = 5; b.observations[1].clippedBounds = BoundsPt{};
        check(hasProblem(b, "objectId must be present exactly when Selectable"), "no id on ClippedAway");
    }
    {   auto b = inv; b.observations[0].objectId.reset();
        check(hasProblem(b, "objectId must be present exactly when Selectable"), "Selectable needs an id");
    }
    {   auto b = inv; b.observations[2].objectId = 0;
        check(hasProblem(b, "shared by two observations"), "one PageObject cannot back two observations");
    }
    {   auto b = inv; b.observations[4].resourceKey = xobjectKey(4);
        check(hasProblem(b, "Unknown origin with a resource key"), "Unknown origin never gets a guessed key");
    }
    {   auto b = inv; b.observations[0].resourceKey = xobjectKey(99);
        check(hasProblem(b, "not in inventory"), "dangling resource key");
    }
    {   auto b = inv; b.observations[0].origin = ImageOrigin::Inline;
        check(hasProblem(b, "origin does not match key"), "origin/key mismatch");
    }
    {   auto b = inv; b.resources[1].filterChain = Meta<std::vector<std::string>>::known({});
        check(hasProblem(b, "inline filter chain claimed Known"), "inline filter chain cannot be Known");
    }
    {   auto b = inv; b.resources[0].xref = 5;
        check(hasProblem(b, "xref does not match key"), "xref/key mismatch");
    }
    {   auto b = inv; b.resources.push_back(b.resources[0]);
        check(hasProblem(b, "duplicate key"), "duplicate resource");
    }
    {   auto b = inv; b.observations[1].paintOrdinal = 0;
        check(hasProblem(b, "paint ordinal"), "duplicate paint ordinal");
    }
    {   auto b = inv; b.resources[0].widthPx = Meta<int>::unavailable(MetaReason::None);
        check(hasProblem(b, "Unavailable without a reason"), "Unavailable must say why");
    }
    {   // partial results must not pass as complete
        auto b = inv; b.pageStates[1] = PageScanState::Cancelled;
        check(hasProblem(b, "Complete inventory with unscanned"), "Complete status with a cancelled page");
        check(hasProblem(b, "not Scanned"), "observations on a cancelled page");
        check(!b.isComplete(), "isComplete false with a cancelled page");
        b.status = InventoryStatus::Cancelled;
        b.observations.erase(std::remove_if(b.observations.begin(), b.observations.end(),
                                            [](const ImageObservation& o) { return o.pageIndex == 1; }),
                             b.observations.end());
        check(validateInventory(b).empty(), "Cancelled inventory without page-1 data is valid");
        check(!b.isComplete(), "Cancelled inventory is not complete");
    }
    {   auto b = inv; b.status = InventoryStatus::Cancelled;
        check(hasProblem(b, "Cancelled inventory with every page scanned"), "Cancelled needs an unscanned page");
    }
    {   auto b = inv; b.pageStates[0] = PageScanState::Failed; b.status = InventoryStatus::CompleteWithFailures;
        b.observations.erase(b.observations.begin(), b.observations.begin() + 3);
        check(validateInventory(b).empty(), "CompleteWithFailures with a failed page is valid");
        check(!b.isComplete(), "CompleteWithFailures is not complete");
    }
    {   ImageInventory e;
        check(validateInventory(e).empty() && !e.isComplete(), "empty NotStarted inventory");
        e.resources.push_back(inv.resources[0]);
        check(hasProblem(e, "NotStarted inventory has data"), "NotStarted cannot carry data");
    }
}

void testReuse() {
    section("reuse");
    ImageInventory inv = goodInventory();
    auto r = reuseCount(inv, xobjectKey(4), 0);
    check(r.onPage == 2 && r.selectableOnPage == 1 && r.inDocument == 3 && r.documentCountComplete && r.pageScanned,
          "x4: 2 on page 0 (1 selectable), 3 in document, complete");
    auto r1 = reuseCount(inv, xobjectKey(4), 1);
    check(r1.onPage == 1 && r1.selectableOnPage == 0, "x4 on page 1: pattern-tile observation, not selectable");
    inv.pageStates[1] = PageScanState::NotScanned;
    inv.status = InventoryStatus::Cancelled;
    inv.observations.erase(std::remove_if(inv.observations.begin(), inv.observations.end(),
                                          [](const ImageObservation& o) { return o.pageIndex == 1; }),
                           inv.observations.end());
    auto r2 = reuseCount(inv, xobjectKey(4), 0);
    check(r2.inDocument == 2 && !r2.documentCountComplete, "incomplete inventory: 'at least 2'");
    auto r3 = reuseCount(inv, xobjectKey(4), 1);
    check(!r3.pageScanned && r3.onPage == 0, "unscanned page: count is meaningless and flagged");
}

// =============================================================================================
void expectAxes(const PlacementGeometry& g, double ppiU, double ppiV, double ppiMin, double ppiMax, double rot,
                double skew, std::optional<bool> mirrored, const std::string& what) {
    checkNoMisleadingValues(g, what);
    check(g.ppiU && relClose(*g.ppiU, ppiU, 1e-13), what + " ppiU " + (g.ppiU ? fmtd(*g.ppiU) : "none"));
    check(g.ppiV && relClose(*g.ppiV, ppiV, 1e-13), what + " ppiV " + (g.ppiV ? fmtd(*g.ppiV) : "none"));
    check(g.ppiMin && relClose(*g.ppiMin, ppiMin, 1e-13), what + " ppiMin " + (g.ppiMin ? fmtd(*g.ppiMin) : "none"));
    check(g.ppiMax && relClose(*g.ppiMax, ppiMax, 1e-13), what + " ppiMax " + (g.ppiMax ? fmtd(*g.ppiMax) : "none"));
    if (g.rotationDeg) {
        double d = std::fabs(*g.rotationDeg - rot);
        d = std::min(d, 360 - d);
        check(d < 1e-9, what + " rotation " + fmtd(*g.rotationDeg));
    } else check(false, what + " rotation missing");
    check(g.skewDeg && std::fabs(*g.skewDeg - skew) < 1e-9, what + " skew " + (g.skewDeg ? fmtd(*g.skewDeg) : "none"));
    check(g.mirrored == mirrored, what + " mirrored");
}

void testAnalytic() {
    section("analytic");
    const double pi = 3.14159265358979323846;
    // Upright: 300 x 200 px on 72 x 48 pt -> 300 ppi both ways, corners exactly the rectangle.
    {
        auto g = geo(72, 0, 0, 48, 10, 20, 300, 200);
        expectAxes(g, 300, 300, 300, 300, 0, 0, false, "upright");
        check(g.cls == PlacementClass::Normal, "upright Normal");
        check(g.corners[0]->x == 10 && g.corners[0]->y == 20 && g.corners[2]->x == 82 && g.corners[2]->y == 68, "upright corners");
        check(*g.edgeUPt == 72 && *g.edgeVPt == 48 && *g.areaPt2 == 72.0 * 48.0, "upright edges and area");
        check(*g.axisRatio == 1 && *g.distortionRatio == 1, "upright ratios");
    }
    // Uniform scale family
    for (double s : {0.5, 1.0, 7.2, 72.0, 1000.0}) {
        auto g = geo(s, 0, 0, s, 0, 0, 100, 100);
        const double p = 7200.0 / s;
        expectAxes(g, p, p, p, p, 0, 0, false, "uniform " + fmtd(s));
    }
    // Non-uniform: 2:1
    {
        auto g = geo(72, 0, 0, 144, 0, 0, 300, 300);
        expectAxes(g, 300, 150, 150, 300, 0, 0, false, "non-uniform");
        check(*g.axisRatio == 2 && relClose(*g.distortionRatio, 2, 1e-15), "non-uniform ratios");
    }
    // Rotation (counter-clockwise on the page, y down): U = s(cos t, -sin t), V = s(sin t, cos t)
    for (double deg : {0.0, 30.0, 45.0, 90.0, 135.0, 180.0, 270.0, 359.5}) {
        const double t = deg * pi / 180, sx = 100, sy = 60;
        auto g = geo(sx * std::cos(t), -sx * std::sin(t), sy * std::sin(t), sy * std::cos(t), 0, 0, 1000, 600);
        expectAxes(g, 720, 720, 720, 720, deg, 0, false, "rotation " + fmtd(deg));
    }
    // Reflection: mirrored placements keep their PPI, flip `mirrored`
    {
        auto g = geo(-100, 0, 0, 100, 0, 0, 400, 300);
        expectAxes(g, 288, 216, 216, 288, 180, 0, true, "mirror-x");
        auto h = geo(100, 0, 0, -100, 0, 0, 400, 300);
        expectAxes(h, 288, 216, 216, 288, 0, 0, true, "mirror-y");
        auto r = geo(-100, 0, 0, -100, 0, 0, 400, 300);
        expectAxes(r, 288, 216, 216, 288, 180, 0, false, "rotate-180 (two mirrors)");
    }
    // Shear: U = (100, 0), V = (50k, 50); 500 x 250 px. Singular values of J = [[0.2, 50k/250], [0, 0.2]]
    // from the textbook closed form in long double (well-conditioned here; independent of the production code).
    for (double k : {0.1, 0.5, 1.0, 2.0, 5.0}) {
        const long double p = 100.0L / 500, q = 50.0L * k / 250, s = 50.0L / 250;
        const long double T = p * p + q * q + s * s, D = p * s;
        const long double S1 = std::sqrt((T + std::sqrt(T * T - 4 * D * D)) / 2), S2 = D / S1;
        auto g = geo(100, 0, 50 * k, 50, 0, 0, 500, 250);
        expectAxes(g, 360, 72.0 * 250 / std::hypot(50.0 * k, 50.0), double(72 / S1), double(72 / S2), 0,
                   std::atan(k) * 180 / pi, false, "shear k=" + fmtd(k));
        check(*g.ppiMin < std::min(*g.ppiU, *g.ppiV), "shear: worst direction below both axes");
        check(*g.distortionRatio > *g.axisRatio, "shear: principal distortion exceeds axis ratio");
    }
    // Combined rotate + non-uniform + mirror: PPI equals the unrotated, unmirrored values.
    {
        const double t = 1.1;
        auto g = geo(-80 * std::cos(t), 80 * std::sin(t), 40 * std::sin(t), 40 * std::cos(t), 5, 5, 800, 400);
        expectAxes(g, 720, 720, 720, 720, std::fmod(t * 180 / pi + 180, 360), 0, true, "combined");
    }
    // Singular: parallel non-zero columns -> Collapsed; ppiMin = 72 / |J|_F, no ppiMax / distortion / mirroring.
    {
        auto g = geo(100, 0, 50, 0, 0, 0, 300, 300);
        checkNoMisleadingValues(g, "collapsed-parallel");
        check(g.cls == PlacementClass::Collapsed, "collapsed-parallel class");
        check(g.ppiMin && relClose(*g.ppiMin, 72.0 / std::hypot(100.0 / 300, 50.0 / 300), 1e-15), "collapsed ppiMin");
        check(!g.ppiMax && !g.distortionRatio && !g.mirrored, "collapsed: no ppiMax, distortion, mirroring");
        check(*g.areaPt2 == 0 && g.skewDeg && std::fabs(*g.skewDeg - 90) < 1e-12, "collapsed: zero area, 90 degree skew");
    }
    {
        auto g = geo(3, 4, 6, 8, 0, 0, 300, 300);
        check(g.cls == PlacementClass::Collapsed && *g.areaPt2 == 0, "collapsed 3-4-5 exact det 0 via FMA");
    }
    // Near-singular: valid, flagged, both directions present.
    for (int e = 5; e <= 8; ++e) {
        const double eps = std::pow(10.0, -e);
        auto g = geo(100, 0, 0, 100 * eps, 0, 0, 100, 100);
        checkNoMisleadingValues(g, "near-singular 1e-" + std::to_string(e));
        check(g.cls == PlacementClass::NearSingular, "near-singular class 1e-" + std::to_string(e));
        check(relClose(*g.ppiMax, 72.0 / eps, 1e-14) && *g.ppiMin == 72.0, "near-singular values");
    }
    {
        auto g = geo(100, 0, 0, 100e-10, 0, 0, 100, 100);
        check(g.cls == PlacementClass::Collapsed, "ratio 1e-10 is Collapsed");
    }
    // Invalid: zero axis, zero matrix, bad pixel sizes, non-finite or overflowing input.
    auto invalid = [&](const PlacementGeometry& g, bool cornersExpected, const std::string& what) {
        checkNoMisleadingValues(g, what);
        check(g.cls == PlacementClass::Invalid, what + " Invalid");
        check(!g.ppiU && !g.ppiV && !g.ppiMin && !g.ppiMax && !g.axisRatio && !g.distortionRatio,
              what + ": no resolution of any kind");
        check(g.corners[0].has_value() == cornersExpected, what + " corners");
    };
    invalid(geo(100, 0, 0, 0, 0, 0, 300, 300), true, "one zero column");
    invalid(geo(0, 0, 0, 0, 0, 0, 300, 300), true, "zero matrix");
    invalid(geo(72, 0, 0, 72, 0, 0, 0, 300), true, "width 0");
    invalid(geo(72, 0, 0, 72, 0, 0, 300, -1), true, "height -1");
    invalid(geo(NAN, 0, 0, 72, 0, 0, 300, 300), false, "NaN");
    invalid(geo(72, INFINITY, 0, 72, 0, 0, 300, 300), false, "+inf");
    invalid(geo(72, 0, 0, 72, -INFINITY, 0, 300, 300), false, "-inf translation");
    invalid(geo(1e200, 0, 0, 1e200, 0, 0, 300, 300), true, "determinant overflow");
    invalid(geo(1e-320, 0, 0, 1e-320, 0, 0, 300, 300), true, "sub-normal axis (resolution overflow)");
    {
        auto g = geo(72, 0, 0, 72, 0, 0, 0, 300);
        check(g.edgeUPt && *g.edgeUPt == 72 && g.areaPt2 && *g.areaPt2 == 72.0 * 72.0,
              "invalid pixel size still reports placement geometry");
    }
    // Orthogonal fast path reproduces today's per-axis minimum bit-for-bit.
    for (double deg : {0.0, 90.0, 180.0, 270.0}) {
        const double t = deg * pi / 180;
        const double c = std::round(std::cos(t)), s = std::round(std::sin(t));
        auto g = geo(37.3 * c, -37.3 * s, 91.1 * s, 91.1 * c, 0, 0, 413, 977);
        check(*g.ppiMin == std::min(*g.ppiU, *g.ppiV) && *g.ppiMax == std::max(*g.ppiU, *g.ppiV),
              "orthogonal " + fmtd(deg) + ": ppiMin == min(ppiU, ppiV) exactly");
    }
    check(differenceOfProducts(3, 8, 4, 6) == 0, "FMA difference of products exact");
    check(differenceOfProducts(1e8 + 1, 1e8 - 1, 1e8, 1e8) == -1, "difference of products, cancellation-free");
}

// =============================================================================================
void testCorpus() {
    section("corpus");
    const auto rows = readCsv(dataPath("phase7_ppi_reference.csv"));
    check(rows.size() == 4110, "corpus has 4110 cases (got " + std::to_string(rows.size()) + ")");
    std::map<std::string, double> maxErr;
    std::map<std::string, int> classOk, count;
    int zeroAxisRule = 0;
    double worst = 0;
    std::string worstWhat;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& r = rows[i];
        const std::string cat = r.at("category");
        double m[6] = {0, 0, 0, 0, 0, 0};
        const char* names[4] = {"a", "b", "c", "d"};
        for (int k = 0; k < 4; ++k) m[k] = double(std::strtof(r.at(names[k]).c_str(), nullptr));
        const int w = std::atoi(r.at("w").c_str()), h = std::atoi(r.at("h").c_str());
        const PlacementGeometry g = computePlacementGeometry(m, w, h);
        const std::string what = "case " + std::to_string(i) + " (" + cat + ")";
        checkNoMisleadingValues(g, what);
        ++count[cat];
        std::string want = r.at("class");
        // Plan 5.5 / amendment 1: a zero-length image axis is Invalid (it paints nothing), even where the
        // reference's singular-value ratio alone would say Collapsed.
        const bool zeroAxis = (m[0] == 0 && m[1] == 0) || (m[2] == 0 && m[3] == 0);
        if (zeroAxis && want != "Invalid") { want = "Invalid"; ++zeroAxisRule; }
        const bool clsOk = want == placementClassName(g.cls);
        check(clsOk, what + " class " + placementClassName(g.cls) + " vs " + want);
        if (clsOk) ++classOk[cat];
        if (g.cls == PlacementClass::Invalid) continue;
        auto cmp = [&](const char* col, const std::optional<double>& v) {
            const std::string& ref = r.at(col);
            if (ref.empty()) { check(!v, what + " " + col + " must be absent"); return; }
            if (!v) { check(false, what + " " + col + " missing"); return; }
            const double want = std::strtod(ref.c_str(), nullptr);
            const double e = std::fabs(*v - want) / std::fabs(want);
            maxErr[cat] = std::max(maxErr[cat], e);
            if (e > worst) { worst = e; worstWhat = what + " " + col; }
            check(e <= 1e-14, what + " " + col + " rel err " + fmtd(e));
        };
        cmp("ppiU", g.ppiU);
        cmp("ppiV", g.ppiV);
        cmp("ppiMin", g.ppiMin);
        // Collapsed (sigma2/sigma1 < 1e-9): the best-direction value is reported as absent by design (plan 5.5),
        // even where the reference has a finite but meaningless 72/sigma2.
        if (g.cls == PlacementClass::Collapsed) check(!g.ppiMax, what + " collapsed: ppiMax absent");
        else cmp("ppiMax", g.ppiMax);
    }
    std::printf("   %-22s %6s %12s %s\n", "category", "n", "max rel err", "class ok");
    for (const auto& c : count)
        std::printf("   %-22s %6d %12.3e %d/%d\n", c.first.c_str(), c.second, maxErr[c.first], classOk[c.first], c.second);
    std::printf("   worst: %.3e at %s; zero-axis cases reclassified Invalid by rule: %d\n", worst, worstWhat.c_str(), zeroAxisRule);
}

void testFixtureExpectations() {
    section("fixture");
    const auto rows = readCsv(dataPath("phase7_images_expected.csv"));
    check(rows.size() >= 76, "expectation table present");
    int compared = 0;
    double worst = 0;
    for (const auto& r : rows) {
        if (r.at("ppiMin").empty()) continue;  // malformed/observational rows without a reference value
        const double uu = std::strtod(r.at("userunit").c_str(), nullptr);
        double m[6];
        const char* cols[6] = {"a", "b", "c", "d", "e", "f"};
        for (int k = 0; k < 6; ++k) m[k] = std::strtod(r.at(cols[k]).c_str(), nullptr) * (k < 4 ? uu : 1.0);
        const int w = std::atoi(r.at("w").c_str()), h = std::atoi(r.at("h").c_str());
        const auto g = computePlacementGeometry(m, w, h);
        const std::string what = r.at("case") + "/" + r.at("sub");
        checkNoMisleadingValues(g, what);
        const bool zeroAxis = (m[0] == 0 && m[1] == 0) || (m[2] == 0 && m[3] == 0);
        if (zeroAxis) { check(g.cls == PlacementClass::Invalid, what + " zero axis is Invalid"); continue; }
        auto cmp = [&](const char* col, const std::optional<double>& v) {
            const std::string& ref = r.at(col);
            if (ref.empty() || ref == "inf") { check(!v, what + " " + col + " must be absent"); return; }
            const double want = std::strtod(ref.c_str(), nullptr);
            check(v && relClose(*v, want, 1e-10), what + " " + col + " " + (v ? fmtd(*v) : "none") + " vs " + ref);
            if (v) worst = std::max(worst, std::fabs(*v - want) / want);
        };
        cmp("ppiU", g.ppiU);
        cmp("ppiV", g.ppiV);
        cmp("ppiMin", g.ppiMin);
        cmp("ppiMax", g.ppiMax);
        ++compared;
    }
    std::printf("   %d fixture placements compared, worst rel err %.3e (reference printed to 12 digits)\n", compared, worst);
    check(compared >= 60, "most fixture rows carry a reference");
}

std::string sha256File(const std::string& path, bool* ok) {
    std::ifstream in(path, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    *ok = bool(in) || in.eof();
    fz_sha256 st;
    unsigned char digest[32];
    fz_sha256_init(&st);
    fz_sha256_update(&st, reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
    fz_sha256_final(&st, digest);
    char hex[65];
    for (int i = 0; i < 32; ++i) std::snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    return std::string(hex, 64);
}

void testManifest() {
    section("manifest");
    std::ifstream in(dataPath("phase7_fixtures.sha256"), std::ios::binary);
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        check(line.find('\r') == std::string::npos, "manifest is LF");
        std::istringstream ss(line);
        std::string want, name;
        ss >> want >> name;
        bool ok = false;
        const std::string got = sha256File(dataPath(name), &ok);
        check(ok && got == want, name + " sha256 " + got + " (pinned " + want + "): regenerate with the generator, "
                                         "review the diff, then update phase7_fixtures.sha256 deliberately");
        ++n;
    }
    check(n == 7, "manifest lists the seven committed fixtures (3 from Phase 7.1, 2 from Phase 7.3, 2 from Phase 7.5)");
}

void testMupdf() {
    section("mupdf");
    // The unchanged production scanner must handle every page, including the malformed-image page,
    // and repeated open/close must leave nothing behind (engine-level lifetime).
    int imageObjects = 0;
    for (int round = 0; round < 3; ++round) {
        PdfSeparationEngine engine;
        std::string err;
        check(engine.loadDocument(dataPath("phase7_images.pdf"), &err), "open phase7_images.pdf: " + err);
        check(engine.pageCount() == 20, "20 fixture pages");
        int imgs = 0;
        for (int p = 0; p < engine.pageCount(); ++p) {
            PageObjects po;
            check(engine.scanObjects(p, &po, &err), "scan page " + std::to_string(p) + ": " + err);
            for (const auto& o : po.objects)
                if (o.kind == ObjKind::Image || o.kind == ObjKind::ImageMask) ++imgs;
        }
        if (round == 0) imageObjects = imgs;
        check(imgs == imageObjects, "same image object count every round");
        engine.closeDocument();
    }
    std::printf("   production scanner: %d image objects on 20 pages, stable over 3 open/scan/close rounds\n", imageObjects);
    check(imageObjects >= 57, "every row expecting one paint has a PageObject");
}

}  // namespace

void runCancellationTests();

int main() {
    std::printf("image_inspection_test\n");
    testMeta();
    testKeys();
    testModel();
    testReuse();
    testAnalytic();
    testCorpus();
    testFixtureExpectations();
    testManifest();
    testMupdf();
    runCancellationTests();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}


// =============================================================================================
// Cancellation (Phase 7.1 foundation). Production integration and latency are Phase 7.4.
// =============================================================================================
namespace {

std::vector<int> range(int n) {
    std::vector<int> v;
    for (int i = 0; i < n; ++i) v.push_back(i);
    return v;
}

/** Prefix of Scanned pages, then only NotScanned (no page scanned after the first unscanned one). */
bool scannedPrefixThenNotScanned(const PagedJobReport& r, int* scannedOut) {
    int scanned = 0;
    bool tail = false;
    for (PageScanState s : r.pageStates) {
        if (s == PageScanState::Scanned) {
            if (tail) return false;
            ++scanned;
        } else if (s == PageScanState::NotScanned || s == PageScanState::Cancelled) {
            tail = true;
        } else {
            return false;
        }
    }
    *scannedOut = scanned;
    return true;
}

/** Hash of a rendered page: every ink plane's pixels. */
std::string renderHash(PdfSeparationEngine& engine, int page) {
    PageSeparation sep;
    std::string err;
    if (!engine.extractPage(page, 300, &sep, &err)) return "render failed: " + err;
    fz_sha256 st;
    unsigned char digest[32];
    fz_sha256_init(&st);
    for (const InkPlane& p : sep.planes) fz_sha256_update(&st, p.pixels.data(), p.pixels.size());
    fz_sha256_final(&st, digest);
    char hex[65];
    for (int i = 0; i < 32; ++i) std::snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    return std::to_string(sep.widthPx) + "x" + std::to_string(sep.heightPx) + ":" + hex;
}

std::string objectsSignature(PdfSeparationEngine& engine, int page) {
    PageObjects po;
    std::string err;
    if (!engine.scanObjects(page, &po, &err)) return "scan failed";
    std::string s = std::to_string(po.objects.size());
    for (const auto& o : po.objects) {
        char b[128];
        std::snprintf(b, sizeof b, "|%d:%d:%.3f,%.3f,%.3f,%.3f:%.4f,%.4f", o.id, int(o.kind), o.x0, o.y0, o.x1, o.y1,
                      o.imagePpiX, o.imagePpiY);
        s += b;
    }
    return s;
}

/**
 * Bounded EXPERIMENTAL workflow for 7.1 only: one page step = the unchanged production scanObjects();
 * every image PageObject becomes a Selectable observation with no identity (the 7.2 adapter does not
 * exist yet: origin Unknown, IdentityDisabled) and no placement geometry (PageObject carries no CTM).
 * Data are staged per page and only merged when the page completes, as the production job must.
 */
struct ExperimentalInventoryJob {
    PdfSeparationEngine* engine = nullptr;
    ImageInventory staged;
    std::atomic<int> pagesDone{0};
    int cancelAfterPage = -1;              // same-thread cancellation point (-1 = never)
    CancellationSource* source = nullptr;
    int midPageCancelAt = -1;              // page whose step observes cancellation half-way
    int throwOnPage = -1;
    std::chrono::milliseconds perPageDelay{0};
    std::atomic<bool>* requested = nullptr;  // set by the controller right after requestCancel()
    std::atomic<int> startsAfterRequest{0};

    PageStepResult step(int page, const CancellationToken& token, std::string* error) {
        if (requested && requested->load()) ++startsAfterRequest;
        if (page == throwOnPage) throw std::runtime_error("synthetic step failure");
        PageObjects po;
        if (!engine->scanObjects(page, &po, error)) return PageStepResult::Failed;
        std::vector<ImageObservation> pageObs;  // staged: discarded unless the page completes
        int ordinal = 0;
        for (const auto& o : po.objects) {
            if (o.kind != ObjKind::Image && o.kind != ObjKind::ImageMask) continue;
            ImageObservation ob;
            ob.pageIndex = page;
            ob.paintOrdinal = ordinal++;
            ob.disposition = ObservationDisposition::Selectable;
            ob.objectId = o.id;
            ob.clippedBounds = BoundsPt{o.x0, o.y0, o.x1, o.y1};
            ob.origin = ImageOrigin::Unknown;
            ob.formPath = Meta<std::vector<int>>::unavailable(MetaReason::IdentityDisabled);
            pageObs.push_back(std::move(ob));
            if (page == midPageCancelAt && ordinal == 1) {
                if (source) source->requestCancel();
            }
            if (token.isCancellationRequested() && page == midPageCancelAt) return PageStepResult::Cancelled;  // mid-page checkpoint
        }
        if (perPageDelay.count()) std::this_thread::sleep_for(perPageDelay);
        for (auto& ob : pageObs) staged.observations.push_back(std::move(ob));
        ++pagesDone;
        if (page == cancelAfterPage && source) source->requestCancel();
        return PageStepResult::Completed;
    }
};

}  // namespace

void runCancellationTests() {
    section("cancel");
    // --- primitives -------------------------------------------------------------------------
    {
        CancellationToken never;
        check(!never.canBeCancelled() && !never.isCancellationRequested(), "default token never cancels");
        CancellationSource src;
        CancellationToken t = src.token(), copy = t;
        check(t.canBeCancelled() && !t.isCancellationRequested(), "fresh token not cancelled");
        src.requestCancel();
        src.requestCancel();  // idempotent
        check(t.isCancellationRequested() && copy.isCancellationRequested() && src.isCancellationRequested(),
              "cancel reaches every copy");
        GenerationCounter gen;
        const DocumentGeneration g1 = gen.current();
        check(isCurrent(gen, g1), "result of the current generation is accepted");
        const DocumentGeneration g2 = gen.bump();
        check(g2 == g1 + 1 && !isCurrent(gen, g1) && isCurrent(gen, g2), "a bump makes older results stale");
    }
    // --- runner semantics without MuPDF --------------------------------------------------------
    {
        int calls = 0, cleanups = 0;
        auto ok = [&](int, const CancellationToken&, std::string*) { ++calls; return PageStepResult::Completed; };
        auto r = runPagedJob(range(5), CancellationToken(), 3, ok, [&] { ++cleanups; });
        check(r.status == InventoryStatus::Complete && calls == 5 && cleanups == 1 && r.cleanupRan && r.checkpoints == 5 &&
              r.generation == 3, "uncancelled job completes, cleanup once");
        CancellationSource src;
        src.requestCancel();
        calls = cleanups = 0;
        auto pre = runPagedJob(range(5), src.token(), 3, ok, [&] { ++cleanups; });
        int scanned = -1;
        check(pre.status == InventoryStatus::Cancelled && calls == 0 && cleanups == 1 && pre.pagesStarted == 0 &&
              scannedPrefixThenNotScanned(pre, &scanned) && scanned == 0, "cancelled before start: no step runs");
        calls = cleanups = 0;
        auto thrower = [&](int p, const CancellationToken&, std::string* e) {
            ++calls;
            if (p == 2) throw std::runtime_error("boom");
            if (p == 3) { *e = "bad page"; return PageStepResult::Failed; }
            return PageStepResult::Completed;
        };
        auto f = runPagedJob(range(5), CancellationToken(), 3, thrower, [&] { ++cleanups; throw 1; });
        check(f.status == InventoryStatus::CompleteWithFailures && calls == 5 && cleanups == 1 && f.cleanupThrew &&
              f.pageStates[2] == PageScanState::Failed && f.pageErrors[2].find("boom") != std::string::npos &&
              f.pageStates[3] == PageScanState::Failed && f.pageErrors[3] == "bad page",
              "exceptions and failures are per page; a throwing cleanup is contained");
        auto empty = runPagedJob({}, CancellationToken(), 1, ok);
        check(empty.status == InventoryStatus::Complete && empty.cleanupRan, "empty job");
        auto nostep = runPagedJob(range(2), CancellationToken(), 1, PageStep());
        check(nostep.status == InventoryStatus::CompleteWithFailures, "missing step fails pages, does not crash");
    }
    // --- bounded experimental multi-page workflow over real fixtures --------------------------
    PdfSeparationEngine engine;
    std::string err;
    check(engine.loadDocument(dataPath("preflight_big.pdf"), &err), "open preflight_big.pdf: " + err);
    const int pages = engine.pageCount();
    check(pages == 150, "150 pages");
    const std::string renderBefore = renderHash(engine, 0), objectsBefore = objectsSignature(engine, 0);

    {   // same-thread cancellation after page 9 of 150
        CancellationSource src;
        ExperimentalInventoryJob job;
        job.engine = &engine;
        job.source = &src;
        job.cancelAfterPage = 9;
        int cleanups = 0;
        auto r = runPagedJob(range(pages), src.token(), 11,
                             [&](int p, const CancellationToken& t, std::string* e) { return job.step(p, t, e); },
                             [&] { ++cleanups; });
        int scanned = -1;
        check(r.status == InventoryStatus::Cancelled && cleanups == 1, "cancelled job: status Cancelled, cleanup once");
        check(scannedPrefixThenNotScanned(r, &scanned) && scanned == 10 && r.pagesStarted == 10,
              "exactly pages 0..9 scanned, the checkpoint before page 10 stopped the job (got " + std::to_string(scanned) + ")");
        finalizeInventory(&job.staged, r);
        check(!job.staged.isComplete(), "cancelled inventory is never complete");
        const auto problems = validateInventory(job.staged);
        check(problems.empty(), "finalized cancelled inventory is valid");
        std::printf("   same-thread: cancel requested on page 9, %d/%d pages scanned, %d checkpoints\n", scanned, pages, r.checkpoints);
    }
    {   // mid-page cancellation on the image fixture: the interrupted page's staged data are discarded
        PdfSeparationEngine img;
        check(img.loadDocument(dataPath("phase7_images.pdf"), &err), "open phase7_images.pdf");
        CancellationSource src;
        ExperimentalInventoryJob job;
        job.engine = &img;
        job.source = &src;
        job.midPageCancelAt = 1;  // page 1 has 9 image placements
        auto r = runPagedJob(range(img.pageCount()), src.token(), 12,
                             [&](int p, const CancellationToken& t, std::string* e) { return job.step(p, t, e); });
        check(r.status == InventoryStatus::Cancelled && r.pageStates[0] == PageScanState::Scanned &&
              r.pageStates[1] == PageScanState::Cancelled && r.pageStates[2] == PageScanState::NotScanned,
              "mid-page cancellation marks that page Cancelled and stops");
        finalizeInventory(&job.staged, r);
        bool page1 = false;
        for (const auto& o : job.staged.observations) page1 = page1 || o.pageIndex == 1;
        check(!page1 && validateInventory(job.staged).empty() && !job.staged.isComplete(),
              "no observation from the interrupted page survives; result valid and incomplete");
        check(job.staged.observations.size() == 5, "page 0 contributes its 5 observations");
        img.closeDocument();
        check(job.staged.observations.size() == 5 && job.staged.observations[0].objectId.has_value(),
              "results are plain data and remain usable after the document is closed");
    }
    {   // failures and exceptions inside the workflow
        ExperimentalInventoryJob job;
        job.engine = &engine;
        job.throwOnPage = 3;
        auto r = runPagedJob(range(6), CancellationToken(), 13,
                             [&](int p, const CancellationToken& t, std::string* e) { return job.step(p, t, e); });
        check(r.status == InventoryStatus::CompleteWithFailures && r.pageStates[3] == PageScanState::Failed,
              "a throwing page is Failed, the job continues");
        finalizeInventory(&job.staged, r);
        check(!job.staged.isComplete() && validateInventory(job.staged).empty(), "failed page: not complete, valid");
    }
    {   // cross-thread cancellation: worker scans, controller cancels once 5 pages are done
        CancellationSource src;
        ExperimentalInventoryJob job;
        job.engine = &engine;
        job.perPageDelay = std::chrono::milliseconds(2);
        PagedJobReport r;
        std::atomic<int> doneAtCancel{-1};
        std::atomic<bool> requested{false};
        job.requested = &requested;
        std::thread worker([&] {
            r = runPagedJob(range(pages), src.token(), 14,
                            [&](int p, const CancellationToken& t, std::string* e) { return job.step(p, t, e); });
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (job.pagesDone.load() < 5 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        doneAtCancel = job.pagesDone.load();
        src.requestCancel();
        requested = true;
        worker.join();
        int scanned = -1;
        const bool shape = scannedPrefixThenNotScanned(r, &scanned);
        check(shape && r.status == InventoryStatus::Cancelled, "cross-thread: Cancelled with a clean scanned prefix");
        // Timing-independent invariant: because every page passes a checkpoint first, at most ONE step (the one
        // whose checkpoint ran just before the request) can begin after requestCancel() returned.
        check(job.startsAfterRequest.load() <= 1,
              "at most one page step starts after the request (got " + std::to_string(job.startsAfterRequest.load()) + ")");
        check(scanned >= doneAtCancel, "pages completed before the request are kept");
        finalizeInventory(&job.staged, r);
        check(validateInventory(job.staged).empty() && !job.staged.isComplete(), "cross-thread result valid, incomplete");
        std::printf("   cross-thread: cancel requested after %d pages, %d pages scanned, %d step(s) began after the request "
                    "(page-granular; latency NOT measured)\n",
                    doneAtCancel.load(), scanned, job.startsAfterRequest.load());
    }
    {   // stale result rejected after a generation bump (document replaced while the job ran)
        GenerationCounter gen;
        const DocumentGeneration at = gen.current();
        ExperimentalInventoryJob job;
        job.engine = &engine;
        auto r = runPagedJob(range(3), CancellationToken(), at,
                             [&](int p, const CancellationToken& t, std::string* e) { return job.step(p, t, e); });
        gen.bump();
        check(r.status == InventoryStatus::Complete && !isCurrent(gen, r.generation), "completed but stale result is rejected");
    }
    // Neither cancelled nor completed jobs changed the document or its rendering.
    check(renderHash(engine, 0) == renderBefore, "page 0 renders identically after the cancelled jobs");
    check(objectsSignature(engine, 0) == objectsBefore, "page 0 scans identically after the cancelled jobs");
    engine.closeDocument();
}
