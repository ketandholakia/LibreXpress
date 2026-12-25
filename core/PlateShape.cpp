#include "PlateShape.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace pdffix {

BitMask::BitMask(int w, int h, bool fill) : width(std::max(0, w)), height(std::max(0, h)) {
    rowBytes = (width + 7) >> 3;
    bits.assign(static_cast<size_t>(rowBytes) * height, fill ? uint8_t{0xFF} : uint8_t{0x00});
    if (fill && (width & 7) != 0) {
        const uint8_t tail = static_cast<uint8_t>((1u << (width & 7)) - 1u);
        for (int y = 0; y < height; ++y) bits[static_cast<size_t>(y) * rowBytes + rowBytes - 1] = tail;
    }
}

void BitMask::clear(bool fill) {
    std::fill(bits.begin(), bits.end(), fill ? uint8_t{0xFF} : uint8_t{0x00});
    if (fill && (width & 7) != 0) {
        const uint8_t tail = static_cast<uint8_t>((1u << (width & 7)) - 1u);
        for (int y = 0; y < height; ++y) bits[static_cast<size_t>(y) * rowBytes + rowBytes - 1] = tail;
    }
}

uint64_t BitMask::countSet() const {
    static const uint8_t pop[256] = {
        0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4,1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,
        1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
        1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
        2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,
        1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
        2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,
        2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,
        3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,4,5,5,6,5,6,6,7,5,6,6,7,6,7,7,8
    };
    uint64_t total = 0;
    for (int y = 0; y < height; ++y) {
        const size_t row = static_cast<size_t>(y) * rowBytes;
        for (int x = 0; x < rowBytes; ++x) total += pop[bits[row + x]];
    }
    return total;
}

bool BitMask::anySet() const {
    for (uint8_t b : bits)
        if (b != 0) return true;
    return false;
}

void orMask(BitMask* dst, const BitMask& src) {
    if (!dst || dst->width != src.width || dst->height != src.height) return;
    for (size_t i = 0; i < dst->bits.size(); ++i) dst->bits[i] |= src.bits[i];
}

void subtractMask(BitMask* dst, const BitMask& src) {
    if (!dst || dst->width != src.width || dst->height != src.height) return;
    for (size_t i = 0; i < dst->bits.size(); ++i) dst->bits[i] &= static_cast<uint8_t>(~src.bits[i]);
}

void fillRectMask(BitMask* dst, int x0, int y0, int x1, int y1, bool on) {
    if (!dst || dst->empty()) return;
    x0 = std::max(0, x0);
    y0 = std::max(0, y0);
    x1 = std::min(dst->width, x1);
    y1 = std::min(dst->height, y1);
    if (x0 >= x1 || y0 >= y1) return;
    for (int y = y0; y < y1; ++y) {
        const size_t row = static_cast<size_t>(y) * dst->rowBytes;
        for (int x = x0; x < x1; ++x) {
            uint8_t& byte = dst->bits[row + (x >> 3)];
            const uint8_t mask = static_cast<uint8_t>(1u << (x & 7));
            if (on) byte |= mask;
            else byte &= static_cast<uint8_t>(~mask);
        }
    }
}

namespace {

constexpr double kInf = 1e20;

void edt1d(const float* f, int n, float* d, int* v, float* z) {
    int k = 0;
    v[0] = 0;
    z[0] = -static_cast<float>(kInf);
    z[1] = static_cast<float>(kInf);
    for (int q = 1; q < n; ++q) {
        float s = 0;
        for (;;) {
            const int r = v[k];
            const double dq = q, dr = r;
            const double num = (static_cast<double>(f[q]) + dq * dq) - (static_cast<double>(f[r]) + dr * dr);
            const double den = 2.0 * (dq - dr);
            s = static_cast<float>(num / den);
            if (s > z[k] || k == 0) break;
            --k;
        }
        if (k == 0) {
            const int r = v[0];
            const double dq = q, dr = r;
            const double num = (static_cast<double>(f[q]) + dq * dq) - (static_cast<double>(f[r]) + dr * dr);
            const double den = 2.0 * (dq - dr);
            s = static_cast<float>(num / den);
            if (s <= z[0]) {
                v[0] = q;
                continue;
            }
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = static_cast<float>(kInf);
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < static_cast<float>(q)) ++k;
        const float dx = static_cast<float>(q - v[k]);
        d[q] = dx * dx + f[v[k]];
    }
}

// ---- Row-run connected components (O(runs) memory, never per-pixel labels) ----------------------------------

struct RowRun {
    int x0 = 0;
    int x1 = 0;  // exclusive
    int32_t root = 0;
};

struct RunGraph {
    std::vector<std::vector<RowRun>> rows;
    std::vector<int32_t> parent;
    std::vector<ShapePart> parts;
    std::vector<int32_t> remap;

