#pragma once

// Binary pixel shape operations for prepress plates: exact Euclidean shrink, run-based connected parts,
// and simplified closed contour paths. Knows nothing about PDF or Qt.
// Specification: docs/prepress/WHITE_PLATE_SPEC.md section 8.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pdffix {

/** Packed 1-bit-per-pixel mask (row-major, little-endian bits). */
struct BitMask {
    int width = 0;
    int height = 0;
    int rowBytes = 0;
    std::vector<uint8_t> bits;

    BitMask() = default;
    BitMask(int w, int h, bool fill = false);

    bool empty() const { return width <= 0 || height <= 0 || bits.empty(); }
    void clear(bool fill = false);

    bool get(int x, int y) const {
        if (x < 0 || y < 0 || x >= width || y >= height) return false;
        return (bits[static_cast<size_t>(y) * rowBytes + (x >> 3)] >> (x & 7)) & 1u;
    }

    void set(int x, int y, bool on = true) {
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        uint8_t& byte = bits[static_cast<size_t>(y) * rowBytes + (x >> 3)];
        const uint8_t mask = static_cast<uint8_t>(1u << (x & 7));
        if (on) byte |= mask;
        else byte &= static_cast<uint8_t>(~mask);
    }

    uint64_t countSet() const;
    bool anySet() const;
};

/** Which edges of a mask are treated as continuing outside (no shrink at bleed edges). */
struct KeepEdges {
    bool left = false;
    bool top = false;
    bool right = false;
    bool bottom = false;
};

struct ShapePoint {
    double x = 0;
    double y = 0;
};

/** A closed polygon in pixel edge coordinates (pixel (x,y) spans [x, x+1] x [y, y+1]). */
struct ShapeLoop {
    std::vector<ShapePoint> points;
};

struct ShapePart {
    int id = 0;
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;  // inclusive
    int y1 = 0;  // inclusive
    uint64_t pixels = 0;
    bool touchesEdge = false;
};

/** Bitwise OR: dst |= src (same dimensions). */
void orMask(BitMask* dst, const BitMask& src);

/** Bitwise AND NOT: dst &= ~src (same dimensions). */
void subtractMask(BitMask* dst, const BitMask& src);

/** Fills [x0, x1) x [y0, y1) clamped to mask bounds. */
void fillRectMask(BitMask* dst, int x0, int y0, int x1, int y1, bool on = true);

/**
 * Exact Euclidean erosion (shrink) of `src` by `radiusPx` pixels from every edge.
 * A pixel is kept iff its center is more than `radiusPx + 0.5` pixels from the nearest 0-pixel center
 * (so a radius of 0 keeps every pixel, and the shrink is isotropic in every direction).
 * Edges listed in `keep` treat outside pixels as 1 (no shrink at bleed boundaries).
 */
BitMask shrinkMask(const BitMask& src, double radiusPx, KeepEdges keep = {});

/**
 * Same exact shrink computed on a horizontal strip [yStart, yEnd) of `src`, keeping memory bounded
 * for very large masks. `keep.top`/`keep.bottom` apply only at y == 0 and y == src.height.
 */
BitMask shrinkMaskStrip(const BitMask& src, double radiusPx, int yStart, int yEnd, KeepEdges keep = {});

/**
 * Computes two exact Euclidean shrinks (`radiusA` and `radiusB`) on the same horizontal strip
 * [yStart, yEnd) using a single 2D distance transform pass.
 */
void shrinkMaskStripPair(const BitMask& src, double radiusA, double radiusB, int yStart, int yEnd,
                         KeepEdges keep, BitMask* outA, BitMask* outB);

/**
 * Exact Euclidean dilation (grow) of a horizontal strip [yStart, yEnd) of `src` by `radiusPx`
 * pixels in every direction. A pixel is set iff its center is at most `radiusPx + 0.5` pixels
 * from the nearest 1-pixel center of `src`.
 */
BitMask dilateMaskStrip(const BitMask& src, double radiusPx, int yStart, int yEnd, KeepEdges keep = {});

/**
 * Run-based 4-connected component analysis of `src`. Never allocates a per-pixel label buffer.
 * Returns metadata for each component (1-based `id`).
 */
std::vector<ShapePart> findShapeParts(const BitMask& src);

/**
 * Filters 4-connected components of `src` using a predicate `keep(const ShapePart&)`.
 * Writes only kept components into the returned mask (or modifies `mask` in place with `filterShapePartsInPlace`).
 */
void filterShapePartsInPlace(BitMask* mask, const std::vector<bool>& keepById);

/**
 * Finds 4-connected components of `src` and returns metadata; if `dropTouchingEdge` is true,
 * clears components that touch any outer edge of `src` directly in `src`.
 * If `minPixels > 1`, components with fewer pixels are ignored/cleared without being returned.
 */
std::vector<ShapePart> findAndFilterWhiteParts(BitMask* mask, bool keepEdgeParts, uint64_t minPixels = 1);

/**
 * Filters a white-object candidate mask (`painted & ~anyInk`):
 * - Drops any 4-connected part that has NO 2x2 block of set pixels AND touches a pixel where
 *   neither `painted` nor `anyInk` is set (an open anti-aliasing edge sliver).
 * - Never deletes single pixels from a part that stays (prevents holes inside small white text).
 * - If `keepEdgeParts` is false, drops parts touching real outer edges (edges NOT marked in `interiorEdges`).
 * - Parts with fewer than `minReportPixels` pixels are still KEPT in `whiteMask` when they pass
 *   the rules above (they would otherwise become holes inside artwork), just not returned.
 */
std::vector<ShapePart> filterWhiteObjectParts(BitMask* whiteMask, const BitMask& paintedOrInk,
                                              bool keepEdgeParts, uint64_t minReportPixels = 6,
                                              KeepEdges interiorEdges = {});

/**
 * Adds each pixel from `anyInkMask` that is not yet in `artMask` and touches a set pixel in
 * `whiteMask` (in any of the 8 directions).
 */
void fillEdgesTouchingWhite(BitMask* artMask, const BitMask& anyInkMask, const BitMask& whiteMask);

/**
 * Finds 4-connected parts that are in `paintedOrInk` but not yet in `artMask`.
 * Adds a part to `artMask` only if it has NO 2x2 block of pixels anywhere AND touches
 * NO pixel that is outside `paintedOrInk` (neither painted nor inked).
 * A real area of faint ink (such as 2%) has 2x2 blocks and stays excluded.
 */
void fillEnclosedFaintParts(BitMask* artMask, const BitMask& paintedOrInk);

/**
 * Finds parts in `original` that have zero pixels left in `shrunk`.
 * Uses row runs (no per-pixel label array). If `outLostMask` is non-null, writes all lost pixels there.
 */
std::vector<ShapePart> findLostParts(const BitMask& original, const BitMask& shrunk, BitMask* outLostMask = nullptr);

/**
 * Traces closed pixel-edge contours of `mask` and simplifies each loop with Douglas-Peucker
 * tolerance `tolerancePx` (0.71 px ≈ 0.015 mm at 1200 ppi).
 * Outer loops and holes have opposite winding so both nonzero and even-odd fill rules match.
 * Processes contours using a compact open-addressed hash table instead of storing per-vertex vectors.
 */
std::vector<ShapeLoop> traceMaskContours(const BitMask& mask, double tolerancePx = 0.71);

}  // namespace pdffix
