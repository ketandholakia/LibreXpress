#include "GangLayout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numeric>

namespace pdffix {
namespace {

constexpr double kSamePt = 0.005;  // typed millimetres and boxes from a PDF are rounded
constexpr double kMinLabelPt = 3;
constexpr double kMaxBleedPt = 50 * 72.0 / 25.4;
/** Free positions: copies that are placed, over all attempts, before the rest of the search is shortened. */
constexpr long long kFreeWork = 60000;

std::string mm(double points) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f", points * 25.4 / 72.0);
    std::string out = text;
    while (out.back() == '0') out.pop_back();
    if (out.back() == '.') out.pop_back();
    return out + " mm";
}

struct Size {
    double w = 0, h = 0;
};

Size sizeOf(const GangLabel& label, int rotation) {
    const double* r = label.source.labelPt;
    const double w = r[2] - r[0], h = r[3] - r[1];
    return rotation % 180 ? Size{h, w} : Size{w, h};
}

std::vector<int> rotationsOf(const GangLabel& label) {
    if (!label.mayTurn) return {label.rotation};
    return {label.rotation, (label.rotation + 90) % 360};
}

struct Spot {
    int label = 0, rotation = 0;
    double x = 0, y = 0;  // top-left of the label on the page
};

/** A layout for one media size. */
struct Found {
    bool ok = false;
    long long impressions = 0;
    std::vector<Spot> spots;
};

long long ceilDiv(long long a, long long b) { return (a + b - 1) / b; }

std::vector<long long> countsFor(const GangOptions& o, long long impressions) {
    std::vector<long long> out;
    for (const auto& label : o.labels) out.push_back(ceilDiv(label.quantity, impressions));
    return out;
}

/** The next number of impressions at which some label needs fewer copies. 0 when there is none. */
long long nextImpressions(const GangOptions& o, const std::vector<long long>& counts) {
    long long next = 0;
    for (size_t i = 0; i < counts.size(); ++i) {
        if (counts[i] <= 1) continue;
        const long long at = ceilDiv(o.labels[i].quantity, counts[i] - 1);
        if (!next || at < next) next = at;
    }
    return next;
}

long long largestQuantity(const GangOptions& o) {
    long long out = 1;
    for (const auto& label : o.labels) out = std::max(out, label.quantity);
    return out;
}

// ---- slit lanes (specification 6.1) -----------------------------------------------------------------------

struct LaneChoice {
    int rotation = 0, rows = 0, lanes = 0;
    double width = 0;  // of the lanes, each with its gap
};

/** The fewest copies that fit the width, choosing a direction for every label. Empty when nothing fits. */
std::vector<LaneChoice> lanesFor(const GangOptions& o, const GangMedia& media, long long impressions) {
    const double room = media.widthPt - 2 * o.sideMarginPt + o.gapAcrossPt;
    struct State {
        double width = 0;
        long long copies = 0;
        int before = -1;
        LaneChoice choice;
    };
    std::vector<std::vector<State>> layers;
    std::vector<State> front(1);
    for (const auto& label : o.labels) {
        const long long wanted = ceilDiv(label.quantity, impressions);
        std::vector<LaneChoice> choices;
        for (const int rotation : rotationsOf(label)) {
            const Size size = sizeOf(label, rotation);
            const double fit = std::floor((media.heightPt + kSamePt) / (size.h + o.gapAroundPt));
            if (fit < 1) continue;
            const int rows = static_cast<int>(std::min<double>(fit, kMaxLayoutCopies));
            const long long lanes = ceilDiv(wanted, rows);
            if (lanes * rows > kMaxLayoutCopies) continue;
            choices.push_back({rotation, rows, static_cast<int>(lanes), static_cast<double>(lanes) * (size.w + o.gapAcrossPt)});
        }
        std::vector<State> next;
        for (size_t s = 0; s < front.size(); ++s)
            for (const auto& choice : choices) {
                const State state{front[s].width + choice.width, front[s].copies + static_cast<long long>(choice.lanes) * choice.rows,
                                  static_cast<int>(s), choice};
                if (state.width <= room + kSamePt && state.copies <= kMaxLayoutCopies) next.push_back(state);
            }
        if (next.empty()) return {};
        std::stable_sort(next.begin(), next.end(), [](const State& a, const State& b) {
            return a.width != b.width ? a.width < b.width : a.copies < b.copies;
        });
        // Only states that are narrower or have fewer copies than all others can lead to the best one.
        std::vector<State> kept;
        for (const auto& state : next)
            if (kept.empty() || state.copies < kept.back().copies) kept.push_back(state);
        layers.push_back(kept);
        front = std::move(kept);
    }
    std::vector<LaneChoice> out(o.labels.size());
    int at = static_cast<int>(front.size()) - 1;  // the fewest copies
    for (size_t i = o.labels.size(); i-- > 0;) {
        out[i] = layers[i][static_cast<size_t>(at)].choice;
        at = layers[i][static_cast<size_t>(at)].before;
    }
    return out;
}

Found laneLayout(const GangOptions& o, const GangMedia& media, const CancellationToken& cancel) {
    Found out;
    long long low = 1, high = largestQuantity(o);
    if (lanesFor(o, media, high).empty()) return out;
    while (low < high && !cancel.isCancellationRequested()) {
        const long long middle = low + (high - low) / 2;
        if (lanesFor(o, media, middle).empty()) low = middle + 1;
        else high = middle;
    }
    const auto lanes = lanesFor(o, media, high);
    double block = -o.gapAcrossPt;
    for (const auto& lane : lanes) block += lane.width;
    double x = o.sideMarginPt + (media.widthPt - 2 * o.sideMarginPt - block) / 2;
    for (size_t i = 0; i < lanes.size(); ++i) {
        const Size size = sizeOf(o.labels[i], lanes[i].rotation);
        const double step = media.heightPt / lanes[i].rows;
        for (int lane = 0; lane < lanes[i].lanes; ++lane, x += size.w + o.gapAcrossPt)
            for (int row = 0; row < lanes[i].rows; ++row)
                out.spots.push_back({static_cast<int>(i), lanes[i].rotation, x, (step - size.h) / 2 + row * step});
    }
    out.ok = true;
    out.impressions = high;
    return out;
}

// ---- guillotine (specification 6.2) -----------------------------------------------------------------------

/** Moves all labels so that they stand in the middle of the printable area. */
void centre(const GangOptions& o, const GangMedia& media, bool alsoDown, std::vector<Spot>* spots) {
    double x0 = std::numeric_limits<double>::max(), y0 = x0, x1 = -x0, y1 = -x0;
    for (const auto& spot : *spots) {
        const Size size = sizeOf(o.labels[static_cast<size_t>(spot.label)], spot.rotation);
        x0 = std::min(x0, spot.x);
        y0 = std::min(y0, spot.y);
        x1 = std::max(x1, spot.x + size.w);
        y1 = std::max(y1, spot.y + size.h);
    }
    const double dx = o.sideMarginPt + (media.widthPt - 2 * o.sideMarginPt - (x1 - x0)) / 2 - x0;
    const double dy = alsoDown ? o.endMarginPt + (media.heightPt - 2 * o.endMarginPt - o.gripperPt - (y1 - y0)) / 2 - y0 : 0;
    for (auto& spot : *spots) {
        spot.x += dx;
        spot.y += dy;
    }
}

enum class Turning { AsGiven, Turned, Upright, Flat };

/** The direction that a label gets first under a policy. */
int preferred(const GangLabel& label, Turning turning) {
    if (!label.mayTurn) return label.rotation;
    const int other = (label.rotation + 90) % 360;
    const Size size = sizeOf(label, label.rotation);
    if (turning == Turning::Turned) return other;
    if (turning == Turning::Upright) return size.h >= size.w ? label.rotation : other;
    if (turning == Turning::Flat) return size.w >= size.h ? label.rotation : other;
    return label.rotation;
}

bool shelve(const GangOptions& o, const GangMedia& media, const std::vector<long long>& counts, const std::vector<int>& order,
            Turning turning, bool stack, std::vector<Spot>* spots) {
    // Each label is taken with its gap to the right and below, and so is the area.
    const double width = media.widthPt - 2 * o.sideMarginPt + o.gapAcrossPt;
    const double height = media.heightPt - 2 * o.endMarginPt - o.gripperPt + o.gapAroundPt;
    struct Shelf {
        double y = 0, height = 0, used = 0;
    };
    std::vector<Shelf> shelves;
    double filled = 0;
    spots->clear();
    for (const int index : order) {
        const GangLabel& label = o.labels[static_cast<size_t>(index)];
        long long left = counts[static_cast<size_t>(index)];
        const auto fill = [&](Shelf& shelf, int rotation) {
            const Size size = sizeOf(label, rotation);
            const double w = size.w + o.gapAcrossPt, h = size.h + o.gapAroundPt;
            const long long deep = static_cast<long long>((shelf.height + kSamePt) / h);
            if (deep < 1) return;
            while (left > 0 && shelf.used + w <= width + kSamePt) {
                for (long long k = 0; k < deep && left > 0; ++k, --left)
                    spots->push_back({index, rotation, o.sideMarginPt + shelf.used, o.endMarginPt + shelf.y + k * h});
                shelf.used += w;
            }
        };
        std::vector<int> rotations = rotationsOf(label);
        if (rotations.size() > 1 && rotations[0] != preferred(label, turning)) std::swap(rotations[0], rotations[1]);
        for (auto& shelf : shelves)
            for (const int rotation : rotations) fill(shelf, rotation);
        while (left > 0) {
            bool opened = false;
            for (const int rotation : rotations) {
                const Size size = sizeOf(label, rotation);
                const double w = size.w + o.gapAcrossPt, h = size.h + o.gapAroundPt;
                const long long columns = static_cast<long long>((width + kSamePt) / w);
                const long long most = static_cast<long long>((height - filled + kSamePt) / h);
                if (columns < 1 || most < 1) continue;
                const long long deep = stack ? std::min(most, ceilDiv(left, columns)) : 1;
                shelves.push_back({filled, static_cast<double>(deep) * h, 0});
                filled += static_cast<double>(deep) * h;
                fill(shelves.back(), rotation);
                opened = true;
                break;
            }
            if (!opened) return false;
        }
    }
    return true;
}

std::vector<std::vector<int>> ordersOf(const GangOptions& o) {
    std::vector<std::vector<int>> out;
    for (int kind = 0; kind < 4; ++kind) {
        std::vector<int> order(o.labels.size());
        std::iota(order.begin(), order.end(), 0);
        const auto key = [&](int i) {
            const Size size = sizeOf(o.labels[static_cast<size_t>(i)], o.labels[static_cast<size_t>(i)].rotation);
            if (kind == 0) return size.h;
            if (kind == 1) return size.w * size.h;
            if (kind == 2) return size.w;
            return std::max(size.w, size.h);
        };
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return key(a) > key(b); });
        if (std::find(out.begin(), out.end(), order) == out.end()) out.push_back(order);
    }
    return out;
}

