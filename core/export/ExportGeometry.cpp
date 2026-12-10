#include "export/ExportGeometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pdffix::pexport {
namespace {
void err(std::vector<ExportIssue>* v, const char* code, const std::string& msg) {
    if (v) v->push_back({IssueSeverity::Error, code, msg});
}
void warn(std::vector<ExportIssue>* v, const char* code, const std::string& msg) {
    if (v) v->push_back({IssueSeverity::Warning, code, msg});
}
bool inside(const Rect& inner, const Rect& outer) {
    const double eps = 1e-6;
    return inner.x0 >= outer.x0 - eps && inner.y0 >= outer.y0 - eps && inner.x1 <= outer.x1 + eps && inner.y1 <= outer.y1 + eps;
}
Rect intersect(const Rect& a, const Rect& b) {
    return {std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}
}  // namespace

bool checkedAdd(std::uint64_t a, std::uint64_t b, std::uint64_t* out) {
    if (a > std::numeric_limits<std::uint64_t>::max() - b) return false;
    *out = a + b;
    return true;
}
bool checkedMul(std::uint64_t a, std::uint64_t b, std::uint64_t* out) {
    if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a) return false;
    *out = a * b;
    return true;
}

bool normalizeRotation(int rotate, int* out) {
    if (rotate % 90 != 0) return false;
    int r = ((rotate % 360) + 360) % 360;
    *out = r;
    return true;
}

bool normalizeRect(Rect* r) {
    if (!std::isfinite(r->x0) || !std::isfinite(r->y0) || !std::isfinite(r->x1) || !std::isfinite(r->y1)) return false;
    if (r->x0 > r->x1) std::swap(r->x0, r->x1);
    if (r->y0 > r->y1) std::swap(r->y0, r->y1);
    return r->width() > 0 && r->height() > 0;
}

bool selectPageBox(const PageBoxData& page, PageBoxKind kind, EffectivePageBox* out, std::vector<ExportIssue>* issues) {
    *out = EffectivePageBox{};
    out->requested = kind;

    Rect media = page.media;
    if (!normalizeRect(&media)) {
        err(issues, "geometry.media_invalid", "The page MediaBox is missing, non-finite or has no area.");
        return false;
    }
    int rot = 0;
    if (!normalizeRotation(page.rotate, &rot)) {
        err(issues, "geometry.rotate_invalid", "/Rotate " + std::to_string(page.rotate) + " is not a multiple of 90.");
        return false;
    }
    if (!std::isfinite(page.userUnit) || page.userUnit <= 0 || page.userUnit > 1.0e6) {
        err(issues, "geometry.userunit_invalid", "/UserUnit must be a positive finite number.");
        return false;
    }

    // Effective CropBox (PDF: defaults to MediaBox; the visible region is Crop intersected with Media).
    Rect crop = media;
    bool clipped = false;
    if (page.hasCrop) {
        Rect c = page.crop;
        if (!normalizeRect(&c)) {
            err(issues, "geometry.crop_invalid", "The page CropBox is non-finite or has no area.");
            return false;
        }
        Rect ic = intersect(c, media);
        if (ic.width() <= 0 || ic.height() <= 0) {
            err(issues, "geometry.crop_outside_media", "The CropBox does not overlap the MediaBox.");
            return false;
        }
        clipped = !inside(c, media);
        crop = ic;
    }

    Rect sel = crop;
    PageBoxKind actual = kind;
    bool fell = false;
    auto pick = [&](bool has, const Rect& r, const char* name) -> bool {
        if (!has) {
            fell = true;
            actual = PageBoxKind::Crop;
            sel = crop;
            return true;
        }
        Rect n = r;
        if (!normalizeRect(&n)) {
            err(issues, "geometry.box_invalid", std::string("The page ") + name + " is non-finite or has no area.");
            return false;
        }
        sel = n;
        return true;
    };
    switch (kind) {
        case PageBoxKind::Media: sel = media; break;
        case PageBoxKind::Crop:
            sel = crop;
            if (!page.hasCrop) {
                // CropBox absent: defined to equal MediaBox. Not a fallback to another box kind, but worth reporting.
                warn(issues, "geometry.crop_absent", "The page has no CropBox; the MediaBox is used.");
                actual = PageBoxKind::Media;
                fell = true;
            }
            break;
        case PageBoxKind::Trim: if (!pick(page.hasTrim, page.trim, "TrimBox")) return false; break;
        case PageBoxKind::Bleed: if (!pick(page.hasBleed, page.bleed, "BleedBox")) return false; break;
        case PageBoxKind::Art: if (!pick(page.hasArt, page.art, "ArtBox")) return false; break;
    }
    if (fell && kind != PageBoxKind::Crop)
        warn(issues, "geometry.box_fallback",
             std::string("The page has no ") + toString(kind) + "; the CropBox is used instead.");

    if (!inside(sel, media)) {
        err(issues, "geometry.box_outside_media",
            std::string("The selected ") + toString(kind) + " extends beyond the MediaBox, which is not supported.");
        return false;
    }

    out->actual = actual;
    out->fellBack = fell;
    out->rect = sel;
    out->rotation = rot;
    out->userUnit = page.userUnit;
    out->cropWasClippedToMedia = clipped;
    out->requiresAdjustedCropBox = !inside(sel, crop);

    // Rotation and UserUnit applied exactly once, here.
    double w = sel.width(), h = sel.height();
    if (rot == 90 || rot == 270) std::swap(w, h);
    out->widthPt = w * page.userUnit;
    out->heightPt = h * page.userUnit;
    out->widthMm = out->widthPt * kMmPerPoint;
    out->heightMm = out->heightPt * kMmPerPoint;
    return true;
}