    int32_t findRoot(int32_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    }

    int32_t unite(int32_t a, int32_t b) {
        a = findRoot(a);
        b = findRoot(b);
        if (a == b) return a;
        if (a < b) {
            parent[b] = a;
            return a;
        }
        parent[a] = b;
        return b;
    }

    void build(const BitMask& src) {
        rows.resize(src.height);
        parent.assign(1, 0);
        for (int y = 0; y < src.height; ++y) {
            auto& cur = rows[y];
            const uint8_t* rowPtr = src.bits.data() + static_cast<size_t>(y) * src.rowBytes;
            int x = 0;
            while (x < src.width) {
                // Skip empty bytes quickly.
                while (x + 8 <= src.width && (x & 7) == 0 && rowPtr[x >> 3] == 0) x += 8;
                if (x >= src.width) break;
                if (!((rowPtr[x >> 3] >> (x & 7)) & 1u)) {
                    ++x;
                    continue;
                }
                const int start = x++;
                while (x < src.width) {
                    if ((x & 7) == 0 && x + 8 <= src.width && rowPtr[x >> 3] == 0xFF) {
                        x += 8;
                        continue;
                    }
                    if (!((rowPtr[x >> 3] >> (x & 7)) & 1u)) break;
                    ++x;
                }
                const int32_t id = static_cast<int32_t>(parent.size());
                parent.push_back(id);
                cur.push_back({start, x, id});
            }
            if (y == 0 || cur.empty() || rows[y - 1].empty()) continue;
            auto& prev = rows[y - 1];
            size_t i = 0, j = 0;
            while (i < prev.size() && j < cur.size()) {
                if (prev[i].x1 <= cur[j].x0) {
                    ++i;
                } else if (cur[j].x1 <= prev[i].x0) {
                    ++j;
                } else {
                    const int32_t r = unite(prev[i].root, cur[j].root);
                    prev[i].root = r;
                    cur[j].root = r;
                    if (prev[i].x1 < cur[j].x1) ++i;
                    else ++j;
                }
            }
        }

        remap.assign(parent.size(), 0);
        for (size_t i = 1; i < parent.size(); ++i) {
            const int32_t root = findRoot(static_cast<int32_t>(i));
            if (remap[root] == 0) {
                const int32_t id = static_cast<int32_t>(parts.size()) + 1;
                remap[root] = id;
                ShapePart p;
                p.id = id;
                p.x0 = src.width;
                p.y0 = src.height;
                p.x1 = -1;
                p.y1 = -1;
                parts.push_back(p);
            }
            remap[i] = remap[root];
        }

        for (int y = 0; y < src.height; ++y) {
            for (auto& run : rows[y]) {
                run.root = remap[run.root];
                ShapePart& p = parts[run.root - 1];
                p.x0 = std::min(p.x0, run.x0);
                p.x1 = std::max(p.x1, run.x1 - 1);
                p.y0 = std::min(p.y0, y);
                p.y1 = std::max(p.y1, y);
                p.pixels += static_cast<uint64_t>(run.x1 - run.x0);
                if (y == 0 || y == src.height - 1 || run.x0 == 0 || run.x1 == src.width) p.touchesEdge = true;
            }
        }
    }
};

}  // namespace

