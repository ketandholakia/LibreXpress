// Object-model pass: runs a page through a custom MuPDF device that records every painted
// object (path, text, image, shading) with its ORIGINAL colour space and components, its
// clipped bounds and, for paths, flattened geometry for hit testing.
//
// Memory-safety rules (MuPDF errors are setjmp/longjmp, which skips C++ destructors):
//  * No fz_try block lives in a frame that owns objects with destructors. Every MuPDF call
//    that can throw is inside a small helper whose locals are plain C data.
//  * Device callbacks never let a C++ exception escape into MuPDF's C frames.
//
// If this file fails to compile against your MuPDF version, the most likely culprits are
// the callback signatures in the "device callbacks" section: compare them with
// include/mupdf/fitz/device.h.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "ObjectModel.h"
#include "PdfSeparationEngine.h"

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#endif

namespace pdffix {

#if !PDFFIX_HAVE_MUPDF

bool PdfSeparationEngine::scanObjects(int, PageObjects*, std::string* error) {
    if (error) *error = "The LibreXpress native engine was built without libmupdf.";
    return false;
}

bool captureObjColor(fz_context*, fz_colorspace*, const float*, ObjColor*) { return false; }

#else  // PDFFIX_HAVE_MUPDF

namespace {

constexpr size_t kMaxObjects = 250000;
constexpr int kCurveSteps = 16;

// ---------------------------------------------------------------------------
// Scan state (heap, owned by scanObjects) and the derived device
// ---------------------------------------------------------------------------

struct ScanState {
    PageObjects* out = nullptr;
    std::vector<fz_rect> clips;      // effective clip after each push
    std::vector<fz_rect> maskAreas;  // areas of soft masks currently being defined
    int maskDepth = 0;               // >0 while a soft mask's own artwork is running
    bool failed = false;