/** The area that `counts` copies need, with their gaps, can fit in the printable area. */
bool areaAllows(const GangOptions& o, const std::vector<long long>& counts, double width, double height) {
    double area = 0;
    long long copies = 0;
    for (size_t i = 0; i < counts.size(); ++i) {
        const Size size = sizeOf(o.labels[i], o.labels[i].rotation);
        copies += counts[i];
        if (copies > kMaxLayoutCopies) return false;
        area += static_cast<double>(counts[i]) * (size.w + o.gapAcrossPt) * (size.h + o.gapAroundPt);
    }
    return area <= width * height * (1 + 1e-9) + kSamePt;
}

/** The fewest impressions that the area allows. 0 when even one copy of each is too much. */
long long areaBound(const GangOptions& o, double width, double height) {
    long long low = 1, high = largestQuantity(o);
    if (!areaAllows(o, countsFor(o, high), width, height)) return 0;
    while (low < high) {
        const long long middle = low + (high - low) / 2;
        if (areaAllows(o, countsFor(o, middle), width, height)) high = middle;
        else low = middle + 1;
    }
    return high;
}

/** `below`: only layouts with fewer impressions are of interest. 0 = any. */
Found shelfLayout(const GangOptions& o, const GangMedia& media, long long below, const CancellationToken& cancel) {
    Found out;
    const double width = media.widthPt - 2 * o.sideMarginPt + o.gapAcrossPt;
    const double height = media.heightPt - 2 * o.endMarginPt - o.gripperPt + o.gapAroundPt;
    const auto orders = ordersOf(o);
    std::vector<Spot> spots;
    for (long long r = areaBound(o, width, height); r > 0 && (!below || r < below);) {
        const auto counts = countsFor(o, r);
        for (const auto& order : orders)
            for (const Turning turning : {Turning::AsGiven, Turning::Turned, Turning::Upright, Turning::Flat})
                for (const bool stack : {true, false}) {
                    if (cancel.isCancellationRequested()) return out;
                    if (!shelve(o, media, counts, order, turning, stack, &spots)) continue;
                    centre(o, media, true, &spots);
                    out.ok = true;
                    out.impressions = r;
                    out.spots = std::move(spots);
                    return out;
                }
        r = nextImpressions(o, counts);
    }
    return out;
}