namespace {

void copyStrip(const BitMask& src, int yStart, int outH, BitMask* out) {
    *out = BitMask(src.width, outH, false);
    for (int y = 0; y < outH; ++y) {
        std::copy_n(src.bits.data() + static_cast<size_t>(yStart + y) * src.rowBytes, src.rowBytes,
                    out->bits.data() + static_cast<size_t>(y) * out->rowBytes);
    }
}

void computeStripEdt(const BitMask& src, double maxRadiusPx, int yStart, int yEnd, KeepEdges keep,
                     std::vector<float>* outGrid, int* outGw, int* outPadLeft, int* outPadTop, int* outSy0) {
    const int pad = static_cast<int>(std::ceil(maxRadiusPx)) + 2;
    const int sy0 = std::max(0, yStart - pad);
    const int sy1 = std::min(src.height, yEnd + pad);
    const int padLeft = keep.left ? 0 : 1;
    const int padRight = keep.right ? 0 : 1;
    const int padTop = (keep.top || sy0 > 0) ? 0 : 1;
    const int padBottom = (keep.bottom || sy1 < src.height) ? 0 : 1;

    const int gw = src.width + padLeft + padRight;
    const int gh = (sy1 - sy0) + padTop + padBottom;
    const float cap = static_cast<float>((maxRadiusPx + 4.0) * (maxRadiusPx + 4.0) * 2.0 + 16.0);
    outGrid->assign(static_cast<size_t>(gw) * gh, cap);
    float* grid = outGrid->data();

    if (padTop) std::fill_n(grid, gw, 0.f);
    if (padBottom) std::fill_n(grid + static_cast<size_t>(gh - 1) * gw, gw, 0.f);
    for (int y = sy0; y < sy1; ++y) {
        const int gy = (y - sy0) + padTop;
        float* row = grid + static_cast<size_t>(gy) * gw;
        if (padLeft) row[0] = 0.f;
        if (padRight) row[gw - 1] = 0.f;
        const uint8_t* srcRow = src.bits.data() + static_cast<size_t>(y) * src.rowBytes;
        for (int x = 0; x < src.width; ++x) {
            if (!((srcRow[x >> 3] >> (x & 7)) & 1u)) row[x + padLeft] = 0.f;
        }
    }

    const int maxDim = std::max(gw, gh);
    std::vector<float> f(maxDim), d(maxDim), z(maxDim + 1);
    std::vector<int> v(maxDim);

    for (int gy = 0; gy < gh; ++gy) {
        float* row = grid + static_cast<size_t>(gy) * gw;
        std::copy_n(row, gw, f.data());
        edt1d(f.data(), gw, d.data(), v.data(), z.data());
        std::copy_n(d.data(), gw, row);
    }
    for (int gx = 0; gx < gw; ++gx) {
        for (int gy = 0; gy < gh; ++gy) f[gy] = grid[static_cast<size_t>(gy) * gw + gx];
        edt1d(f.data(), gh, d.data(), v.data(), z.data());
        for (int gy = 0; gy < gh; ++gy) grid[static_cast<size_t>(gy) * gw + gx] = d[gy];
    }

    *outGw = gw;
    *outPadLeft = padLeft;
    *outPadTop = padTop;
    *outSy0 = sy0;
}

}  // namespace

void shrinkMaskStripPair(const BitMask& src, double radiusA, double radiusB, int yStart, int yEnd,
                         KeepEdges keep, BitMask* outA, BitMask* outB) {
    yStart = std::max(0, yStart);
    yEnd = std::min(src.height, yEnd);
    const int outH = yEnd - yStart;
    if (src.empty() || outH <= 0) {
        if (outA) *outA = {};
        if (outB) *outB = {};
        return;
    }
    const double maxR = std::max(radiusA, radiusB);
    if (maxR <= 0.0) {
        if (outA) copyStrip(src, yStart, outH, outA);
        if (outB) copyStrip(src, yStart, outH, outB);
        return;
    }

    std::vector<float> grid;
    int gw = 0, padLeft = 0, padTop = 0, sy0 = 0;
    computeStripEdt(src, maxR, yStart, yEnd, keep, &grid, &gw, &padLeft, &padTop, &sy0);

    const auto thresholdToMask = [&](double r, BitMask* out) {
        if (!out) return;
        if (r <= 0.0) {
            copyStrip(src, yStart, outH, out);
            return;
        }
        const double threshSq = (r + 0.5) * (r + 0.5);
        *out = BitMask(src.width, outH, false);
        for (int y = 0; y < outH; ++y) {
            const int gy = (yStart + y - sy0) + padTop;
            const float* row = grid.data() + static_cast<size_t>(gy) * gw;
            for (int x = 0; x < src.width; ++x) {
                if (static_cast<double>(row[x + padLeft]) > threshSq) out->set(x, y, true);
            }
        }
    };
    thresholdToMask(radiusA, outA);
    thresholdToMask(radiusB, outB);
}

BitMask shrinkMaskStrip(const BitMask& src, double radiusPx, int yStart, int yEnd, KeepEdges keep) {
    BitMask out;
    shrinkMaskStripPair(src, radiusPx, -1.0, yStart, yEnd, keep, &out, nullptr);
    return out;
}