    fz_rect currentClip() const { return clips.empty() ? fz_infinite_rect : clips.back(); }
};

// MuPDF allocates this with fz_calloc (no constructor runs), so it holds only POD.
struct ScanDevice {
    fz_device super;
    ScanState* st;
};

ScanState* stateOf(fz_device* dev) { return reinterpret_cast<ScanDevice*>(dev)->st; }

// ---------------------------------------------------------------------------
// Colour capture (POD staging, then converted to ObjColor outside fz_try)
// ---------------------------------------------------------------------------

struct RawColor {
    bool ok;
    int type;
    int n;
    float comps[FZ_MAX_COLORS];
    char name[96];
    char colorants[FZ_MAX_COLORS][64];
    bool hasCmyk;
    float cmyk[4];
    bool hasRgb;
    float rgb[3];
};

struct RawImageInfo {
    int width, height, bpc, kind, icc, indexed;
    float ppiX, ppiY;
    char name[96];
};

void copyName(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    std::snprintf(dst, cap, "%s", src);
}

/** MuPDF part of colour capture. Only POD locals; safe against longjmp. */
void fetchColor(fz_context* ctx, fz_colorspace* cs, const float* color, fz_color_params cp,
                RawColor* raw) {
    std::memset(raw, 0, sizeof(*raw));
    if (!cs || !color) return;

    int n = 0;
    fz_try(ctx) {
        raw->type = static_cast<int>(fz_colorspace_type(ctx, cs));
        n = fz_colorspace_n(ctx, cs);
        copyName(raw->name, sizeof(raw->name), fz_colorspace_name(ctx, cs));
        if (n > 0 && n <= FZ_MAX_COLORS) {
            raw->n = n;
            for (int i = 0; i < n; ++i) raw->comps[i] = color[i];
            if (raw->type == FZ_COLORSPACE_SEPARATION) {
                for (int i = 0; i < n; ++i) {
                    copyName(raw->colorants[i], sizeof(raw->colorants[i]),
                             fz_colorspace_colorant(ctx, cs, i));
                }
            }
            raw->ok = true;
        }
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        raw->ok = false;
    }
    if (!raw->ok) return;

    // Device equivalents for display. Each conversion is independent: a broken tint
    // transform must not hide the original values.
    fz_try(ctx) {
        float cmyk[4] = {0.f, 0.f, 0.f, 0.f};
        fz_convert_color(ctx, cs, color, fz_device_cmyk(ctx), cmyk, nullptr, cp);
        for (int i = 0; i < 4; ++i) raw->cmyk[i] = cmyk[i];
        raw->hasCmyk = true;
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        raw->hasCmyk = false;
    }
    fz_try(ctx) {
        float rgb[4] = {0.f, 0.f, 0.f, 0.f};
        fz_convert_color(ctx, cs, color, fz_device_rgb(ctx), rgb, nullptr, cp);
        for (int i = 0; i < 3; ++i) raw->rgb[i] = rgb[i];
        raw->hasRgb = true;
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        raw->hasRgb = false;
    }
}

void fetchImageInfo(fz_context* ctx, fz_image* image, fz_matrix ctm, RawImageInfo* raw) {
    std::memset(raw, 0, sizeof(*raw));
    if (!image) return;
    raw->width = image->w;
    raw->height = image->h;
    raw->bpc = image->bpc;
    const float wPt = std::hypot(ctm.a, ctm.b);
    const float hPt = std::hypot(ctm.c, ctm.d);
    if (wPt > 0.f) raw->ppiX = static_cast<float>(image->w) / (wPt / 72.f);
    if (hPt > 0.f) raw->ppiY = static_cast<float>(image->h) / (hPt / 72.f);
    if (!image->colorspace) {
        copyName(raw->name, sizeof(raw->name), "Mask");
        raw->kind = FZ_COLORSPACE_GRAY;
        return;
    }
    fz_try(ctx) {
        raw->kind = static_cast<int>(fz_colorspace_type(ctx, image->colorspace));
        raw->icc = fz_colorspace_is_icc(ctx, image->colorspace);
        copyName(raw->name, sizeof(raw->name), fz_colorspace_name(ctx, image->colorspace));
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        raw->name[0] = '\0';
    }
    raw->indexed = raw->kind == FZ_COLORSPACE_INDEXED;
}

ColorSpaceKind imageKindFromRaw(int type) {
    switch (type) {
        case FZ_COLORSPACE_GRAY: return ColorSpaceKind::Gray;
        case FZ_COLORSPACE_RGB:
        case FZ_COLORSPACE_BGR: return ColorSpaceKind::Rgb;
        case FZ_COLORSPACE_CMYK: return ColorSpaceKind::Cmyk;
        case FZ_COLORSPACE_LAB: return ColorSpaceKind::Lab;
        case FZ_COLORSPACE_INDEXED: return ColorSpaceKind::Indexed;
        default: return ColorSpaceKind::Other;
    }
}

ColorSpaceKind kindFromRaw(const RawColor& raw) {
    switch (raw.type) {
        case FZ_COLORSPACE_GRAY: return ColorSpaceKind::Gray;
        case FZ_COLORSPACE_RGB:
        case FZ_COLORSPACE_BGR: return ColorSpaceKind::Rgb;
        case FZ_COLORSPACE_CMYK: return ColorSpaceKind::Cmyk;
        case FZ_COLORSPACE_LAB: return ColorSpaceKind::Lab;
        case FZ_COLORSPACE_INDEXED: return ColorSpaceKind::Indexed;
        case FZ_COLORSPACE_SEPARATION:
            return raw.n == 1 ? ColorSpaceKind::Separation : ColorSpaceKind::DeviceN;
        default: return ColorSpaceKind::Other;
    }
}

/** Pure C++ conversion; call only from code that is not inside fz_try. */
ObjColor toObjColor(const RawColor& raw) {
    ObjColor c;
    if (!raw.ok) return c;
    c.present = true;
    c.kind = kindFromRaw(raw);
    c.csName = raw.name;
    c.comps.assign(raw.comps, raw.comps + raw.n);
    if (raw.type == FZ_COLORSPACE_SEPARATION) {
        for (int i = 0; i < raw.n; ++i) c.colorants.emplace_back(raw.colorants[i]);
    }
    c.hasCmyk = raw.hasCmyk;
    for (int i = 0; i < 4; ++i) c.cmyk[i] = raw.cmyk[i];
    c.hasRgb = raw.hasRgb;
    c.rgb = RgbF{raw.rgb[0], raw.rgb[1], raw.rgb[2]};
    return c;
}

// ---------------------------------------------------------------------------
// Bounds helpers (MuPDF calls wrapped so nothing throws into a C++ frame)
// ---------------------------------------------------------------------------

bool boundPath(fz_context* ctx, const fz_path* path, const fz_stroke_state* stroke, fz_matrix ctm,
               fz_rect* out) {
    bool ok = false;
    fz_try(ctx) {
        *out = fz_bound_path(ctx, path, stroke, ctm);
        ok = true;
    }
    fz_catch(ctx) { fz_report_error(ctx); }
    return ok;
}

bool boundText(fz_context* ctx, const fz_text* text, const fz_stroke_state* stroke, fz_matrix ctm,
               fz_rect* out) {
    bool ok = false;
    fz_try(ctx) {
        *out = fz_bound_text(ctx, text, stroke, ctm);
        ok = true;
    }
    fz_catch(ctx) { fz_report_error(ctx); }
    return ok;
}

bool boundShade(fz_context* ctx, fz_shade* shade, fz_matrix ctm, fz_rect* out) {
    bool ok = false;
    fz_try(ctx) {
        *out = fz_bound_shade(ctx, shade, ctm);
        ok = true;
    }
    fz_catch(ctx) { fz_report_error(ctx); }
    return ok;
}

float matrixScale(fz_matrix m) { return fz_matrix_expansion(m); }

// ---------------------------------------------------------------------------
// Path flattening
// ---------------------------------------------------------------------------

struct Flattener {
    std::vector<PolyLine>* polys = nullptr;
    fz_matrix ctm = fz_identity;
    bool failed = false;
    PolyLine cur;
    bool has = false;
    size_t pointBudget = 20000;  // keeps pathological paths from eating memory