bool computeRasterSize(double widthPt, double heightPt, double dpi, const ExportLimits& limits, RasterSize* out,
                       std::vector<ExportIssue>* issues) {
    *out = RasterSize{};
    if (!std::isfinite(widthPt) || !std::isfinite(heightPt) || !(widthPt > 0) || !(heightPt > 0) || !std::isfinite(dpi) || !(dpi > 0)) {
        err(issues, "geometry.raster_input", "Page size and DPI must be positive finite numbers.");
        return false;
    }
    const double scale = dpi / 72.0;
    const double wd = std::ceil(widthPt * scale - 1e-6);
    const double hd = std::ceil(heightPt * scale - 1e-6);
    // Reject before converting: a double above 2^53 or beyond the uint32 TIFF limit must not wrap or allocate.
    if (!(wd >= 1) || !(hd >= 1) || wd > 4294967295.0 || hd > 4294967295.0) {
        err(issues, "geometry.raster_overflow", "The raster size exceeds the TIFF 32-bit dimension limit.");
        return false;
    }
    const std::uint64_t w = static_cast<std::uint64_t>(wd), h = static_cast<std::uint64_t>(hd);
    if (w > limits.maxPixelsPerSide || h > limits.maxPixelsPerSide) {
        err(issues, "geometry.raster_side",
            "The raster would be " + std::to_string(w) + " x " + std::to_string(h) + " px; the per-side limit is " +
                std::to_string(limits.maxPixelsPerSide) + ".");
        return false;
    }
    std::uint64_t px = 0;
    if (!checkedMul(w, h, &px) || px > limits.maxPixelsPerPage) {
        err(issues, "geometry.raster_pixels", "The raster has too many pixels for one page.");
        return false;
    }
    out->widthPx = static_cast<std::uint32_t>(w);
    out->heightPx = static_cast<std::uint32_t>(h);
    out->dpi = dpi;
    return true;
}

// ---- page ranges -------------------------------------------------------------------------------------------------
namespace {
bool parseNumber(const std::string& t, size_t* pos, long* out) {
    size_t i = *pos;
    long v = 0;
    int digits = 0;
    while (i < t.size() && t[i] >= '0' && t[i] <= '9') {
        v = v * 10 + (t[i] - '0');
        if (++digits > 9) return false;
        ++i;
    }
    if (digits == 0) return false;
    *pos = i;
    *out = v;
    return true;
}
void skipWs(const std::string& t, size_t* p) {
    while (*p < t.size() && (t[*p] == ' ' || t[*p] == '\t')) ++*p;
}
}  // namespace