// ---- free positions (specification 6.3) -------------------------------------------------------------------

struct Rect {
    double x = 0, y = 0, w = 0, h = 0;
};
bool contains(const Rect& outer, const Rect& inner) {
    return inner.x >= outer.x - kSamePt && inner.y >= outer.y - kSamePt && inner.x + inner.w <= outer.x + outer.w + kSamePt &&
           inner.y + inner.h <= outer.y + outer.h + kSamePt;
}

/** Maximal rectangles. `rule` 0: best short side fit, 1: best area fit, 2: as near the top-left as possible. */
bool pack(const GangOptions& o, const std::vector<int>& items, double width, double height, int rule, const CancellationToken& cancel,
          std::vector<Spot>* spots) {
    std::vector<Rect> free{{0, 0, width, height}};
    spots->clear();
    for (const int index : items) {
        if (cancel.isCancellationRequested()) return false;
        const GangLabel& label = o.labels[static_cast<size_t>(index)];
        double best1 = std::numeric_limits<double>::max(), best2 = best1;
        Rect used;
        int turnedBy = 0;
        bool found = false;
        for (const int rotation : rotationsOf(label)) {
            const Size size = sizeOf(label, rotation);
            const double w = size.w + o.gapAcrossPt, h = size.h + o.gapAroundPt;
            for (const auto& space : free) {
                if (w > space.w + kSamePt || h > space.h + kSamePt) continue;
                double one = std::min(space.w - w, space.h - h), two = std::max(space.w - w, space.h - h);
                if (rule == 1) {
                    two = one;
                    one = space.w * space.h - w * h;
                } else if (rule == 2) {
                    one = space.y + h;
                    two = space.x;
                }
                if (one < best1 - kSamePt || (one < best1 + kSamePt && two < best2 - kSamePt)) {
                    best1 = one;
                    best2 = two;
                    used = {space.x, space.y, w, h};
                    turnedBy = rotation;
                    found = true;
                }
            }
        }
        if (!found) return false;
        spots->push_back({index, turnedBy, used.x, used.y});

        std::vector<Rect> kept, parts;
        for (const auto& space : free) {
            if (used.x >= space.x + space.w - kSamePt || used.x + used.w <= space.x + kSamePt ||
                used.y >= space.y + space.h - kSamePt || used.y + used.h <= space.y + kSamePt) {
                kept.push_back(space);
                continue;
            }
            if (used.x > space.x + kSamePt) parts.push_back({space.x, space.y, used.x - space.x, space.h});
            if (used.x + used.w < space.x + space.w - kSamePt)
                parts.push_back({used.x + used.w, space.y, space.x + space.w - used.x - used.w, space.h});
            if (used.y > space.y + kSamePt) parts.push_back({space.x, space.y, space.w, used.y - space.y});
            if (used.y + used.h < space.y + space.h - kSamePt)
                parts.push_back({space.x, used.y + used.h, space.w, space.y + space.h - used.y - used.h});
        }
        // A new part that lies inside another free rectangle adds nothing.
        for (size_t i = 0; i < parts.size(); ++i) {
            const auto inside = [&](const Rect& other) { return contains(other, parts[i]); };
            bool covered = std::any_of(kept.begin(), kept.end(), inside);
            for (size_t k = 0; k < parts.size() && !covered; ++k)
                covered = k != i && contains(parts[k], parts[i]) && (k < i || !contains(parts[i], parts[k]));
            if (!covered) kept.push_back(parts[i]);
        }
        free = std::move(kept);
    }
    return true;
}

