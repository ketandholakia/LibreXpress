// ExportGeometry: page-box selection, units, checked raster dimensions and page-range parsing.
//
// Everything here is a pure function of (page dictionary data, box choice, DPI). It never reads viewer zoom,
// raster width, theme, canvas, overlays or selection (Phase 8.1 brief section 8).
//
// Coordinate conventions
//   * PageBoxData holds rectangles exactly as stored in the PDF page dictionary: user-space units, origin at the
//     lower-left, UNROTATED, UNSCALED by UserUnit. x0<x1 and y0<y1 are normalised on input.
//   * Rotation (/Rotate, multiples of 90) swaps width/height of the exported page; UserUnit scales user units to
//     1/72 inch. Each is applied exactly once, here, and nowhere else (Phase 8.0: MuPDF's fz_bound_page_box also
//     applies both once, so a rasterizer must pass the selected rect through and must NOT re-apply them).
//
// Pixel boundary rounding (single rule, used by planner, rasterizer and verification)
//   scale   = dpi / 72                         (exact; no per-axis variation)
//   widthPx = ceil(widthPt * scale - 1e-6)     (outward rounding, as fz_round_rect would, with a 1e-6 px tolerance so
//   heightPx= ceil(heightPt * scale - 1e-6)     floating-point noise such as 2480.0000000001 does not add a pixel)
//   Origin is the box's top-left after rotation; the last pixel row/column may be partially covered.
//
// Temporary adjusted PDF (documented for the later rasterizer, NOT implemented in 8.1)
//   MuPDF renders only artwork inside the page's CropBox (Phase 8.0 finding F2). When the selected box is larger than
//   the CropBox but inside the MediaBox, the rasterizer must work on a temporary copy of the snapshot whose page
//   dictionary has /CropBox := the selected box (pdf_dict_put_rect + pdf_save_document, as in the 8.0 'adjust' spike),
//   leaving the original and the snapshot untouched. EffectivePageBox::requiresAdjustedCropBox says when. Boxes that
//   extend beyond the MediaBox are refused with "geometry.box_outside_media".
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "export/ExportTypes.h"

namespace pdffix::pexport {

struct Rect {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    double width() const { return x1 - x0; }
    double height() const { return y1 - y0; }
};

/** Raw page dictionary facts, as a document reader would supply them. */
struct PageBoxData {
    Rect media;
    bool hasCrop = false;  Rect crop;
    bool hasTrim = false;  Rect trim;
    bool hasBleed = false; Rect bleed;
    bool hasArt = false;   Rect art;
    int rotate = 0;           // /Rotate; any integer multiple of 90 (negative allowed)
    double userUnit = 1.0;    // /UserUnit
};

struct EffectivePageBox {
    PageBoxKind requested = PageBoxKind::Crop;
    PageBoxKind actual = PageBoxKind::Crop;   // differs from requested when a missing box fell back
    bool fellBack = false;                    // requested box absent; per PDF spec Trim/Bleed/Art default to CropBox
    Rect rect;                                // selected box in unrotated user space (after clipping Crop to Media)
    int rotation = 0;                         // normalised to 0/90/180/270
    double userUnit = 1.0;
    double widthPt = 0, heightPt = 0;         // exported page size in points: rotation and UserUnit applied once
    double widthMm = 0, heightMm = 0;
    bool requiresAdjustedCropBox = false;     // selected box lies outside the page's CropBox (but inside MediaBox)
    bool cropWasClippedToMedia = false;
};

struct RasterSize {
    std::uint32_t widthPx = 0, heightPx = 0;
    double dpi = 0;
};

constexpr double kMmPerPoint = 25.4 / 72.0;

// ---- checked 64-bit arithmetic (shared with the planner) ----
bool checkedAdd(std::uint64_t a, std::uint64_t b, std::uint64_t* out);
bool checkedMul(std::uint64_t a, std::uint64_t b, std::uint64_t* out);

/** Normalises a /Rotate value; false if it is not a multiple of 90. */
bool normalizeRotation(int rotate, int* out);

/** Normalises corner order; false on non-finite or zero-area rectangles. */
bool normalizeRect(Rect* r);

/**
 * Selects `kind` from the page data. Missing Trim/Bleed/Art fall back to the CropBox (reported via fellBack);
 * a missing CropBox falls back to MediaBox. Errors use the codes "geometry.*".
 */
bool selectPageBox(const PageBoxData& page, PageBoxKind kind, EffectivePageBox* out, std::vector<ExportIssue>* issues);

/** Applies the single rounding rule above. Errors: geometry.raster_overflow, geometry.raster_side, geometry.raster_pixels. */
bool computeRasterSize(double widthPt, double heightPt, double dpi, const ExportLimits& limits, RasterSize* out,
                       std::vector<ExportIssue>* issues);

// ---- page ranges ----
/**
 * Grammar (1-based user pages, whitespace ignored):  list := item {',' item};  item := N | N '-' M | N '-'
 *   N,M are decimal integers >= 1 with at most 9 digits; "N-" runs to the last page; "-M" is NOT accepted (ambiguous).
 *   Reversed ranges (5-3), empty items (",,"), and unknown characters are syntax errors.
 *   A page above pageCount is an error (never clamped) except the open end of "N-".
 * Ordering and duplicates are defined explicitly: the result is the set of pages in ASCENDING document order with
 * duplicates removed. "3,1,3,2-3" => {1,2,3}. A warning "scope.range_normalized" reports when the text contained
 * duplicates or was not already ascending.
 * Results are 0-based indices.
 */
bool parsePageRange(const std::string& text, int pageCount, std::vector<int>* pagesZeroBased, std::vector<ExportIssue>* issues);

/** Resolves a PageScope against a document. Same ordering/duplicate rules; errors use "scope.*". */
bool resolvePages(const PageScope& scope, int pageCount, const ExportLimits& limits, std::vector<int>* pagesZeroBased,
                  std::vector<ExportIssue>* issues);

}  // namespace pdffix::pexport