    void flush() {
        if (has) {
            polys->push_back(std::move(cur));
            cur = PolyLine();
            has = false;
        }
    }
    void add(float x, float y) {
        if (pointBudget == 0) {
            failed = true;
            return;
        }
        --pointBudget;
        const fz_point p = fz_transform_point_xy(x, y, ctm);
        cur.pts.push_back(PointF{p.x, p.y});
        has = true;
    }
};

void walkMove(fz_context*, void* arg, float x, float y) {
    auto* f = static_cast<Flattener*>(arg);
    try {
        f->flush();
        f->add(x, y);
    } catch (...) {
        f->failed = true;
    }
}

void walkLine(fz_context*, void* arg, float x, float y) {
    auto* f = static_cast<Flattener*>(arg);
    try {
        f->add(x, y);
    } catch (...) {
        f->failed = true;
    }
}

void walkCurve(fz_context*, void* arg, float x1, float y1, float x2, float y2, float x3, float y3) {
    auto* f = static_cast<Flattener*>(arg);
    try {
        if (!f->has) {
            f->add(x1, y1);
        }
        const PointF p0 = f->cur.pts.back();  // already in page space
        const fz_point p1 = fz_transform_point_xy(x1, y1, f->ctm);
        const fz_point p2 = fz_transform_point_xy(x2, y2, f->ctm);
        const fz_point p3 = fz_transform_point_xy(x3, y3, f->ctm);
        for (int i = 1; i <= kCurveSteps; ++i) {
            const float t = static_cast<float>(i) / kCurveSteps;
            const float u = 1.f - t;
            const float b0 = u * u * u;
            const float b1 = 3.f * u * u * t;
            const float b2 = 3.f * u * t * t;
            const float b3 = t * t * t;
            if (f->pointBudget == 0) {
                f->failed = true;
                return;
            }
            --f->pointBudget;
            f->cur.pts.push_back(PointF{b0 * p0.x + b1 * p1.x + b2 * p2.x + b3 * p3.x,
                                        b0 * p0.y + b1 * p1.y + b2 * p2.y + b3 * p3.y});
        }
    } catch (...) {
        f->failed = true;
    }
}

void walkClose(fz_context*, void* arg) {
    auto* f = static_cast<Flattener*>(arg);
    try {
        if (f->has) {
            f->cur.closed = true;
            f->flush();
        }
    } catch (...) {
        f->failed = true;
    }
}

/** Runs fz_walk_path under its own fz_try; the Flattener belongs to the caller. */
bool runWalker(fz_context* ctx, const fz_path* path, Flattener* f) {
    fz_path_walker walker;
    std::memset(&walker, 0, sizeof(walker));
    walker.moveto = walkMove;
    walker.lineto = walkLine;
    walker.curveto = walkCurve;
    walker.closepath = walkClose;

    bool ok = false;
    fz_try(ctx) {
        fz_walk_path(ctx, path, &walker, f);
        ok = true;
    }
    fz_catch(ctx) { fz_report_error(ctx); }
    return ok;
}

// ---------------------------------------------------------------------------
// Adding objects
// ---------------------------------------------------------------------------

void commit(ScanState* st, PageObject&& object, fz_rect bounds, bool thin) {
    if (thin) bounds = fz_expand_rect(bounds, 0.1f);  // hairlines have a zero-area box
    const fz_rect b = fz_intersect_rect(bounds, st->currentClip());
    if (fz_is_empty_rect(b)) return;  // completely clipped away

    object.x0 = b.x0;
    object.y0 = b.y0;
    object.x1 = b.x1;
    object.y1 = b.y1;
    object.id = static_cast<int>(st->out->objects.size());
    st->out->objects.push_back(std::move(object));
    if (st->out->objects.size() >= kMaxObjects) {
        st->out->truncated = true;
        st->failed = true;
    }
}

void pushClip(ScanState* st, fz_rect r) {
    try {
        st->clips.push_back(fz_intersect_rect(r, st->currentClip()));
    } catch (...) {
        st->failed = true;
    }
}

bool active(ScanState* st) { return st && !st->failed && st->maskDepth == 0; }

// ---------------------------------------------------------------------------
// Device callbacks
// ---------------------------------------------------------------------------

void cbFillPath(fz_context* ctx, fz_device* dev, const fz_path* path, int evenOdd, fz_matrix ctm,
                fz_colorspace* cs, const float* color, float alpha, fz_color_params cp) {
    ScanState* st = stateOf(dev);
    if (!active(st)) return;

    fz_rect bounds;
    if (!boundPath(ctx, path, nullptr, ctm, &bounds)) return;
    RawColor raw;
    fetchColor(ctx, cs, color, cp, &raw);

    try {
        PageObject o;
        o.kind = ObjKind::Path;
        o.fill = toObjColor(raw);
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        o.evenOdd = evenOdd != 0;

        Flattener f;
        f.polys = &o.polys;
        f.ctm = ctm;
        if (!runWalker(ctx, path, &f) || f.failed) o.polys.clear();  // fall back to bounds
        else f.flush();

        commit(st, std::move(o), bounds, false);
    } catch (...) {
        st->failed = true;
    }
}

void cbStrokePath(fz_context* ctx, fz_device* dev, const fz_path* path,
                  const fz_stroke_state* stroke, fz_matrix ctm, fz_colorspace* cs,
                  const float* color, float alpha, fz_color_params cp) {
    ScanState* st = stateOf(dev);
    if (!active(st)) return;

    fz_rect bounds;
    if (!boundPath(ctx, path, stroke, ctm, &bounds)) return;
    RawColor raw;
    fetchColor(ctx, cs, color, cp, &raw);

    try {
        PageObject o;
        o.kind = ObjKind::Path;
        o.stroke = toObjColor(raw);
        o.strokeWidthPt = stroke ? stroke->linewidth * matrixScale(ctm) : 0.f;
        o.alpha = alpha;
        o.overprint = cp.op != 0;

        Flattener f;
        f.polys = &o.polys;
        f.ctm = ctm;
        if (!runWalker(ctx, path, &f) || f.failed) o.polys.clear();
        else f.flush();

        commit(st, std::move(o), bounds, true);
    } catch (...) {
        st->failed = true;
    }
}

void cbClipPath(fz_context* ctx, fz_device* dev, const fz_path* path, int, fz_matrix ctm,
                fz_rect scissor) {
    ScanState* st = stateOf(dev);
    if (!st) return;
    fz_rect b = fz_infinite_rect;
    if (!boundPath(ctx, path, nullptr, ctm, &b)) b = fz_infinite_rect;
    pushClip(st, fz_intersect_rect(b, scissor));
}

void cbClipStrokePath(fz_context* ctx, fz_device* dev, const fz_path* path,
                      const fz_stroke_state* stroke, fz_matrix ctm, fz_rect scissor) {
    ScanState* st = stateOf(dev);
    if (!st) return;
    fz_rect b = fz_infinite_rect;
    if (!boundPath(ctx, path, stroke, ctm, &b)) b = fz_infinite_rect;
    pushClip(st, fz_intersect_rect(b, scissor));
}

void cbFillText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix ctm,
                fz_colorspace* cs, const float* color, float alpha, fz_color_params cp) {
    ScanState* st = stateOf(dev);
    if (!active(st)) return;

    fz_rect bounds;
    if (!boundText(ctx, text, nullptr, ctm, &bounds)) return;
    RawColor raw;
    fetchColor(ctx, cs, color, cp, &raw);

    try {
        PageObject o;
        o.kind = ObjKind::Text;
        o.fill = toObjColor(raw);
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        for (const fz_text_span* span = text ? text->head : nullptr; span; span = span->next) {
            const float size = fz_matrix_expansion(ctm) * fz_matrix_expansion(span->trm);
            if (size > 0.f && (o.fontSizePt == 0.f || size < o.fontSizePt)) o.fontSizePt = size;
            if (span->font && fz_font_t3_procs(ctx, span->font)) o.type3Font = true;
        }
        commit(st, std::move(o), bounds, false);
    } catch (...) {
        st->failed = true;
    }
}

void cbStrokeText(fz_context* ctx, fz_device* dev, const fz_text* text,
                  const fz_stroke_state* stroke, fz_matrix ctm, fz_colorspace* cs,
                  const float* color, float alpha, fz_color_params cp) {
    ScanState* st = stateOf(dev);
    if (!active(st)) return;

    fz_rect bounds;
    if (!boundText(ctx, text, stroke, ctm, &bounds)) return;
    RawColor raw;
    fetchColor(ctx, cs, color, cp, &raw);

    try {
        PageObject o;
        o.kind = ObjKind::Text;
        o.stroke = toObjColor(raw);
        o.strokeWidthPt = stroke ? stroke->linewidth * matrixScale(ctm) : 0.f;
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        for (const fz_text_span* span = text ? text->head : nullptr; span; span = span->next) {
            const float size = fz_matrix_expansion(ctm) * fz_matrix_expansion(span->trm);
            if (size > 0.f && (o.fontSizePt == 0.f || size < o.fontSizePt)) o.fontSizePt = size;
            if (span->font && fz_font_t3_procs(ctx, span->font)) o.type3Font = true;
        }
        commit(st, std::move(o), bounds, true);
    } catch (...) {
        st->failed = true;
    }
}

void cbClipText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix ctm,
                fz_rect scissor) {
    ScanState* st = stateOf(dev);
    if (!st) return;
    fz_rect b = fz_infinite_rect;
    if (!boundText(ctx, text, nullptr, ctm, &b)) b = fz_infinite_rect;
    pushClip(st, fz_intersect_rect(b, scissor));
}