Found freeLayout(const GangOptions& o, const GangMedia& media, const CancellationToken& cancel) {
    const bool roll = o.onRoll();
    const Found base = roll ? laneLayout(o, media, cancel) : shelfLayout(o, media, 0, cancel);
    const double width = media.widthPt - 2 * o.sideMarginPt + o.gapAcrossPt;
    // On a roll half a gap stays free at both ends, so the repeat holds the labels with one gap each.
    const double height = roll ? media.heightPt : media.heightPt - 2 * o.endMarginPt - o.gripperPt + o.gapAroundPt;
    const auto orders = ordersOf(o);
    long long work = 0;
    std::vector<Spot> spots;
    const auto attempt = [&](long long r, Found* out) {
        const auto counts = countsFor(o, r);
        for (const auto& order : orders) {
            std::vector<int> items;
            for (const int i : order) items.insert(items.end(), static_cast<size_t>(counts[static_cast<size_t>(i)]), i);
            for (int rule = 0; rule < 3; ++rule) {
                if (cancel.isCancellationRequested()) return false;
                const bool ok = pack(o, items, width, height, rule, cancel, &spots);
                work += static_cast<long long>(spots.size());
                if (!ok) continue;
                for (auto& spot : spots) {
                    spot.x += o.sideMarginPt;
                    spot.y += roll ? o.gapAroundPt / 2 : o.endMarginPt;
                }
                centre(o, media, !roll, &spots);
                *out = {true, r, spots};
                return true;
            }
        }
        return false;
    };
    Found out;
    long long r = areaBound(o, width, height);
    const long long end = base.ok ? base.impressions : largestQuantity(o) + 1;
    while (r > 0 && r < end && work < kFreeWork && !cancel.isCancellationRequested()) {
        if (attempt(r, &out)) return out;
        r = nextImpressions(o, countsFor(o, r));
    }
    // Too many steps to try each one: halve the rest. A packing that fails is not proof that none exists.
    for (long long low = r, high = end; low > 0 && low < high && !cancel.isCancellationRequested();) {
        const long long middle = low + (high - low) / 2;
        if (attempt(middle, &out)) high = middle;
        else low = middle + 1;
    }
    return out.ok ? out : base;
}

// ---- the plan ---------------------------------------------------------------------------------------------

/** The label and its bleed, up to the middle of each gap and never outside what may print. */
void cutAreas(const GangOptions& o, GangPlan* plan) {
    const double side = std::min(o.bleedPt, o.sideMarginPt), end = std::min(o.bleedPt, o.endMarginPt);
    const double left = o.sideMarginPt - side, right = plan->pageWidthPt - o.sideMarginPt + side;
    const double top = o.onRoll() ? 0 : o.endMarginPt - end;
    const double bottom = o.onRoll() ? plan->pageHeightPt : plan->pageHeightPt - o.gripperPt - o.endMarginPt + end;
    for (auto& copy : plan->copies) {
        const double* r = copy.labelPt;
        const double grown[4] = {std::max(r[0] - o.bleedPt, left), std::max(r[1] - o.bleedPt, top),
                                 std::min(r[2] + o.bleedPt, right), std::min(r[3] + o.bleedPt, bottom)};
        std::copy(grown, grown + 4, copy.clipPt);
    }
    for (size_t i = 0; i < plan->copies.size(); ++i)
        for (size_t k = i + 1; k < plan->copies.size(); ++k) {
            GangCopy &a = plan->copies[i], &b = plan->copies[k];
            const double across = std::max(b.labelPt[0] - a.labelPt[2], a.labelPt[0] - b.labelPt[2]);
            const double around = std::max(b.labelPt[1] - a.labelPt[3], a.labelPt[1] - b.labelPt[3]);
            if (across >= 2 * o.bleedPt || around >= 2 * o.bleedPt) continue;
            // Cut between the two labels in the direction in which they are farther apart.
            const int axis = across >= around ? 0 : 1;
            GangCopy& first = a.labelPt[axis] <= b.labelPt[axis] ? a : b;
            GangCopy& second = &first == &a ? b : a;
            const double half = std::max(0.0, axis ? around : across) / 2;
            first.clipPt[axis + 2] = std::min(first.clipPt[axis + 2], first.labelPt[axis + 2] + half);
            second.clipPt[axis] = std::max(second.clipPt[axis], second.labelPt[axis] - half);
        }
}

