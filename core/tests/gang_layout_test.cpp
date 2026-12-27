// Tests of docs/prepress/GANG_LAYOUT_SPEC.md. Without an argument every part runs; with one, only that part.
#include "GangLayout.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
using namespace pdffix;

std::string test = "setup";
int failures = 0;
void failed(int line, const std::string& what) {
    ++failures;
    std::fprintf(stderr, "FAIL %s, line %d: %s\n", test.c_str(), line, what.c_str());
}
#define CHECK(x) do { if (!(x)) failed(__LINE__, #x); } while (0)

GangLabel label(double w, double h, long long quantity, bool mayTurn = false, int rotation = 0) {
    GangLabel out;
    out.source.labelPt[2] = w;
    out.source.labelPt[3] = h;
    out.quantity = quantity;
    out.mayTurn = mayTurn;
    out.rotation = rotation;
    return out;
}
GangOptions job(GangCutting cutting, std::vector<GangLabel> labels, std::vector<GangMedia> media) {
    GangOptions o;
    o.cutting = cutting;
    o.roll = cutting != GangCutting::Guillotine;
    o.labels = std::move(labels);
    o.media = std::move(media);
    return o;
}
GangPlan planned(const GangOptions& o, int line) {
    GangPlan out;
    std::string error;
    if (!planGangLayout(o, {}, &out, &error)) failed(line, error);
    return out;
}
std::string refused(const GangOptions& o) {
    GangPlan out;
    std::string error;
    CHECK(!planGangLayout(o, {}, &out, &error) && out.copies.empty());
    return error;
}
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

void lanes() {
    test = "GL-01";
    // Web 300, repeat 200. A: 100 x 50, 4 per lane. B: 60 x 95, 2 per lane.
    auto o = job(GangCutting::Lanes, {label(100, 50, 8000), label(60, 95, 2000)}, {{300, 200}});
    auto p = planned(o, __LINE__);
    // Two lanes of A and two of B need 320, so: two of A and one of B (260). A: 8 copies, B: 2 copies.
    CHECK(p.impressions == 1000);
    if (p.results.size() != 2) return failed(__LINE__, "no plan");
    CHECK(p.results[0].copies == 8 && p.results[1].copies == 2);
    CHECK(p.results[0].overrun == 0 && p.results[1].overrun == 0);
    CHECK(p.pageWidthPt == 300 && p.pageHeightPt == 200);

    test = "GL-04";
    o = job(GangCutting::Lanes, {label(100, 45, 90)}, {{100, 200}});
    o.gapAroundPt = 4;
    p = planned(o, __LINE__);
    if (p.results.size() != 1) return failed(__LINE__, "no plan");
    // 4 rows of 45 + 4: the gap is stretched to 5, with 2.5 at each end.
    CHECK(p.results[0].copies == 4 && p.impressions == 23 && p.results[0].overrun == 2);
    CHECK(std::abs(p.copies.front().labelPt[1] - 2.5) < 1e-6);
    CHECK(std::abs(200 - p.copies.back().labelPt[3] - 2.5) < 1e-6);

    // 4 x 48 fit into 200, but not with the gap between them: 3 rows.
    o.labels = {label(100, 48, 90)};
    p = planned(o, __LINE__);
    if (p.results.size() != 1) return failed(__LINE__, "no plan");
    CHECK(p.results[0].copies == 3 && p.impressions == 30);

    // Turned by 270 degrees, a label of 100 x 50 is 50 wide and 100 high.
    o = job(GangCutting::Lanes, {label(100, 50, 80, false, 270)}, {{200, 200}});
    p = planned(o, __LINE__);
    if (p.results.size() != 1) return failed(__LINE__, "no plan");
    CHECK(p.results[0].copies == 8 && p.impressions == 10);
    CHECK(std::abs(p.copies.front().labelPt[2] - p.copies.front().labelPt[0] - 50) < 1e-6);
    CHECK(std::abs(p.copies.front().labelPt[3] - p.copies.front().labelPt[1] - 100) < 1e-6);
}