BitMask dilateMaskStrip(const BitMask& src, double radiusPx, int yStart, int yEnd, KeepEdges keep) {
    yStart = std::max(0, yStart);
    yEnd = std::min(src.height, yEnd);
    const int outH = yEnd - yStart;
    if (src.empty() || outH <= 0) return {};
    if (radiusPx <= 0.0) {
        BitMask out;
        copyStrip(src, yStart, outH, &out);
        return out;
    }

    const int pad = static_cast<int>(std::ceil(radiusPx)) + 2;
    const int sy0 = std::max(0, yStart - pad);
    const int sy1 = std::min(src.height, yEnd + pad);
    // Inverted relative to shrink: keep.edge means outside src is 1 (so 0 distance to nearest 1-pixel).
    const int padLeft = keep.left ? 1 : 0;
    const int padRight = keep.right ? 1 : 0;
    const int padTop = (keep.top && sy0 == 0) ? 1 : 0;
    const int padBottom = (keep.bottom && sy1 == src.height) ? 1 : 0;

    const int gw = src.width + padLeft + padRight;
    const int gh = (sy1 - sy0) + padTop + padBottom;
    const float cap = static_cast<float>((radiusPx + 4.0) * (radiusPx + 4.0) * 2.0 + 16.0);
    std::vector<float> grid(static_cast<size_t>(gw) * gh, cap);

    if (padTop) std::fill_n(grid.data(), gw, 0.f);
    if (padBottom) std::fill_n(grid.data() + static_cast<size_t>(gh - 1) * gw, gw, 0.f);
    for (int y = sy0; y < sy1; ++y) {
        const int gy = (y - sy0) + padTop;
        float* row = grid.data() + static_cast<size_t>(gy) * gw;
        if (padLeft) row[0] = 0.f;
        if (padRight) row[gw - 1] = 0.f;
        const uint8_t* srcRow = src.bits.data() + static_cast<size_t>(y) * src.rowBytes;
        for (int x = 0; x < src.width; ++x) {
            if ((srcRow[x >> 3] >> (x & 7)) & 1u) row[x + padLeft] = 0.f;
        }
    }

    const int maxDim = std::max(gw, gh);
    std::vector<float> f(maxDim), d(maxDim), z(maxDim + 1);
    std::vector<int> v(maxDim);

    for (int gy = 0; gy < gh; ++gy) {
        float* row = grid.data() + static_cast<size_t>(gy) * gw;
        std::copy_n(row, gw, f.data());
        edt1d(f.data(), gw, d.data(), v.data(), z.data());
        std::copy_n(d.data(), gw, row);
    }
    for (int gx = 0; gx < gw; ++gx) {
        for (int gy = 0; gy < gh; ++gy) f[gy] = grid[static_cast<size_t>(gy) * gw + gx];
        edt1d(f.data(), gh, d.data(), v.data(), z.data());
        for (int gy = 0; gy < gh; ++gy) grid[static_cast<size_t>(gy) * gw + gx] = d[gy];
    }

    const double threshSq = (radiusPx + 0.5) * (radiusPx + 0.5);
    BitMask out(src.width, outH, false);
    for (int y = 0; y < outH; ++y) {
        const int gy = (yStart + y - sy0) + padTop;
        const float* row = grid.data() + static_cast<size_t>(gy) * gw;
        for (int x = 0; x < src.width; ++x) {
            if (static_cast<double>(row[x + padLeft]) <= threshSq) out.set(x, y, true);
        }
    }
    return out;
}

BitMask shrinkMask(const BitMask& src, double radiusPx, KeepEdges keep) {
    if (src.empty()) return {};
    if (radiusPx <= 0.0) return src;
    constexpr int kTargetFloats = 4 * 1024 * 1024;  // ~16 MB working buffer
    const int stripH = std::clamp(kTargetFloats / std::max(1, src.width), 64, std::max(64, src.height));
    BitMask out(src.width, src.height, false);
    for (int y0 = 0; y0 < src.height; y0 += stripH) {
        const int y1 = std::min(src.height, y0 + stripH);
        const BitMask strip = shrinkMaskStrip(src, radiusPx, y0, y1, keep);
        for (int y = 0; y < y1 - y0; ++y) {
            std::copy_n(strip.bits.data() + static_cast<size_t>(y) * strip.rowBytes, strip.rowBytes,
                        out.bits.data() + static_cast<size_t>(y0 + y) * out.rowBytes);
        }
    }
    return out;
}

std::vector<ShapePart> findShapeParts(const BitMask& src) {
    if (src.empty()) return {};
    RunGraph graph;
    graph.build(src);
    return std::move(graph.parts);
}

void filterShapePartsInPlace(BitMask* mask, const std::vector<bool>& keepById) {
    if (!mask || mask->empty()) return;
    RunGraph graph;
    graph.build(*mask);
    mask->clear(false);
    for (int y = 0; y < mask->height; ++y) {
        for (const auto& run : graph.rows[y]) {
            const size_t idx = static_cast<size_t>(run.root - 1);
            if (idx < keepById.size() && keepById[idx]) {
                for (int x = run.x0; x < run.x1; ++x) mask->set(x, y, true);
            }
        }
    }
}