/** The copies, cut apart by the straight cuts that run through the whole group along one axis. */
std::vector<std::vector<const GangCopy*>> cutApart(std::vector<const GangCopy*> group, int axis) {
    std::stable_sort(group.begin(), group.end(),
                     [axis](const GangCopy* a, const GangCopy* b) { return a->labelPt[axis] < b->labelPt[axis]; });
    std::vector<std::vector<const GangCopy*>> out;
    double reached = -std::numeric_limits<double>::max();
    for (const GangCopy* copy : group) {
        if (copy->labelPt[axis] >= reached - kSamePt) out.emplace_back();
        out.back().push_back(copy);
        reached = std::max(reached, copy->labelPt[axis + 2]);
    }
    return out;
}

/** Marks at both ends of the cuts between shelves and between their columns, where there is room for them. */
void markCuts(const GangOptions& o, GangPlan* plan) {
    const double offset = std::max(o.cropMarks.offsetPt, o.bleedPt), length = o.cropMarks.lengthPt, line = o.cropMarks.linePt;
    const double shortest = 72 / 25.4;
    bool missing = false;
    std::vector<const GangCopy*> all;
    double block[4] = {plan->pageWidthPt, plan->pageHeightPt, 0, 0};
    for (const auto& copy : plan->copies) {
        all.push_back(&copy);
        for (int i = 0; i < 2; ++i) {
            block[i] = std::min(block[i], copy.labelPt[i]);
            block[i + 2] = std::max(block[i + 2], copy.labelPt[i + 2]);
        }
    }
    const auto touches = [line](const double a[4], const double b[4]) {
        return a[0] < b[2] + line && b[0] < a[2] + line && a[1] < b[3] + line && b[1] < a[3] + line;
    };
    /** A mark on the cut at `at`, outwards from `edge`. `axis` 0: the mark runs across, 1: down. */
    const auto add = [&](int axis, double at, double edge, int direction) {
        const int other = 1 - axis;
        const double start = edge + direction * offset;
        double limit = direction < 0 ? 0 : (axis ? plan->pageHeightPt - o.gripperPt : plan->pageWidthPt);
        for (const auto& copy : plan->copies) {
            const double* r = copy.labelPt;
            if (at <= r[other] - offset + kSamePt || at >= r[other + 2] + offset - kSamePt) continue;
            if (direction < 0 && r[axis] < edge - kSamePt) limit = std::max(limit, r[axis + 2] + offset);
            if (direction > 0 && r[axis + 2] > edge + kSamePt) limit = std::min(limit, r[axis] - offset);
        }
        const double room = std::min(length, direction * (limit - start));
        if (room < shortest - kSamePt) {
            missing = true;
            return;
        }
        const double a = std::min(start, start + direction * room), b = std::max(start, start + direction * room);
        const LayoutMark mark = axis ? cropMark(at, a, at, b, line) : cropMark(a, at, b, at, line);
        for (const auto& old : plan->cutMarks) {
            if (std::equal(old.rectPt, old.rectPt + 4, mark.rectPt, [](double x, double y) { return std::abs(x - y) < kSamePt; })) return;
            if (touches(old.rectPt, mark.rectPt)) {
                missing = true;
                return;
            }
        }
        for (const auto& old : plan->marks)
            if (touches(old.rectPt, mark.rectPt)) {
                missing = true;
                return;
            }
        plan->cutMarks.push_back(mark);
    };
    for (const auto& shelf : cutApart(all, 1)) {
        double top = plan->pageHeightPt, bottom = 0;
        for (const GangCopy* copy : shelf) {
            top = std::min(top, copy->labelPt[1]);
            bottom = std::max(bottom, copy->labelPt[3]);
        }
        for (const double y : {top, bottom}) {
            add(0, y, block[0], -1);
            add(0, y, block[2], 1);
        }
        for (const auto& column : cutApart(shelf, 0)) {
            double left = plan->pageWidthPt, right = 0;
            for (const GangCopy* copy : column) {
                left = std::min(left, copy->labelPt[0]);
                right = std::max(right, copy->labelPt[2]);
            }
            for (const double x : {left, right}) {
                add(1, x, top, -1);
                add(1, x, bottom, 1);
            }
        }
    }
    if (missing) plan->notes.push_back("Some cuts have no crop mark: there is no room for it.");
}