/** Every number of lanes and every direction, for up to three labels. */
void againstAll() {
    test = "GL-02";
    unsigned seed = 7;
    const auto next = [&](unsigned below) {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 8) % below;
    };
    for (int run = 0; run < 300; ++run) {
        std::vector<GangLabel> labels;
        for (unsigned i = 0, n = 1 + next(3); i < n; ++i)
            labels.push_back(label(20 + next(80), 20 + next(80), 1 + next(5000), next(2) != 0));
        const auto o = job(GangCutting::Lanes, labels, {{150.0 + next(200), 120.0 + next(200)}});
        long long bestImpressions = 0, bestCopies = 0;
        const size_t n = labels.size();
        std::vector<int> lanesOf(n, 1), turned(n, 0);
        const auto visit = [&](auto&& self, size_t i, double width, long long impressions, long long copies) -> void {
            if (width > o.media[0].widthPt + 1e-6) return;
            if (i == n) {
                if (!bestImpressions || impressions < bestImpressions || (impressions == bestImpressions && copies < bestCopies)) {
                    bestImpressions = impressions;
                    bestCopies = copies;
                }
                return;
            }
            for (int t = 0; t <= (labels[i].mayTurn ? 1 : 0); ++t) {
                const double w = labels[i].source.labelPt[t ? 3 : 2], h = labels[i].source.labelPt[t ? 2 : 3];
                const long long rows = static_cast<long long>(o.media[0].heightPt / h);
                if (rows < 1) continue;
                for (int lanes = 1; lanes * w <= o.media[0].widthPt; ++lanes) {
                    const long long made = lanes * rows;
                    const long long needed = (labels[i].quantity + made - 1) / made;
                    self(self, i + 1, width + lanes * w, std::max(impressions, needed), copies + made);
                }
            }
        };
        visit(visit, 0, 0, 0, 0);
        GangPlan p;
        std::string error;
        const bool ok = planGangLayout(o, {}, &p, &error);
        CHECK(ok == (bestImpressions > 0));
        if (!ok) continue;
        long long copies = 0;
        for (const auto& r : p.results) copies += r.copies;
        CHECK(p.impressions == bestImpressions);
        // The same impressions can allow fewer copies than the best found here; more would be a fault.
        CHECK(copies <= bestCopies);
    }
}

void media() {
    test = "GL-03";
    // 4 per turn on 100 x 200 = 250 turns x 20000; 8 per turn on 200 x 200 = 125 x 40000: equal. The narrow web prints
    // the same number. 210 wide wastes more.
    auto o = job(GangCutting::Lanes, {label(100, 50, 1000)}, {{210, 200}, {100, 200}});
    CHECK(planned(o, __LINE__).mediaIndex == 1);
    // A repeat that leaves no waste wins.
    o = job(GangCutting::Lanes, {label(100, 60, 900)}, {{100, 200}, {100, 180}});
    const auto p = planned(o, __LINE__);
    CHECK(p.mediaIndex == 1 && p.impressions == 300);
}

void refusals() {
    test = "GL-05";
    CHECK(has(refused(job(GangCutting::Lanes, {label(50, 50, 10), label(400, 50, 10)}, {{300, 200}})), "Label 2 does not fit"));
    CHECK(has(refused(job(GangCutting::Lanes, {label(200, 50, 10), label(200, 50, 10)}, {{300, 200}})), "not all of them"));
    for (const GangCutting cutting : {GangCutting::Guillotine, GangCutting::Free}) {
        CHECK(has(refused(job(cutting, {label(50, 50, 10), label(400, 400, 10)}, {{300, 200}})), "Label 2 does not fit"));
        CHECK(has(refused(job(cutting, {label(200, 150, 10), label(200, 150, 10)}, {{300, 200}})), "not all of them"));
    }
    CHECK(has(refused(job(GangCutting::Lanes, {}, {{300, 200}})), "Add a label"));
    CHECK(has(refused(job(GangCutting::Lanes, {label(50, 50, 0)}, {{300, 200}})), "quantity"));
    CHECK(has(refused(job(GangCutting::Lanes, {label(50, 50, 1)}, {})), "web width"));
    auto o = job(GangCutting::Guillotine, {label(50, 50, 1)}, {{300, 200}});
    o.heightFactor = 0.99;
    CHECK(has(refused(o), "rolls only"));
}

void bleed() {
    test = "GL-06";
    auto o = job(GangCutting::Lanes, {label(100, 50, 100), label(100, 50, 100)}, {{300, 200}});
    o.gapAcrossPt = 20;
    o.sideMarginPt = 3;
    o.bleedPt = 8;
    auto p = planned(o, __LINE__);
    for (const auto& c : p.copies) {
        CHECK(c.clipPt[0] >= -1e-6 && c.clipPt[2] <= 300 + 1e-6);
        CHECK(c.labelPt[1] - c.clipPt[1] < 1e-6);  // no gap around: no bleed
    }
    CHECK(!p.notes.empty());

    o = job(GangCutting::Guillotine, {label(100, 50, 100)}, {{300, 300}});
    o.bleedPt = 10;
    o.endMarginPt = 4;
    o.gripperPt = 30;
    p = planned(o, __LINE__);
    for (const auto& c : p.copies) CHECK(c.clipPt[3] <= 300 - 30 + 1e-6 && c.clipPt[1] >= -1e-6);
}