std::vector<ShapePart> findAndFilterWhiteParts(BitMask* mask, bool keepEdgeParts, uint64_t minPixels) {
    if (!mask || mask->empty()) return {};
    RunGraph graph;
    graph.build(*mask);
    std::vector<ShapePart> reported;
    std::vector<bool> keep(graph.parts.size(), false);
    for (const auto& p : graph.parts) {
        if (p.pixels < minPixels) continue;
        reported.push_back(p);
        if (!p.touchesEdge || keepEdgeParts) keep[p.id - 1] = true;
    }
    mask->clear(false);
    for (int y = 0; y < mask->height; ++y) {
        for (const auto& run : graph.rows[y]) {
            if (keep[run.root - 1]) {
                for (int x = run.x0; x < run.x1; ++x) mask->set(x, y, true);
            }
        }
    }
    return reported;
}

std::vector<ShapePart> filterWhiteObjectParts(BitMask* whiteMask, const BitMask& paintedOrInk,
                                              bool keepEdgeParts, uint64_t minReportPixels,
                                              KeepEdges interiorEdges) {
    if (!whiteMask || whiteMask->empty()) return {};
    const int w = whiteMask->width;
    const int h = whiteMask->height;
    RunGraph graph;
    graph.build(*whiteMask);
    const size_t nParts = graph.parts.size();
    std::vector<bool> has2x2(nParts, false);
    std::vector<bool> touchesUnpainted(nParts, false);
    std::vector<bool> touchesRealEdge(nParts, false);

    // 1. Check real outer edges (ignoring strip interior edges).
    for (int y = 0; y < h; ++y) {
        for (const auto& run : graph.rows[y]) {
            const size_t idx = static_cast<size_t>(run.root - 1);
            if ((!interiorEdges.top && y == 0) || (!interiorEdges.bottom && y == h - 1) ||
                (!interiorEdges.left && run.x0 == 0) || (!interiorEdges.right && run.x1 == w)) {
                touchesRealEdge[idx] = true;
            }
            // Check 4-neighbors of this run against paintedOrInk (only needed if not already marked).
            if (!touchesUnpainted[idx]) {
                if (run.x0 > 0 && !paintedOrInk.get(run.x0 - 1, y)) touchesUnpainted[idx] = true;
                else if (run.x1 < w && !paintedOrInk.get(run.x1, y)) touchesUnpainted[idx] = true;
                else {
                    for (int x = run.x0; x < run.x1; ++x) {
                        if ((y > 0 && !paintedOrInk.get(x, y - 1)) ||
                            (y + 1 < h && !paintedOrInk.get(x, y + 1))) {
                            touchesUnpainted[idx] = true;
                            break;
                        }
                    }
                }
            }
        }
    }

    // 2. Check for any 2x2 block of set pixels inside each component (O(runs)).
    for (int y = 0; y + 1 < h; ++y) {
        const auto& r0 = graph.rows[y];
        const auto& r1 = graph.rows[y + 1];
        size_t i = 0, j = 0;
        while (i < r0.size() && j < r1.size()) {
            if (r0[i].x1 <= r1[j].x0) {
                ++i;
            } else if (r1[j].x1 <= r0[i].x0) {
                ++j;
            } else {
                const int ov = std::min(r0[i].x1, r1[j].x1) - std::max(r0[i].x0, r1[j].x0);
                if (ov >= 2) has2x2[static_cast<size_t>(r0[i].root - 1)] = true;
                if (r0[i].x1 < r1[j].x1) ++i;
                else ++j;
            }
        }
    }

    std::vector<bool> keep(nParts, false);
    std::vector<ShapePart> reported;
    for (size_t i = 0; i < nParts; ++i) {
        // Drop a part only if it has no 2x2 block AND touches an unpainted/ink-free pixel.
        if (!has2x2[i] && touchesUnpainted[i]) continue;
        // Always report parts >= minReportPixels (including edge parts, so UI/tests see backgrounds).
        if (graph.parts[i].pixels >= minReportPixels) {
            ShapePart p = graph.parts[i];
            p.touchesEdge = touchesRealEdge[i];
            reported.push_back(p);
        }
        // Edge-touching parts are only kept in whiteMask when the caller opts to keep them.
        if (touchesRealEdge[i] && !keepEdgeParts) continue;
        keep[i] = true;
    }

    whiteMask->clear(false);
    for (int y = 0; y < h; ++y) {
        for (const auto& run : graph.rows[y]) {
            if (keep[static_cast<size_t>(run.root - 1)]) {
                for (int x = run.x0; x < run.x1; ++x) whiteMask->set(x, y, true);
            }
        }
    }
    return reported;
}