bool finishPlan(const GangOptions& o, int mediaIndex, const Found& found, GangPlan* plan, std::string* error) {
    const GangMedia& media = o.media[static_cast<size_t>(mediaIndex)];
    GangPlan out;
    out.mediaIndex = mediaIndex;
    out.pageWidthPt = media.widthPt;
    out.pageHeightPt = media.heightPt;
    out.impressions = found.impressions;
    out.results.resize(o.labels.size());
    double used = 0;
    for (const auto& spot : found.spots) {
        const Size size = sizeOf(o.labels[static_cast<size_t>(spot.label)], spot.rotation);
        GangCopy copy;
        copy.labelIndex = spot.label;
        copy.rotation = spot.rotation;
        const double rect[4] = {spot.x, spot.y, spot.x + size.w, spot.y + size.h};
        std::copy(rect, rect + 4, copy.labelPt);
        out.copies.push_back(copy);
        ++out.results[static_cast<size_t>(spot.label)].copies;
        used += size.w * size.h;
    }
    // Row by row from the top-left corner.
    std::stable_sort(out.copies.begin(), out.copies.end(), [](const GangCopy& a, const GangCopy& b) {
        return a.labelPt[1] != b.labelPt[1] ? a.labelPt[1] < b.labelPt[1] : a.labelPt[0] < b.labelPt[0];
    });
    out.usedPercent = 100 * used / (media.widthPt * media.heightPt);
    for (size_t i = 0; i < o.labels.size(); ++i) {
        auto& result = out.results[i];
        result.produced = out.impressions * result.copies;
        result.overrun = result.produced - o.labels[i].quantity;
    }
    cutAreas(o, &out);
    std::vector<bool> less(o.labels.size(), false);
    for (const auto& copy : out.copies)
        for (int edge = 0; edge < 4; ++edge)
            if (std::abs(copy.clipPt[edge] - copy.labelPt[edge]) < o.bleedPt - kSamePt)
                less[static_cast<size_t>(copy.labelIndex)] = true;
    for (size_t i = 0; i < less.size(); ++i)
        if (less[i]) out.notes.push_back("Label " + std::to_string(i + 1) + " has less than " + mm(o.bleedPt) + " of bleed in places.");
    std::string reason;
    bool ok = planLayoutMarks(o.marks, out.pageWidthPt, out.pageHeightPt, o.sideMarginPt, o.bleedPt, &out.marks, &out.notes, &reason);
    if (ok && o.cutting == GangCutting::Guillotine && o.cropMarks.on) markCuts(o, &out);
    if (!ok || !validateGangPlan(o, out, &reason)) {
        if (error) *error = reason;
        return false;
    }
    *plan = std::move(out);
    if (error) error->clear();
    return true;
}

std::string checkOptions(const GangOptions& o) {
    if (o.labels.empty()) return "Add a label first.";
    if (static_cast<int>(o.labels.size()) > kMaxLayoutLabels)
        return "A layout can have at most " + std::to_string(kMaxLayoutLabels) + " different labels.";
    const double lengths[] = {o.gapAcrossPt, o.gapAroundPt, o.sideMarginPt, o.bleedPt, o.endMarginPt, o.gripperPt};
    for (const double v : lengths)
        if (!std::isfinite(v) || v < 0) return "Gaps, margins, gripper and bleed cannot be negative.";
    if (o.bleedPt > kMaxBleedPt + kSamePt) return "The bleed can be at most " + mm(kMaxBleedPt) + ".";
    if (o.heightFactor != 1) {
        if (!(o.heightFactor >= kMinHeightFactor && o.heightFactor < 1)) return "Type the distortion. It must be more than 0% and at most 15%.";
        if (!o.onRoll()) return "Distortion is for rolls only.";
    }
    const CropMarkOptions& crop = o.cropMarks;
    if (o.cutting == GangCutting::Guillotine && crop.on) {
        if (!std::isfinite(crop.offsetPt) || !std::isfinite(crop.lengthPt) || !std::isfinite(crop.linePt) || crop.offsetPt < 0 ||
            crop.lengthPt < 72 / 25.4 - kSamePt || !(crop.linePt > 0) || crop.linePt > 72 / 25.4 + kSamePt)
            return "Crop marks must be at least 1 mm long, with a line of at most 1 mm.";
    }
    for (size_t i = 0; i < o.labels.size(); ++i) {
        const GangLabel& label = o.labels[i];
        const std::string name = "Label " + std::to_string(i + 1);
        const Size size = sizeOf(label, 0);
        if (!std::isfinite(size.w) || !std::isfinite(size.h) || !(size.w > 0) || !(size.h > 0))
            return "Choose the label area for label " + std::to_string(i + 1) + ".";
        if (size.w < kMinLabelPt || size.h < kMinLabelPt) return name + ": the label area is too small.";
        if (label.quantity < 1 || label.quantity > kMaxGangQuantity) return name + ": type a quantity from 1 to 1000000000.";
        if (label.rotation != 0 && label.rotation != 90 && label.rotation != 180 && label.rotation != 270)
            return name + ": invalid rotation.";
    }
    if (o.media.empty()) return o.onRoll() ? "Add a web width and repeat." : "Add a sheet size.";
    for (const auto& media : o.media) {
        if (!(media.widthPt > 0) || !(media.heightPt > 0) || !std::isfinite(media.widthPt) || !std::isfinite(media.heightPt))
            return o.onRoll() ? "Type the web width and the repeat." : "Type the sheet size.";
        if (media.widthPt > kMaxLayoutSidePt + kSamePt || media.heightPt > kMaxLayoutSidePt + kSamePt)
            return "A PDF page can be at most " + mm(kMaxLayoutSidePt) + " long.";
    }
    return {};
}