void cbClipStrokeText(fz_context* ctx, fz_device* dev, const fz_text* text,
                      const fz_stroke_state* stroke, fz_matrix ctm, fz_rect scissor) {
    ScanState* st = stateOf(dev);
    if (!st) return;
    fz_rect b = fz_infinite_rect;
    if (!boundText(ctx, text, stroke, ctm, &b)) b = fz_infinite_rect;
    pushClip(st, fz_intersect_rect(b, scissor));
}

void cbFillShade(fz_context* ctx, fz_device* dev, fz_shade* shade, fz_matrix ctm, float alpha,
                 fz_color_params cp) {
    ScanState* st = stateOf(dev);
    if (!active(st)) return;

    fz_rect bounds;
    if (!boundShade(ctx, shade, ctm, &bounds)) return;
    try {
        PageObject o;
        o.kind = ObjKind::Shading;
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        commit(st, std::move(o), bounds, false);
    } catch (...) {
        st->failed = true;
    }
}

void fillImageInfo(fz_context* ctx, fz_image* img, fz_matrix ctm, PageObject* o) {
    RawImageInfo raw;
    fetchImageInfo(ctx, img, ctm, &raw);
    o->imageWidthPx = raw.width;
    o->imageHeightPx = raw.height;
    o->imageBitsPerComponent = raw.bpc;
    o->imagePpiX = raw.ppiX;
    o->imagePpiY = raw.ppiY;
    o->imageColorspace = raw.name;
    o->imageColorSpaceKind = imageKindFromRaw(raw.kind);
    o->imageIccBased = raw.icc != 0;
    o->imageIndexed = raw.indexed != 0;
}