void fillEdgesTouchingWhite(BitMask* artMask, const BitMask& anyInkMask, const BitMask& whiteMask) {
    if (!artMask || artMask->empty()) return;
    if (anyInkMask.width != artMask->width || anyInkMask.height != artMask->height) return;
    if (whiteMask.width != artMask->width || whiteMask.height != artMask->height) return;
    const int w = artMask->width;
    const int h = artMask->height;
    for (int y = 0; y < h; ++y) {
        const uint8_t* anyRow = anyInkMask.bits.data() + static_cast<size_t>(y) * anyInkMask.rowBytes;
        const uint8_t* artRow = artMask->bits.data() + static_cast<size_t>(y) * artMask->rowBytes;
        for (int b = 0; b < anyInkMask.rowBytes; ++b) {
            const uint8_t cand = static_cast<uint8_t>(anyRow[b] & ~artRow[b]);
            if (cand == 0) continue;
            const int xBase = b << 3;
            const int xEnd = std::min(w, xBase + 8);
            for (int x = xBase; x < xEnd; ++x) {
                if (!((cand >> (x & 7)) & 1u)) continue;
                bool touches = false;
                for (int dy = -1; dy <= 1 && !touches; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        const int nx = x + dx;
                        if (nx >= 0 && nx < w && whiteMask.get(nx, ny)) {
                            touches = true;
                            break;
                        }
                    }
                }
                if (touches) artMask->set(x, y, true);
            }
        }
    }
}

void fillEnclosedFaintParts(BitMask* artMask, const BitMask& paintedOrInk) {
    if (!artMask || artMask->empty()) return;
    if (paintedOrInk.width != artMask->width || paintedOrInk.height != artMask->height) return;
    const int w = artMask->width;
    const int h = artMask->height;

    BitMask faint = paintedOrInk;
    subtractMask(&faint, *artMask);
    if (!faint.anySet()) return;

    RunGraph graph;
    graph.build(faint);
    const size_t nParts = graph.parts.size();
    std::vector<bool> has2x2(nParts, false);
    std::vector<bool> touchesUnpainted(nParts, false);

    for (int y = 0; y < h; ++y) {
        for (const auto& run : graph.rows[y]) {
            const size_t idx = static_cast<size_t>(run.root - 1);
            if (!touchesUnpainted[idx]) {
                if (run.x0 > 0 && !paintedOrInk.get(run.x0 - 1, y)) touchesUnpainted[idx] = true;
                else if (run.x1 < w && !paintedOrInk.get(run.x1, y)) touchesUnpainted[idx] = true;
                else {
                    for (int x = run.x0; x < run.x1; ++x) {
                        if ((y > 0 && !paintedOrInk.get(x, y - 1)) ||
                            (y + 1 < h && !paintedOrInk.get(x, y + 1))) {
                            touchesUnpainted[idx] = true;
                            break;
                        }
                    }
                }
            }
        }
    }

    for (int y = 0; y + 1 < h; ++y) {
        const auto& r0 = graph.rows[y];
        const auto& r1 = graph.rows[y + 1];
        size_t i = 0, j = 0;
        while (i < r0.size() && j < r1.size()) {
            if (r0[i].x1 <= r1[j].x0) {
                ++i;
            } else if (r1[j].x1 <= r0[i].x0) {
                ++j;
            } else {
                const int ov = std::min(r0[i].x1, r1[j].x1) - std::max(r0[i].x0, r1[j].x0);
                if (ov >= 2) has2x2[static_cast<size_t>(r0[i].root - 1)] = true;
                if (r0[i].x1 < r1[j].x1) ++i;
                else ++j;
            }
        }
    }

    for (int y = 0; y < h; ++y) {
        for (const auto& run : graph.rows[y]) {
            const size_t idx = static_cast<size_t>(run.root - 1);
            if (!has2x2[idx] && !touchesUnpainted[idx]) {
                for (int x = run.x0; x < run.x1; ++x) artMask->set(x, y, true);
            }
        }
    }
}

std::vector<ShapePart> findLostParts(const BitMask& original, const BitMask& shrunk, BitMask* outLostMask) {
    if (original.empty()) {
        if (outLostMask) *outLostMask = {};
        return {};
    }
    RunGraph graph;
    graph.build(original);
    std::vector<bool> survived(graph.parts.size(), false);
    for (int y = 0; y < original.height; ++y) {
        for (const auto& run : graph.rows[y]) {
            if (survived[run.root - 1]) continue;
            for (int x = run.x0; x < run.x1; ++x) {
                if (shrunk.get(x, y)) {
                    survived[run.root - 1] = true;
                    break;
                }
            }
        }
    }
    std::vector<ShapePart> lost;
    for (const auto& p : graph.parts) {
        if (!survived[p.id - 1]) lost.push_back(p);
    }
    if (outLostMask) {
        *outLostMask = BitMask(original.width, original.height, false);
        for (int y = 0; y < original.height; ++y) {
            for (const auto& run : graph.rows[y]) {
                if (!survived[run.root - 1]) {
                    for (int x = run.x0; x < run.x1; ++x) outLostMask->set(x, y, true);
                }
            }
        }
    }
    return lost;
}