Found layoutFor(const GangOptions& o, const GangMedia& media, const CancellationToken& cancel) {
    const bool roomAcross = media.widthPt - 2 * o.sideMarginPt > 0;
    const bool roomDown = o.onRoll() || media.heightPt - 2 * o.endMarginPt - o.gripperPt > 0;
    if (!roomAcross || !roomDown) return {};
    if (o.cutting == GangCutting::Lanes) return laneLayout(o, media, cancel);
    if (o.cutting == GangCutting::Guillotine) return shelfLayout(o, media, 0, cancel);
    return freeLayout(o, media, cancel);
}

/** Which labels do not fit on any media even alone. */
std::string whyNothingFits(const GangOptions& o, const CancellationToken& cancel) {
    std::string list;
    for (size_t i = 0; i < o.labels.size(); ++i) {
        GangOptions one = o;
        one.labels = {o.labels[i]};
        one.labels[0].quantity = 1;
        const bool fits = std::any_of(o.media.begin(), o.media.end(), [&](const GangMedia& m) { return layoutFor(one, m, cancel).ok; });
        if (!fits) list += (list.empty() ? "" : ", ") + std::to_string(i + 1);
    }
    if (!list.empty()) return "Label " + list + " does not fit on any of the sizes, even alone.";
    return "Each label fits, but not all of them on one layout. Use a larger size or fewer labels.";
}

/** No two rectangles are cut apart wrongly: there is always a straight cut through the whole group. */
bool canBeCut(std::vector<const GangCopy*> group) {
    if (group.size() < 2) return true;
    for (int axis = 0; axis < 2; ++axis) {
        std::sort(group.begin(), group.end(),
                  [axis](const GangCopy* a, const GangCopy* b) { return a->labelPt[axis] < b->labelPt[axis]; });
        double reached = group.front()->labelPt[axis + 2];
        for (size_t i = 1; i < group.size(); ++i) {
            if (group[i]->labelPt[axis] >= reached - kSamePt)
                return canBeCut({group.begin(), group.begin() + static_cast<ptrdiff_t>(i)}) &&
                       canBeCut({group.begin() + static_cast<ptrdiff_t>(i), group.end()});
            reached = std::max(reached, group[i]->labelPt[axis + 2]);
        }
    }
    return false;
}

/** Every lane holds one label, evenly over the whole repeat. */
bool inLanes(const GangOptions& o, const GangPlan& plan) {
    std::vector<const GangCopy*> all;
    for (const auto& copy : plan.copies) all.push_back(&copy);
    std::sort(all.begin(), all.end(), [](const GangCopy* a, const GangCopy* b) {
        return std::abs(a->labelPt[0] - b->labelPt[0]) > kSamePt ? a->labelPt[0] < b->labelPt[0] : a->labelPt[1] < b->labelPt[1];
    });
    double before = -std::numeric_limits<double>::max();
    for (size_t first = 0; first < all.size();) {
        size_t end = first + 1;
        while (end < all.size() && std::abs(all[end]->labelPt[0] - all[first]->labelPt[0]) <= kSamePt) ++end;
        const GangCopy& top = *all[first];
        const double step = plan.pageHeightPt / static_cast<double>(end - first), height = top.labelPt[3] - top.labelPt[1];
        if (top.labelPt[0] < before + o.gapAcrossPt - kSamePt) return false;
        for (size_t i = first; i < end; ++i) {
            const GangCopy& copy = *all[i];
            if (copy.labelIndex != top.labelIndex || copy.rotation != top.rotation ||
                std::abs(copy.labelPt[1] - ((step - height) / 2 + static_cast<double>(i - first) * step)) > kSamePt)
                return false;
        }
        before = top.labelPt[2];
        first = end;
    }
    return true;
}

}  // namespace