void cbFillImage(fz_context* ctx, fz_device* dev, fz_image* img, fz_matrix ctm, float alpha,
                 fz_color_params cp) {
    ScanState* st = stateOf(dev);
    if (!active(st)) return;
    const fz_rect bounds = fz_transform_rect(fz_unit_rect, ctm);
    try {
        PageObject o;
        o.kind = ObjKind::Image;
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        fillImageInfo(ctx, img, ctm, &o);
        commit(st, std::move(o), bounds, false);
    } catch (...) {
        st->failed = true;
    }
}

void cbFillImageMask(fz_context* ctx, fz_device* dev, fz_image* img, fz_matrix ctm,
                     fz_colorspace* cs, const float* color, float alpha, fz_color_params cp) {
    ScanState* st = stateOf(dev);
    if (!active(st)) return;
    const fz_rect bounds = fz_transform_rect(fz_unit_rect, ctm);
    RawColor raw;
    fetchColor(ctx, cs, color, cp, &raw);
    try {
        PageObject o;
        o.kind = ObjKind::ImageMask;
        o.fill = toObjColor(raw);
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        fillImageInfo(ctx, img, ctm, &o);
        commit(st, std::move(o), bounds, false);
    } catch (...) {
        st->failed = true;
    }
}

void cbClipImageMask(fz_context*, fz_device* dev, fz_image*, fz_matrix ctm, fz_rect scissor) {
    ScanState* st = stateOf(dev);
    if (!st) return;
    pushClip(st, fz_intersect_rect(fz_transform_rect(fz_unit_rect, ctm), scissor));
}