namespace {

inline uint64_t vertexKey(int x, int y) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(y);
}

struct CompactEdge {
    int32_t x0 = 0;
    int32_t y0 = 0;
    uint8_t flags = 0;  // bits 0..1: dir (0=R,1=D,2=L,3=U), bit 2: used
    uint8_t dir() const { return flags & 3u; }
    bool used() const { return (flags & 4u) != 0; }
    void markUsed() { flags |= 4u; }
};

// Compact open-addressed linked list hash table mapping vertexKey -> head edge index (no per-vertex heap alloc!).
struct EdgeIndex {
    static constexpr uint64_t kEmpty = ~uint64_t{0};
    std::vector<uint64_t> keys;
    std::vector<int32_t> heads;
    std::vector<int32_t> next;

    void init(size_t edgeCount) {
        size_t cap = 16;
        while (cap < edgeCount * 2) cap <<= 1;
        keys.assign(cap, kEmpty);
        heads.assign(cap, -1);
        next.assign(edgeCount, -1);
    }

    size_t slot(uint64_t key) const {
        uint64_t h = key * 11400714819323198485ull;
        h ^= h >> 32;
        return static_cast<size_t>(h) & (keys.size() - 1);
    }

    void insert(uint64_t key, int32_t edgeIdx) {
        size_t i = slot(key);
        while (keys[i] != kEmpty && keys[i] != key) i = (i + 1) & (keys.size() - 1);
        keys[i] = key;
        next[edgeIdx] = heads[i];
        heads[i] = edgeIdx;
    }

    int32_t findHead(uint64_t key) const {
        size_t i = slot(key);
        while (keys[i] != kEmpty) {
            if (keys[i] == key) return heads[i];
            i = (i + 1) & (keys.size() - 1);
        }
        return -1;
    }
};

double pointToSegmentDistSq(const ShapePoint& p, const ShapePoint& a, const ShapePoint& b) {
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double lenSq = dx * dx + dy * dy;
    if (lenSq <= 0.0) {
        const double ex = p.x - a.x, ey = p.y - a.y;
        return ex * ex + ey * ey;
    }
    const double t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / lenSq, 0.0, 1.0);
    const double px = a.x + t * dx - p.x;
    const double py = a.y + t * dy - p.y;
    return px * px + py * py;
}

void rdpRange(const std::vector<ShapePoint>& pts, size_t first, size_t last, double tolSq, std::vector<bool>& keep) {
    if (last <= first + 1) return;
    std::vector<std::pair<size_t, size_t>> stack;
    stack.emplace_back(first, last);
    while (!stack.empty()) {
        const auto [lo, hi] = stack.back();
        stack.pop_back();
        if (hi <= lo + 1) continue;
        double maxDist = -1.0;
        size_t best = lo;
        for (size_t i = lo + 1; i < hi; ++i) {
            const double d = pointToSegmentDistSq(pts[i], pts[lo], pts[hi]);
            if (d > maxDist) {
                maxDist = d;
                best = i;
            }
        }
        if (maxDist > tolSq) {
            keep[best] = true;
            stack.emplace_back(lo, best);
            stack.emplace_back(best, hi);
        }
    }
}