bool validateGangPlan(const GangOptions& o, const GangPlan& plan, std::string* error) {
    const auto fail = [&](const std::string& message) {
        if (error) *error = "The layout is not valid: " + message;
        return false;
    };
    if (plan.mediaIndex < 0 || static_cast<size_t>(plan.mediaIndex) >= o.media.size() || plan.results.size() != o.labels.size() ||
        plan.copies.size() > static_cast<size_t>(kMaxLayoutCopies) || plan.impressions < 1)
        return fail("it does not belong to these settings.");
    const GangMedia& media = o.media[static_cast<size_t>(plan.mediaIndex)];
    if (std::abs(plan.pageWidthPt - media.widthPt) > kSamePt || std::abs(plan.pageHeightPt - media.heightPt) > kSamePt)
        return fail("the page does not have the size of the media.");

    const double top = o.onRoll() ? o.gapAroundPt / 2 : o.endMarginPt;
    const double bottom = o.onRoll() ? plan.pageHeightPt - o.gapAroundPt / 2 : plan.pageHeightPt - o.gripperPt - o.endMarginPt;
    std::vector<int> counts(o.labels.size(), 0);
    for (const auto& copy : plan.copies) {
        if (copy.labelIndex < 0 || static_cast<size_t>(copy.labelIndex) >= o.labels.size()) return fail("a label does not exist.");
        const GangLabel& label = o.labels[static_cast<size_t>(copy.labelIndex)];
        ++counts[static_cast<size_t>(copy.labelIndex)];
        const auto allowed = rotationsOf(label);
        if (std::find(allowed.begin(), allowed.end(), copy.rotation) == allowed.end()) return fail("a label is turned wrongly.");
        const Size size = sizeOf(label, copy.rotation);
        const double* r = copy.labelPt;
        if (std::abs(r[2] - r[0] - size.w) > kSamePt || std::abs(r[3] - r[1] - size.h) > kSamePt) return fail("a label has the wrong size.");
        if (r[0] < o.sideMarginPt - kSamePt || r[2] > plan.pageWidthPt - o.sideMarginPt + kSamePt || r[1] < top - kSamePt ||
            r[3] > bottom + kSamePt)
            return fail("a label is outside the printable area.");
        for (int edge = 0; edge < 2; ++edge)
            if (copy.clipPt[edge] > r[edge] + kSamePt || copy.clipPt[edge + 2] < r[edge + 2] - kSamePt ||
                r[edge] - copy.clipPt[edge] > o.bleedPt + kSamePt || copy.clipPt[edge + 2] - r[edge + 2] > o.bleedPt + kSamePt)
                return fail("the bleed of a label is wrong.");
    }
    for (size_t i = 0; i < plan.copies.size(); ++i)
        for (size_t k = i + 1; k < plan.copies.size(); ++k) {
            const GangCopy &a = plan.copies[i], &b = plan.copies[k];
            const double across = std::max(b.labelPt[0] - a.labelPt[2], a.labelPt[0] - b.labelPt[2]);
            const double around = std::max(b.labelPt[1] - a.labelPt[3], a.labelPt[1] - b.labelPt[3]);
            if (across < o.gapAcrossPt - kSamePt && around < o.gapAroundPt - kSamePt) return fail("two labels are too close.");
            if (std::min(a.clipPt[2], b.clipPt[2]) - std::max(a.clipPt[0], b.clipPt[0]) > kSamePt &&
                std::min(a.clipPt[3], b.clipPt[3]) - std::max(a.clipPt[1], b.clipPt[1]) > kSamePt)
                return fail("the bleed of two labels overlaps.");
        }
    for (size_t i = 0; i < o.labels.size(); ++i) {
        const auto& result = plan.results[i];
        if (counts[i] < 1 || counts[i] != result.copies || result.produced != plan.impressions * counts[i] ||
            result.produced < o.labels[i].quantity || result.overrun != result.produced - o.labels[i].quantity)
            return fail("label " + std::to_string(i + 1) + " does not get its quantity.");
    }
    if (o.cutting == GangCutting::Lanes && !inLanes(o, plan)) return fail("the labels are not in lanes.");
    if (o.cutting == GangCutting::Guillotine) {
        std::vector<const GangCopy*> all;
        for (const auto& copy : plan.copies) all.push_back(&copy);
        if (!canBeCut(all)) return fail("it cannot be cut with straight cuts.");
    }
    if (error) error->clear();
    return true;
}

bool planGangLayout(const GangOptions& o, const CancellationToken& cancel, GangPlan* plan, std::string* error) {
    const auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (!plan) return fail("Invalid layout settings.");
    if (const std::string problem = checkOptions(o); !problem.empty()) return fail(problem);
    Found best;
    int bestMedia = -1;
    double bestMaterial = 0;
    long long bestCopies = 0;
    for (size_t i = 0; i < o.media.size(); ++i) {
        Found found = layoutFor(o, o.media[i], cancel);
        if (cancel.isCancellationRequested()) return fail("Operation cancelled.");
        if (!found.ok) continue;
        const double material = static_cast<double>(found.impressions) * o.media[i].widthPt * o.media[i].heightPt;
        const long long copies = static_cast<long long>(found.spots.size());
        // Of equal material, the least overrun: the fewest labels printed in all.
        const bool same = bestMedia >= 0 && std::abs(material - bestMaterial) <= 1e-9 * bestMaterial;
        const bool better = bestMedia < 0 || (!same && material < bestMaterial) ||
                            (same && (found.impressions * copies < best.impressions * bestCopies ||
                                      (found.impressions * copies == best.impressions * bestCopies && copies < bestCopies)));
        if (!better) continue;
        best = std::move(found);
        bestMedia = static_cast<int>(i);
        bestMaterial = material;
        bestCopies = copies;
    }
    if (bestMedia < 0) return fail(whyNothingFits(o, cancel));
    return finishPlan(o, bestMedia, best, plan, error);
}

}  // namespace pdffix