void cbPopClip(fz_context*, fz_device* dev) {
    ScanState* st = stateOf(dev);
    if (st && !st->clips.empty()) st->clips.pop_back();
}

// A soft mask is defined by artwork run between begin_mask and end_mask. That artwork is
// not page content, so it is skipped; afterwards the mask acts as a clip until pop_clip.
void cbBeginMask(fz_context*, fz_device* dev, fz_rect area, int, fz_colorspace*, const float*,
                 fz_color_params) {
    ScanState* st = stateOf(dev);
    if (!st) return;
    try {
        st->maskAreas.push_back(area);
    } catch (...) {
        st->failed = true;
    }
    ++st->maskDepth;
}

void cbEndMask(fz_context*, fz_device* dev, fz_function*) {
    ScanState* st = stateOf(dev);
    if (!st) return;
    if (st->maskDepth > 0) --st->maskDepth;
    fz_rect area = fz_infinite_rect;
    if (!st->maskAreas.empty()) {
        area = st->maskAreas.back();
        st->maskAreas.pop_back();
    }
    pushClip(st, area);
}

// ---------------------------------------------------------------------------
// The MuPDF part of the scan. POD locals only (see file header).
// ---------------------------------------------------------------------------

bool runScan(fz_context* ctx, fz_document* doc, int pageIndex, ScanState* st, float* widthPt,
             float* heightPt, char* err, size_t errCap) {
    fz_page* page = nullptr;
    fz_device* dev = nullptr;
    bool ok = false;
    fz_var(page);
    fz_var(dev);

    fz_try(ctx) {
        page = fz_load_page(ctx, doc, pageIndex);
        const fz_rect bounds = fz_bound_page(ctx, page);
        *widthPt = bounds.x1 - bounds.x0;
        *heightPt = bounds.y1 - bounds.y0;
        if (*widthPt <= 1.f || *heightPt <= 1.f) {
            fz_throw(ctx, FZ_ERROR_GENERIC, "Page has degenerate dimensions.");
        }

        ScanDevice* sd = fz_new_derived_device(ctx, ScanDevice);
        dev = &sd->super;
        sd->st = st;

        dev->fill_path = cbFillPath;
        dev->stroke_path = cbStrokePath;
        dev->clip_path = cbClipPath;
        dev->clip_stroke_path = cbClipStrokePath;
        dev->fill_text = cbFillText;
        dev->stroke_text = cbStrokeText;
        dev->clip_text = cbClipText;
        dev->clip_stroke_text = cbClipStrokeText;
        dev->fill_shade = cbFillShade;
        dev->fill_image = cbFillImage;
        dev->fill_image_mask = cbFillImageMask;
        dev->clip_image_mask = cbClipImageMask;
        dev->pop_clip = cbPopClip;
        dev->begin_mask = cbBeginMask;
        dev->end_mask = cbEndMask;

        // Same page-space convention as extractPage(): origin at the crop box's top-left,
        // 1 unit = 1 point (so results do not depend on the raster width).
        fz_run_page(ctx, page, dev, fz_translate(-bounds.x0, -bounds.y0), nullptr);
        fz_close_device(ctx, dev);
        ok = true;
    }
    fz_always(ctx) {
        fz_drop_device(ctx, dev);
        fz_drop_page(ctx, page);
    }
    fz_catch(ctx) {
        const char* message = fz_caught_message(ctx);
        std::snprintf(err, errCap, "%s", message ? message : "Failed to scan the page.");
    }
    return ok;
}

}  // namespace