std::vector<ShapePoint> simplifyClosedLoop(const std::vector<ShapePoint>& raw, double tolPx) {
    if (raw.size() <= 3) return raw;
    std::vector<ShapePoint> pts;
    pts.reserve(raw.size());
    const size_t n = raw.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& prev = raw[(i + n - 1) % n];
        const auto& cur = raw[i];
        const auto& next = raw[(i + 1) % n];
        const double cross = (cur.x - prev.x) * (next.y - cur.y) - (cur.y - prev.y) * (next.x - cur.x);
        if (std::abs(cross) > 1e-9) pts.push_back(cur);
    }
    if (pts.size() <= 4 || tolPx <= 0.0) return pts;

    size_t i0 = 0, i1 = 0;
    double bestDist = -1.0;
    for (size_t i = 1; i < pts.size(); ++i) {
        const double dx = pts[i].x - pts[0].x, dy = pts[i].y - pts[0].y;
        const double d = dx * dx + dy * dy;
        if (d > bestDist) {
            bestDist = d;
            i1 = i;
        }
    }
    if (i1 == i0) return pts;

    std::vector<ShapePoint> chain;
    chain.reserve(pts.size() + 1);
    for (size_t i = 0; i < pts.size(); ++i) chain.push_back(pts[(i0 + i) % pts.size()]);
    chain.push_back(pts[i0]);

    const double tolSq = tolPx * tolPx;
    std::vector<bool> keep(chain.size(), false);
    keep[0] = true;
    keep[i1] = true;
    keep[chain.size() - 1] = true;
    rdpRange(chain, 0, i1, tolSq, keep);
    rdpRange(chain, i1, chain.size() - 1, tolSq, keep);

    std::vector<ShapePoint> out;
    out.reserve(pts.size());
    for (size_t i = 0; i < pts.size(); ++i)
        if (keep[i]) out.push_back(chain[i]);
    return out.size() >= 3 ? out : pts;
}

}  // namespace

std::vector<ShapeLoop> traceMaskContours(const BitMask& mask, double tolerancePx) {
    std::vector<ShapeLoop> loops;
    if (mask.empty()) return loops;

    static constexpr int dx[4] = {1, 0, -1, 0};
    static constexpr int dy[4] = {0, 1, 0, -1};

    std::vector<CompactEdge> edges;
    for (int y = 0; y < mask.height; ++y) {
        const uint8_t* rowPtr = mask.bits.data() + static_cast<size_t>(y) * mask.rowBytes;
        const uint8_t* upPtr = y > 0 ? mask.bits.data() + static_cast<size_t>(y - 1) * mask.rowBytes : nullptr;
        const uint8_t* dnPtr = y + 1 < mask.height ? mask.bits.data() + static_cast<size_t>(y + 1) * mask.rowBytes : nullptr;
        for (int b = 0; b < mask.rowBytes; ++b) {
            const uint8_t curByte = rowPtr[b];
            if (curByte == 0) continue;
            // Fast skip when entire 8-pixel byte and all neighbors are solid 1.
            if (curByte == 0xFF && upPtr && dnPtr && upPtr[b] == 0xFF && dnPtr[b] == 0xFF &&
                b > 0 && b + 1 < mask.rowBytes && rowPtr[b - 1] == 0xFF && rowPtr[b + 1] == 0xFF)
                continue;
            const int xBase = b << 3;
            const int xEnd = std::min(mask.width, xBase + 8);
            for (int x = xBase; x < xEnd; ++x) {
                if (!((curByte >> (x & 7)) & 1u)) continue;
                if (!mask.get(x, y - 1)) edges.push_back({x, y, 0});
                if (!mask.get(x + 1, y)) edges.push_back({x + 1, y, 1});
                if (!mask.get(x, y + 1)) edges.push_back({x + 1, y + 1, 2});
                if (!mask.get(x - 1, y)) edges.push_back({x, y + 1, 3});
            }
        }
    }
    if (edges.empty()) return loops;

    EdgeIndex index;
    index.init(edges.size());
    for (int32_t i = 0; i < static_cast<int32_t>(edges.size()); ++i) {
        index.insert(vertexKey(edges[i].x0, edges[i].y0), i);
    }

    for (size_t start = 0; start < edges.size(); ++start) {
        if (edges[start].used()) continue;
        std::vector<ShapePoint> raw;
        int32_t cur = static_cast<int32_t>(start);
        while (!edges[cur].used()) {
            CompactEdge& e = edges[cur];
            e.markUsed();
            raw.push_back({static_cast<double>(e.x0), static_cast<double>(e.y0)});
            const uint8_t d = e.dir();
            const int nx = e.x0 + dx[d];
            const int ny = e.y0 + dy[d];
            int32_t cand = index.findHead(vertexKey(nx, ny));
            int32_t next = -1;
            int bestTurn = 5;
            while (cand >= 0) {
                if (!edges[cand].used()) {
                    const int turn = (static_cast<int>(edges[cand].dir()) - static_cast<int>(d) + 4) % 4;
                    const int score = (turn == 1) ? 0 : (turn == 0) ? 1 : (turn == 3) ? 2 : 3;
                    if (score < bestTurn) {
                        bestTurn = score;
                        next = cand;
                    }
                }
                cand = index.next[cand];
            }
            if (next < 0) break;
            cur = next;
        }
        if (raw.size() >= 4) loops.push_back({simplifyClosedLoop(raw, tolerancePx)});
    }
    return loops;
}

}  // namespace pdffix