void randomLayouts() {
    test = "GL-09";
    unsigned seed = 11;
    const auto next = [&](unsigned below) {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 8) % below;
    };
    int plans = 0;
    for (int run = 0; run < 400; ++run) {
        std::vector<GangLabel> labels;
        for (unsigned i = 0, n = 1 + next(5); i < n; ++i)
            labels.push_back(label(30 + next(120), 30 + next(120), 1 + next(2000), next(2) != 0, 90 * static_cast<int>(next(4))));
        auto o = job(GangCutting::Lanes, labels, {{250.0 + next(300), 250.0 + next(300)}, {250.0 + next(300), 250.0 + next(300)}});
        o.gapAcrossPt = next(12);
        o.gapAroundPt = next(12);
        o.sideMarginPt = next(10);
        o.bleedPt = next(8);
        const bool roll = next(2) != 0;
        if (!roll) {
            o.endMarginPt = next(10);
            o.gripperPt = next(20);
        }
        o.cutting = roll ? GangCutting::Lanes : GangCutting::Guillotine;
        o.roll = roll;
        GangPlan base, freer;
        std::string error;
        const bool baseOk = planGangLayout(o, {}, &base, &error);
        if (baseOk) ++plans;
        else CHECK(has(error, "fit"));
        test = "GL-08";
        o.cutting = GangCutting::Free;
        const bool freeOk = planGangLayout(o, {}, &freer, &error);
        CHECK(freeOk || !baseOk);
        if (baseOk && freeOk) {
            const auto material = [](const GangPlan& p) { return static_cast<double>(p.impressions) * p.pageWidthPt * p.pageHeightPt; };
            CHECK(material(freer) <= material(base) * (1 + 1e-9));
        }
        test = "GL-09";
    }
    CHECK(plans > 100);
}

void same() {
    test = "GL-10";
    auto o = job(GangCutting::Free, {label(90, 40, 5000, true), label(55, 70, 800, true), label(120, 30, 1500)}, {{400, 400}});
    const auto a = planned(o, __LINE__), b = planned(o, __LINE__);
    CHECK(a.impressions == b.impressions && a.copies.size() == b.copies.size());
    for (size_t i = 0; i < std::min(a.copies.size(), b.copies.size()); ++i)
        CHECK(a.copies[i].labelIndex == b.copies[i].labelIndex && std::memcmp(a.copies[i].labelPt, b.copies[i].labelPt, sizeof(a.copies[i].labelPt)) == 0);
    CancellationSource stop;
    stop.requestCancel();
    GangPlan p;
    std::string error;
    CHECK(!planGangLayout(o, stop.token(), &p, &error) && p.copies.empty() && has(error, "cancelled"));
}

void damaged() {
    test = "GL-12";
    const auto o = job(GangCutting::Guillotine, {label(100, 60, 500), label(50, 60, 500)}, {{320, 300}});
    const auto good = planned(o, __LINE__);
    std::string error;
    CHECK(validateGangPlan(o, good, &error));
    if (good.copies.size() < 2) return failed(__LINE__, "no copies to damage");
    const auto bad = [&](auto change) {
        GangPlan p = good;
        change(p);
        return !validateGangPlan(o, p, &error);
    };
    CHECK(bad([](GangPlan& p) { p.copies[0].labelPt[0] += 30; p.copies[0].labelPt[2] += 30; }));
    CHECK(bad([](GangPlan& p) { p.copies.pop_back(); }));
    CHECK(bad([](GangPlan& p) { p.copies[0].rotation = 180; }));
    CHECK(bad([](GangPlan& p) { p.copies[0].labelIndex = 1 - p.copies[0].labelIndex; }));
    CHECK(bad([](GangPlan& p) { p.impressions -= 1; }));
    CHECK(bad([](GangPlan& p) { p.copies[0].clipPt[2] += 5; }));
}

void speed() {
    test = "GL-11";
    std::vector<GangLabel> labels;
    for (int i = 0; i < 24; ++i) labels.push_back(label(40 + 3 * i, 90 - 2 * i, 1000 + 370 * i, true));
    for (const GangCutting cutting : {GangCutting::Lanes, GangCutting::Guillotine, GangCutting::Free}) {
        const auto o = job(cutting, labels, {{1900, 1300}});
        const auto start = std::chrono::steady_clock::now();
        planned(o, __LINE__);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::printf("cutting %d: %.2f s\n", static_cast<int>(cutting), seconds);
        CHECK(seconds < 2);
    }
}

}  // namespace

int main(int argc, char** argv) {
    const std::string part = argc > 1 ? argv[1] : "";
    const auto wanted = [&](const char* name) { return part.empty() || part == name; };
    if (wanted("lanes")) lanes();
    if (wanted("against_all")) againstAll();
    if (wanted("media")) media();
    if (wanted("refusals")) refusals();
    if (wanted("bleed")) bleed();
    if (wanted("random")) randomLayouts();
    if (wanted("same")) same();
    if (wanted("damaged")) damaged();
    if (wanted("speed")) speed();
#ifdef GANG_LAYOUT_MUTANT
    // Built with one mistake on purpose: the test passes only when the named test notices it.
    std::printf("%d failures\n", failures);
    return failures ? 0 : 1;
#else
    return failures ? 1 : 0;
#endif
}