bool captureObjColor(fz_context* ctx, fz_colorspace* cs, const float* color, ObjColor* out) {
    if (!ctx || !cs || !color || !out) return false;
    RawColor raw;  // POD; the only fz_try is inside fetchColor()
    fetchColor(ctx, cs, color, fz_default_color_params, &raw);
    if (!raw.ok) return false;
    try {
        *out = toObjColor(raw);
    } catch (...) {
        return false;
    }
    return true;
}

bool PdfSeparationEngine::scanObjects(int pageIndex, PageObjects* out, std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (!out) {
        if (error) *error = "Null output.";
        return false;
    }
    if (!ctx_ || !doc_) {
        if (error) *error = "No document is loaded.";
        return false;
    }

    auto* ctx = static_cast<fz_context*>(ctx_);
    auto* doc = static_cast<fz_document*>(doc_);

    PageObjects result;
    ScanState state;
    state.out = &result;

    float widthPt = 0.f;
    float heightPt = 0.f;
    char err[256] = {0};

    // No fz_try in this frame: runScan() contains it.
    const bool ok = runScan(ctx, doc, pageIndex, &state, &widthPt, &heightPt, err, sizeof(err));
    if (!ok) {
        if (error) *error = err[0] ? err : "Failed to scan the page.";
        return false;
    }

    result.pageIndex = pageIndex;
    result.pageWidthPt = widthPt;
    result.pageHeightPt = heightPt;
    if (state.failed) result.truncated = true;
    *out = std::move(result);
    if (error) error->clear();
    return true;
}

#endif  // PDFFIX_HAVE_MUPDF

}  // namespace pdffix