bool parsePageRange(const std::string& text, int pageCount, std::vector<int>* pages, std::vector<ExportIssue>* issues) {
    pages->clear();
    if (pageCount <= 0) {
        err(issues, "scope.no_pages", "The document has no pages.");
        return false;
    }
    std::vector<int> raw;  // in written order, 0-based
    size_t p = 0;
    bool first = true;
    while (true) {
        skipWs(text, &p);
        if (p >= text.size() && first) {
            err(issues, "scope.range_empty", "The page range is empty.");
            return false;
        }
        long a = 0, b = 0;
        if (!parseNumber(text, &p, &a)) {
            err(issues, "scope.range_syntax", "Invalid page range near position " + std::to_string(p + 1) + ".");
            return false;
        }
        b = a;
        skipWs(text, &p);
        if (p < text.size() && text[p] == '-') {
            ++p;
            skipWs(text, &p);
            if (p >= text.size() || text[p] == ',') {
                b = pageCount;  // open-ended
                if (a > pageCount) {
                    err(issues, "scope.range_out_of_bounds", "Page " + std::to_string(a) + " is beyond the last page (" + std::to_string(pageCount) + ").");
                    return false;
                }
            } else if (!parseNumber(text, &p, &b)) {
                err(issues, "scope.range_syntax", "Invalid page range near position " + std::to_string(p + 1) + ".");
                return false;
            }
        }
        if (a < 1 || b < 1) {
            err(issues, "scope.range_out_of_bounds", "Pages are numbered from 1.");
            return false;
        }
        if (b < a) {
            err(issues, "scope.range_reversed", "Range " + std::to_string(a) + "-" + std::to_string(b) + " runs backwards.");
            return false;
        }
        if (b > pageCount) {
            err(issues, "scope.range_out_of_bounds", "Page " + std::to_string(b) + " is beyond the last page (" + std::to_string(pageCount) + ").");
            return false;
        }
        for (long q = a; q <= b; ++q) raw.push_back(static_cast<int>(q - 1));
        skipWs(text, &p);
        first = false;
        if (p >= text.size()) break;
        if (text[p] != ',') {
            err(issues, "scope.range_syntax", "Unexpected character '" + std::string(1, text[p]) + "' in the page range.");
            return false;
        }
        ++p;
        skipWs(text, &p);
        if (p >= text.size()) {
            err(issues, "scope.range_syntax", "The page range ends with a comma.");
            return false;
        }
    }
    std::vector<int> sorted = raw;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    if (sorted != raw) warn(issues, "scope.range_normalized", "The page range had duplicates or was not ascending; pages are exported once, in document order.");
    *pages = std::move(sorted);
    return true;
}

bool resolvePages(const PageScope& scope, int pageCount, const ExportLimits& limits, std::vector<int>* pages,
                  std::vector<ExportIssue>* issues) {
    pages->clear();
    if (pageCount <= 0) {
        err(issues, "scope.no_pages", "The document has no pages.");
        return false;
    }
    switch (scope.kind) {
        case PageScopeKind::AllPages:
            for (int i = 0; i < pageCount; ++i) pages->push_back(i);
            break;
        case PageScopeKind::CurrentPage:
        case PageScopeKind::SinglePage: {
            int idx = scope.kind == PageScopeKind::CurrentPage ? scope.currentPageIndex : scope.singlePageIndex;
            if (idx < 0 || idx >= pageCount) {
                err(issues, "scope.page_out_of_range", "Page " + std::to_string(idx + 1) + " does not exist (document has " + std::to_string(pageCount) + " pages).");
                return false;
            }
            pages->push_back(idx);
            break;
        }
        case PageScopeKind::CustomRange:
            if (!parsePageRange(scope.rangeText, pageCount, pages, issues)) return false;
            break;
    }
    if (static_cast<int>(pages->size()) > limits.maxPages) {
        err(issues, "scope.too_many_pages", "More than " + std::to_string(limits.maxPages) + " pages selected.");
        pages->clear();
        return false;
    }
    return true;
}

}  // namespace pdffix::pexport
