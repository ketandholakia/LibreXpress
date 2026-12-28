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
#include <memory>
#include <mutex>
#include <map>

#include "ImageGeometry.h"
#include "ImageIdentityAdapter.h"
#include "ImageInspection.h"
#include "ImageMetadataReader.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#endif

namespace pdffix {

#if !PDFFIX_HAVE_MUPDF

bool PdfSeparationEngine::scanObjects(int, PageObjects*, std::string* error) {
    if (error) *error = "The LibreXpress native engine was built without libmupdf.";
    return false;
}

bool PdfSeparationEngine::describeImageObject(int, ImageResource*, std::string* error) {
    if (error) *error = "The LibreXpress native engine was built without libmupdf.";
    return false;
}

bool PdfSeparationEngine::scanObjects(int, const ScanOptions&, PageObjects*, PageImageScan*, std::string* error) {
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

struct ImageScanState;  // Phase 7.2 observation bookkeeping (null for ImageDetail::None)

struct ScanState {
    PageObjects* out = nullptr;
    std::vector<fz_rect> clips;      // effective clip after each push
    std::vector<fz_rect> maskAreas;  // areas of soft masks currently being defined
    int maskDepth = 0;               // >0 while a soft mask's own artwork is running
    bool failed = false;
    ImageScanState* img = nullptr;   // only for ImageDetail::Geometry / Identity
    fz_context* colorContext = nullptr;
    // Own retained references for the duration of this scan: prevents pointer
    // reuse from aliasing different definitions. Export only immutable copies.
    std::map<fz_colorspace*, std::shared_ptr<const ObservedColorSpace>> colorSpaces;
    ~ScanState() {
        for (const auto& item : colorSpaces) fz_drop_colorspace(colorContext, item.first);
    }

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
    bool device, icc;
    const char* exactName;
    const char* exactColorants[FZ_MAX_COLORS]; // borrowed only until immediate copy
};

struct RawImageInfo {
    int width, height, bpc, kind, icc, indexed;
    int comps, imagemask, interpolate;  // Phase 7.3: painted-image facts for inline resources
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
        raw->device = fz_colorspace_is_device(ctx, cs) != 0;
        raw->icc = fz_colorspace_is_icc(ctx, cs) != 0;
        n = fz_colorspace_n(ctx, cs);
        raw->exactName = fz_colorspace_name(ctx, cs);
        copyName(raw->name, sizeof(raw->name), fz_colorspace_name(ctx, cs));
        if (n > 0 && n <= FZ_MAX_COLORS) {
            raw->n = n;
            for (int i = 0; i < n; ++i) {
                raw->comps[i] = color[i];
                raw->exactColorants[i] = fz_colorspace_colorant(ctx, cs, i);
            }
            if (raw->type == FZ_COLORSPACE_SEPARATION) {
                for (int i = 0; i < n; ++i) {
                    raw->exactColorants[i] = fz_colorspace_colorant(ctx, cs, i);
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
    raw->comps = image->imagemask ? 1 : image->n;
    raw->imagemask = image->imagemask ? 1 : 0;
    raw->interpolate = image->interpolate ? 1 : 0;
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
ObjColor toObjColor(const RawColor& raw, ScanState* st = nullptr,
                    fz_context* ctx = nullptr, fz_colorspace* cs = nullptr) {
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
    if (st && cs) {
        auto found = st->colorSpaces.find(cs);
        if (found == st->colorSpaces.end()) {
            auto metadata = std::make_shared<ObservedColorSpace>();
            metadata->identity = st->colorSpaces.size() + 1;
            metadata->componentCount = raw.n;
            metadata->description = raw.exactName ? raw.exactName : "";
            metadata->complete = raw.ok;
            if (raw.type == FZ_COLORSPACE_SEPARATION) {
                metadata->classification =
                    metadata->description.compare(0, 8, "DeviceN(") == 0 || raw.n > 1
                        ? ObservedSpaceClass::DeviceN : ObservedSpaceClass::Separation;
                for (int i = 0; i < raw.n; ++i)
                    metadata->names.emplace_back(raw.exactColorants[i] ? raw.exactColorants[i] : "");
            } else if (raw.device && raw.type == FZ_COLORSPACE_CMYK)
                metadata->classification = ObservedSpaceClass::DeviceCMYK;
            else if (raw.device && raw.type == FZ_COLORSPACE_RGB)
                metadata->classification = ObservedSpaceClass::DeviceRGB;
            else if (raw.device && raw.type == FZ_COLORSPACE_GRAY)
                metadata->classification = ObservedSpaceClass::DeviceGray;
            else if (raw.type == FZ_COLORSPACE_LAB)
                metadata->classification = ObservedSpaceClass::Lab;
            else if (raw.type == FZ_COLORSPACE_INDEXED)
                metadata->classification = ObservedSpaceClass::Indexed;
            else if (raw.icc)
                metadata->classification = ObservedSpaceClass::ICCBased;
            else metadata->classification = ObservedSpaceClass::Unsupported;
            if (raw.type != FZ_COLORSPACE_SEPARATION)
                for (int i = 0; i < raw.n; ++i)
                    metadata->names.emplace_back(raw.exactColorants[i] ? raw.exactColorants[i] : "");
            found = st->colorSpaces.emplace(cs, metadata).first;
            // keep/drop are nonthrowing refcount operations in audited 1.28.7.
            fz_keep_colorspace(ctx, cs);
        }
        c.observedSpace = found->second;
    }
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

void computeStrokeWidthBounds(const fz_stroke_state* stroke, fz_matrix ctm,
                              float* minPt, float* maxPt, bool* known, bool* hairline) {
    *minPt = 0.f;
    *maxPt = 0.f;
    *known = false;
    *hairline = false;
    if (!stroke) return;
    if (!std::isfinite(stroke->linewidth) || stroke->linewidth < 0.f ||
        !std::isfinite(ctm.a) || !std::isfinite(ctm.b) ||
        !std::isfinite(ctm.c) || !std::isfinite(ctm.d)) {
        return;
    }
    if (stroke->linewidth == 0.f) {
        *known = true;
        *hairline = true;
        return;
    }
    const double a = ctm.a, b = ctm.b, c = ctm.c, d = ctm.d;
    const double col0 = a * a + c * c;
    const double col1 = b * b + d * d;
    const double dot = a * b + c * d;
    const double trace = col0 + col1;
    const double diff = col0 - col1;
    const double disc = std::sqrt(std::max(0.0, diff * diff + 4.0 * dot * dot));
    const double sMin = std::sqrt(std::max(0.0, 0.5 * (trace - disc)));
    const double sMax = std::sqrt(std::max(0.0, 0.5 * (trace + disc)));
    if (!std::isfinite(sMin) || !std::isfinite(sMax)) return;
    *minPt = static_cast<float>(static_cast<double>(stroke->linewidth) * sMin);
    *maxPt = static_cast<float>(static_cast<double>(stroke->linewidth) * sMax);
    *known = std::isfinite(*minPt) && std::isfinite(*maxPt);
}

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
    if (f->failed) return;
    try {
        f->flush();
        f->add(x, y);
    } catch (...) {
        f->failed = true;
    }
}

void walkLine(fz_context*, void* arg, float x, float y) {
    auto* f = static_cast<Flattener*>(arg);
    if (f->failed) return;
    try {
        f->add(x, y);
    } catch (...) {
        f->failed = true;
    }
}

void walkCurve(fz_context*, void* arg, float x1, float y1, float x2, float y2, float x3, float y3) {
    auto* f = static_cast<Flattener*>(arg);
    if (f->failed) return;
    try {
        if (!f->has) {
            f->add(x1, y1);
        }
        if (f->failed || f->cur.pts.empty()) return;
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
    if (f->failed) return;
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

void commit(ScanState* st, PageObject&& object, fz_rect bounds, bool thin, bool inTile) {
    if (thin) bounds = fz_expand_rect(bounds, 0.1f);  // hairlines have a zero-area box
    const fz_rect b = fz_intersect_rect(bounds, st->currentClip());
    if (fz_is_empty_rect(b)) {
        // Clipped away, unless this is pattern-space tile artwork (see PageObjects::patternArtwork).
        if (inTile && !fz_is_empty_rect(bounds)) {
            if (st->out->patternArtwork.size() >= kMaxObjects) {
                st->out->truncated = true;
                return;
            }
            object.id = -1;
            object.polys.clear();
            st->out->patternArtwork.push_back(std::move(object));
        }
        return;
    }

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
bool deviceInTile(const fz_device* dev);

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
        o.inPatternTile = deviceInTile(dev);
        o.fill = toObjColor(raw, st, ctx, cs);
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        o.fillOverprintKnown = true;
        o.fillOverprint = cp.op != 0;
        o.opmKnown = cp.opm <= 1;
        o.opm = cp.opm;
        o.evenOdd = evenOdd != 0;

        Flattener f;
        f.polys = &o.polys;
        f.ctm = ctm;
        if (!runWalker(ctx, path, &f) || f.failed) o.polys.clear();  // fall back to bounds
        else f.flush();

        commit(st, std::move(o), bounds, false, deviceInTile(dev));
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
        o.inPatternTile = deviceInTile(dev);
        o.stroke = toObjColor(raw, st, ctx, cs);
        computeStrokeWidthBounds(stroke, ctm, &o.strokeWidthPt, &o.strokeWidthMaxPt,
                                 &o.strokeWidthKnown, &o.isHairlineOperator);
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        o.strokeOverprintKnown = true;
        o.strokeOverprint = cp.op != 0;
        o.opmKnown = cp.opm <= 1;
        o.opm = cp.opm;

        Flattener f;
        f.polys = &o.polys;
        f.ctm = ctm;
        if (!runWalker(ctx, path, &f) || f.failed) o.polys.clear();
        else f.flush();

        commit(st, std::move(o), bounds, true, deviceInTile(dev));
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
        o.inPatternTile = deviceInTile(dev);
        o.fill = toObjColor(raw, st, ctx, cs);
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        o.fillOverprintKnown = true;
        o.fillOverprint = cp.op != 0;
        o.opmKnown = cp.opm <= 1;
        o.opm = cp.opm;
        for (const fz_text_span* span = text ? text->head : nullptr; span; span = span->next) {
            const float size = fz_matrix_expansion(ctm) * fz_matrix_expansion(span->trm);
            if (size > 0.f && (o.fontSizePt == 0.f || size < o.fontSizePt)) o.fontSizePt = size;
            if (span->font && fz_font_t3_procs(ctx, span->font)) o.type3Font = true;
        }
        commit(st, std::move(o), bounds, false, deviceInTile(dev));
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
        o.inPatternTile = deviceInTile(dev);
        o.stroke = toObjColor(raw, st, ctx, cs);
        computeStrokeWidthBounds(stroke, ctm, &o.strokeWidthPt, &o.strokeWidthMaxPt,
                                 &o.strokeWidthKnown, &o.isHairlineOperator);
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        o.strokeOverprintKnown = true;
        o.strokeOverprint = cp.op != 0;
        o.opmKnown = cp.opm <= 1;
        o.opm = cp.opm;
        for (const fz_text_span* span = text ? text->head : nullptr; span; span = span->next) {
            const float size = fz_matrix_expansion(ctm) * fz_matrix_expansion(span->trm);
            if (size > 0.f && (o.fontSizePt == 0.f || size < o.fontSizePt)) o.fontSizePt = size;
            if (span->font && fz_font_t3_procs(ctx, span->font)) o.type3Font = true;
        }
        commit(st, std::move(o), bounds, true, deviceInTile(dev));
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
    RawColor space;
    const float zero[FZ_MAX_COLORS] = {0.f};
    fetchColor(ctx, shade->colorspace, zero, cp, &space);  // space and colorants only
    try {
        PageObject o;
        o.kind = ObjKind::Shading;
        o.shadingSpaceKind = kindFromRaw(space);
        if (space.type == FZ_COLORSPACE_SEPARATION)
            for (int i = 0; i < space.n; ++i) o.shadingColorants.emplace_back(space.colorants[i]);
        o.alpha = alpha;
        o.overprint = cp.op != 0;
        commit(st, std::move(o), bounds, false, deviceInTile(dev));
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

void observeImage(fz_context* ctx, fz_device* dev, ScanState* st, fz_image* img, fz_matrix ctm, PaintKind kind,
                  bool wasActive, size_t objectsBefore) noexcept;

void cbFillImage(fz_context* ctx, fz_device* dev, fz_image* img, fz_matrix ctm, float alpha,
                 fz_color_params cp) {
    ScanState* st = stateOf(dev);
    const bool wasActive = active(st);
    const size_t before = wasActive ? st->out->objects.size() : 0;
    if (wasActive) {  // unchanged object recording
        const fz_rect bounds = fz_transform_rect(fz_unit_rect, ctm);
        try {
            PageObject o;
            o.kind = ObjKind::Image;
            o.alpha = alpha;
            o.overprint = cp.op != 0;
            o.opmKnown = cp.opm <= 1;
            o.opm = cp.opm;
            fillImageInfo(ctx, img, ctm, &o);
            commit(st, std::move(o), bounds, false, deviceInTile(dev));
        } catch (...) {
            st->failed = true;
        }
    }
    if (st && st->img) observeImage(ctx, dev, st, img, ctm, PaintKind::FillImage, wasActive, before);
}

void cbFillImageMask(fz_context* ctx, fz_device* dev, fz_image* img, fz_matrix ctm,
                     fz_colorspace* cs, const float* color, float alpha, fz_color_params cp) {
    ScanState* st = stateOf(dev);
    const bool wasActive = active(st);
    const size_t before = wasActive ? st->out->objects.size() : 0;
    if (wasActive) {  // unchanged object recording
        const fz_rect bounds = fz_transform_rect(fz_unit_rect, ctm);
        RawColor raw;
        fetchColor(ctx, cs, color, cp, &raw);
        try {
            PageObject o;
            o.kind = ObjKind::ImageMask;
            o.fill = toObjColor(raw, st, ctx, cs);
            o.alpha = alpha;
            o.overprint = cp.op != 0;
            o.fillOverprintKnown = true;
            o.fillOverprint = cp.op != 0;
            o.opmKnown = cp.opm <= 1;
            o.opm = cp.opm;
            fillImageInfo(ctx, img, ctm, &o);
            commit(st, std::move(o), bounds, false, deviceInTile(dev));
        } catch (...) {
            st->failed = true;
        }
    }
    if (st && st->img) observeImage(ctx, dev, st, img, ctm, PaintKind::FillImageMask, wasActive, before);
}

void cbClipImageMask(fz_context* ctx, fz_device* dev, fz_image* img, fz_matrix ctm, fz_rect scissor) {
    ScanState* st = stateOf(dev);
    if (!st) return;
    if (st->img) observeImage(ctx, dev, st, img, ctm, PaintKind::ClipImageMask, false, 0);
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
// Image observations (Phase 7.2). Never changes what the scanner records above.
// ---------------------------------------------------------------------------

struct ImageScanState {
    PageImageScan* out = nullptr;
    int pageIndex = 0;
    imgid::AdapterState* adapter = nullptr;  // Identity with a verified adapter
    bool hooked = false;                     // the page actually ran through the hooked processors
    MetaReason noIdentityReason = MetaReason::NotReadYet;  // reason given when there is no attribution
    std::string noIdentityDetail;
    int nextOrdinal = 0;
    bool metadata = false;  // ImageDetail::Metadata
};

/** Inline images keep no dictionary: only what the painted image proves is Known, everything else says why not. */
void fillInlineMetadata(ImageResource* r, const RawImageInfo& raw) {
    const MetaReason gone = MetaReason::InlineDictionaryDiscarded;
    r->generation = Meta<int>::unavailable(MetaReason::NotApplicable, "inline images are not indirect objects");
    r->components = Meta<int>::known(raw.comps);
    r->colorSpaceDetail = Meta<std::string>::unavailable(gone);
    r->filterChainAsWritten = Meta<std::vector<std::string>>::unavailable(gone);
    r->filterParms = Meta<std::vector<std::string>>::unavailable(gone);
    r->encoding = Meta<std::string>::unavailable(gone);
    r->encodedBytes = Meta<long long>::unavailable(gone);
    r->decodeArray = Meta<bool>::unavailable(gone);
    r->decodeValues = Meta<std::vector<double>>::unavailable(gone);
    r->renderingIntent = Meta<std::string>::unavailable(gone);
    r->interpolate = Meta<bool>::known(raw.interpolate != 0);
    r->decodedBytes = imgmeta::decodedImageBytes(raw.width, raw.height, raw.bpc, raw.comps);
    if (raw.imagemask) {
        r->mask = Meta<MaskKind>::known(MaskKind::Stencil);
        r->maskDetail = Meta<std::string>::known("the image itself is an image mask");
    } else {
        // The inline-image syntax has no /Mask or /SMask key at all (PDF 32000-1 8.9.7): the absence is by definition.
        r->mask = Meta<MaskKind>::absent();
        r->maskDetail = Meta<std::string>::known("inline images cannot carry /Mask or /SMask");
    }
    const Meta<int> na = Meta<int>::unavailable(MetaReason::NotApplicable);
    r->maskWidthPx = r->maskHeightPx = r->maskBitsPerComponent = na;
    r->matte = Meta<bool>::unavailable(MetaReason::NotApplicable);
}

/** True while MuPDF is inside a tile container (fz_begin_tile: a pattern drawn as a repeated tile). */
bool deviceInTile(const fz_device* dev) {
    for (int i = 0; i < dev->container_len; ++i)
        if (dev->container[i].type == fz_device_container_stack_is_tile) return true;
    return false;
}

void addResource(ImageScanState* is, const ImageObservation& o, const imgid::Attribution& a, const RawImageInfo& raw,
                 const fz_image* img) {
    if (!o.resourceKey) return;
    for (const ImageResource& r : is->out->resources)
        if (r.key == *o.resourceKey) return;  // first observation describes the resource
    ImageResource r;
    r.key = *o.resourceKey;
    r.origin = o.origin;
    if (o.origin == ImageOrigin::XObject) r.xref = a.xref;
    r.widthPx = Meta<int>::known(raw.width);
    r.heightPx = Meta<int>::known(raw.height);
    r.bitsPerComponent = Meta<int>::known(raw.bpc);
    if (img && img->colorspace) {
        r.colorSpaceName = Meta<std::string>::known(raw.name);
        r.colorSpaceKind = Meta<ColorSpaceKind>::known(imageKindFromRaw(raw.kind));
    } else if (img && img->imagemask) {
        r.colorSpaceName = Meta<std::string>::absent();  // stencil masks have no colour space
        r.colorSpaceKind = Meta<ColorSpaceKind>::absent();
    }
    if (o.origin == ImageOrigin::Inline) {
        r.filterChain = Meta<std::vector<std::string>>::unavailable(MetaReason::InlineDictionaryDiscarded);
        if (is->metadata) fillInlineMetadata(&r, raw);
    }
    // Everything else (filters, encoding, masks, flags, sizes) is Phase 7.3: left Unavailable(NotReadYet).
    is->out->resources.push_back(std::move(r));
}

void observeImage(fz_context* ctx, fz_device* dev, ScanState* st, fz_image* img, fz_matrix ctm, PaintKind kind,
                  bool wasActive, size_t objectsBefore) noexcept {
    ImageScanState* is = st->img;
    imgid::Attribution a;
    if (is->adapter && is->hooked) a = imgid::attribute(is->adapter, img, kind);
    // A clip_image_mask is an observation only when the adapter can tell it is an image mask used as a clip
    // (stencil with a pattern/shading fill); the mask of a masked image is part of that image's paint.
    if (kind == PaintKind::ClipImageMask && (!is->adapter || !is->hooked || a.maskOfOperator)) return;
    RawImageInfo raw;
    fetchImageInfo(ctx, img, ctm, &raw);  // POD, own fz_try
    const bool inTile = deviceInTile(dev);
    const bool emptyPlacement = fz_is_empty_rect(fz_transform_rect(fz_unit_rect, ctm));
    try {
        ImageObservation o;
        o.pageIndex = is->pageIndex;
        o.paintOrdinal = is->nextOrdinal++;
        const bool recorded = kind != PaintKind::ClipImageMask && wasActive && st->out->objects.size() > objectsBefore;
        if (recorded) {
            const PageObject& obj = st->out->objects.back();
            o.disposition = ObservationDisposition::Selectable;
            o.objectId = obj.id;
            o.clippedBounds = BoundsPt{obj.x0, obj.y0, obj.x1, obj.y1};
        } else if (kind == PaintKind::ClipImageMask) {
            o.disposition = ObservationDisposition::StencilClipOnly;
        } else if (st->maskDepth > 0) {
            o.disposition = ObservationDisposition::InsideSoftMask;
        } else if (!wasActive) {
            o.disposition = ObservationDisposition::Unrecorded;  // scan stopped (object limit / internal error)
        } else if (emptyPlacement) {
            o.disposition = ObservationDisposition::Degenerate;
        } else if (inTile || (a.attributed && a.inUnscopedContainer)) {
            o.disposition = ObservationDisposition::InsidePatternTile;
        } else {
            o.disposition = ObservationDisposition::ClippedAway;
        }
        o.placement.paint = kind;
        const double m[6] = {ctm.a, ctm.b, ctm.c, ctm.d, ctm.e, ctm.f};
        o.placement.geometry = computePlacementGeometry(m, raw.width, raw.height);
        if (a.attributed) {
            o.origin = a.origin;
            o.resourceKey = a.key;
            o.identityReason = a.key ? MetaReason::None : a.reason;
            o.formPath = Meta<std::vector<int>>::known(a.formPath);
        } else {
            const MetaReason why = is->adapter && is->hooked ? MetaReason::NoOperatorContext : is->noIdentityReason;
            o.origin = ImageOrigin::Unknown;
            o.identityReason = why;
            o.formPath = Meta<std::vector<int>>::unavailable(why, is->adapter && is->hooked ? std::string() : is->noIdentityDetail);
        }
        addResource(is, o, a, raw, img);
        is->out->observations.push_back(std::move(o));
    } catch (...) {
        is->out->observationsComplete = false;
    }
}

/** Option C for one page: no identity survives an adapter failure. */
void stripIdentity(PageImageScan* p, const std::string& why) {
    for (ImageObservation& o : p->observations) {
        o.resourceKey.reset();
        o.origin = ImageOrigin::Unknown;
        o.identityReason = MetaReason::IdentityDisabled;
        o.formPath = Meta<std::vector<int>>::unavailable(MetaReason::IdentityDisabled, why);
    }
    p->resources.clear();
}

// ---------------------------------------------------------------------------
// The MuPDF part of the scan. POD locals only (see file header).
// ---------------------------------------------------------------------------

bool resolvesToDeviceCmyk(fz_context* ctx, pdf_obj* value) {
    value = pdf_resolve_indirect(ctx, value);
    return pdf_name_eq(ctx, value, PDF_NAME(DeviceCMYK));
}

bool iccBasedCmykFallback(fz_context* ctx, pdf_obj* space) {
    space = pdf_resolve_indirect(ctx, space);
    if (!pdf_is_array(ctx, space) ||
        !pdf_name_eq(ctx, pdf_array_get(ctx, space, 0), PDF_NAME(ICCBased))) return false;
    pdf_obj* profile = pdf_resolve_indirect(ctx, pdf_array_get(ctx, space, 1));
    if (!pdf_is_dict(ctx, profile) || pdf_dict_get_int(ctx, profile, PDF_NAME(N)) != 4) return false;
    bool fallback = false;
    fz_try(ctx) {
        fz_colorspace* loaded = pdf_load_colorspace(ctx, space);
        fallback = fz_colorspace_is_device(ctx, loaded) &&
                   fz_colorspace_type(ctx, loaded) == FZ_COLORSPACE_CMYK;
        fz_drop_colorspace(ctx, loaded);
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        fallback = true;
    }
    return fallback;
}

// A 4-component ICCBased space whose profile really loads. As DefaultCMYK it only says which
// profile DeviceCMYK operands are in: rewritten operands keep that meaning.
bool isIccCmyk(fz_context* ctx, pdf_obj* space) {
    space = pdf_resolve_indirect(ctx, space);
    if (!pdf_is_array(ctx, space) ||
        !pdf_name_eq(ctx, pdf_array_get(ctx, space, 0), PDF_NAME(ICCBased))) return false;
    pdf_obj* profile = pdf_resolve_indirect(ctx, pdf_array_get(ctx, space, 1));
    return pdf_is_dict(ctx, profile) && pdf_dict_get_int(ctx, profile, PDF_NAME(N)) == 4 &&
           !iccBasedCmykFallback(ctx, space);
}

// True when the resources (or a form's) also paint with an ICCBased CMYK space of their own.
bool hasNamedIccCmyk(fz_context* ctx, pdf_obj* resources, int depth, int* budget) {
    if (!pdf_is_dict(ctx, resources)) return false;
    if (depth > 16 || --*budget < 0) return true;
    pdf_obj* spaces = pdf_dict_get(ctx, resources, PDF_NAME(ColorSpace));
    for (int i = 0; i < pdf_dict_len(ctx, spaces); ++i) {
        if (!pdf_name_eq(ctx, pdf_dict_get_key(ctx, spaces, i), PDF_NAME(DefaultCMYK)) &&
            isIccCmyk(ctx, pdf_dict_get_val(ctx, spaces, i))) return true;
    }
    pdf_obj* objects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
    for (int i = 0; i < pdf_dict_len(ctx, objects); ++i) {
        pdf_obj* form = pdf_resolve_indirect(ctx, pdf_dict_get_val(ctx, objects, i));
        if (!pdf_name_eq(ctx, pdf_dict_get(ctx, form, PDF_NAME(Subtype)), PDF_NAME(Form))) continue;
        if (hasNamedIccCmyk(ctx, pdf_dict_get(ctx, form, PDF_NAME(Resources)), depth + 1, budget))
            return true;
    }
    return false;
}

// Only contexts that can substitute a different interpretation for an
// observed DeviceCMYK callback restrict colour replacement. Unrelated
// resources (extra colour spaces, Type 3 fonts, soft-mask states, forms,
// annotation appearances) are left to object-level admission and apply-time
// verification.
const char* checkCmykResourceAmbiguity(fz_context* ctx, pdf_obj* resources, int depth, int* budget) {
    if (!pdf_is_dict(ctx, resources)) return nullptr;
    if (depth > 16 || --*budget < 0) {
        return "The page resource graph is too deep to qualify colour replacement safely.";
    }
    pdf_obj* spaces = pdf_dict_get(ctx, resources, PDF_NAME(ColorSpace));
    pdf_obj* defaultCmyk = pdf_dict_get(ctx, spaces, PDF_NAME(DefaultCMYK));
    if (defaultCmyk && !resolvesToDeviceCmyk(ctx, defaultCmyk) && !isIccCmyk(ctx, defaultCmyk)) {
        return "The page DefaultCMYK resource substitutes DeviceCMYK; colour replacement is restricted.";
    }
    for (int i = 0; i < pdf_dict_len(ctx, spaces); ++i) {
        if (iccBasedCmykFallback(ctx, pdf_dict_get_val(ctx, spaces, i))) {
            return "An ICCBased CMYK resource falls back to device values; the sampled colour is ambiguous.";
        }
    }
    pdf_obj* objects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
    for (int i = 0; i < pdf_dict_len(ctx, objects); ++i) {
        pdf_obj* form = pdf_resolve_indirect(ctx, pdf_dict_get_val(ctx, objects, i));
        if (!pdf_name_eq(ctx, pdf_dict_get(ctx, form, PDF_NAME(Subtype)), PDF_NAME(Form))) continue;
        pdf_obj* formResources = pdf_dict_get(ctx, form, PDF_NAME(Resources));
        if (const char* reason = checkCmykResourceAmbiguity(ctx, formResources, depth + 1, budget))
            return reason;
    }
    return nullptr;
}

CmykReplacementAdmission checkCmykAdmission(fz_context* ctx, fz_page* page) {
    CmykReplacementAdmission admission;
    admission.colourRestriction.clear();
    admission.overprintRestriction.clear();
    const char* colourReason = nullptr;
    fz_try(ctx) {
        auto* pdf = pdf_page_from_fz_page(ctx, page);
        int budget = 4096;
        if (pdf) {
            colourReason = checkCmykResourceAmbiguity(
                ctx, pdf_page_resources(ctx, pdf), 0, &budget);
        }
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        colourReason = "Page resources could not be qualified for colour replacement.";
    }
    if (!colourReason) {
        fz_try(ctx) {
            auto* pdf = pdf_page_from_fz_page(ctx, page);
            pdf_obj* resources = pdf ? pdf_page_resources(ctx, pdf) : nullptr;
            pdf_obj* defaultCmyk = pdf_dict_get(ctx, pdf_dict_get(ctx, resources, PDF_NAME(ColorSpace)),
                                                PDF_NAME(DefaultCMYK));
            if (isIccCmyk(ctx, defaultCmyk)) {
                int budget = 4096;
                if (hasNamedIccCmyk(ctx, resources, 0, &budget))
                    colourReason = "This page has a DefaultCMYK profile and also its own ICC CMYK colours, "
                                   "which cannot be told apart; colour replacement is restricted.";
                else
                    admission.cmykFromIccDefault = true;
            }
        }
        fz_catch(ctx) {
            fz_report_error(ctx);
            colourReason = "Page resources could not be qualified for colour replacement.";
        }
    }
    if (colourReason) admission.colourRestriction = colourReason;
    // Overprint-only editing does not interpret colour values, so resource
    // substitution limits colour sampling only.
    return admission;
}

bool runScan(fz_context* ctx, fz_document* doc, int pageIndex, ScanState* st, float* widthPt,
             float* heightPt, char* err, size_t errCap, imgid::AdapterState* adapter, int* hooked,
             bool qualifyReplacementSample, RenderUsage usage) {
    fz_page* page = nullptr;
    fz_device* dev = nullptr;
    bool ok = false;
    fz_var(page);
    fz_var(dev);

    fz_try(ctx) {
        page = fz_load_page(ctx, doc, pageIndex);
        if (qualifyReplacementSample) {
            st->out->cmykAdmission = checkCmykAdmission(ctx, page);
            st->out->cmykReplacementSampleSafe =
                st->out->cmykAdmission.colourRestriction.empty() &&
                st->out->cmykAdmission.overprintRestriction.empty();
        }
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
        const fz_matrix base = fz_translate(-bounds.x0, -bounds.y0);
        int ran = 0;
        const char* usageStr = renderUsageName(usage);
        if (adapter) {
            // Identity: the same page run as pdf_run_page_with_usage, with the identity hooks.
            const float t[6] = {base.a, base.b, base.c, base.d, base.e, base.f};
            if (st->img) st->img->hooked = true;
            ran = imgid::runPageWithIdentity(ctx, page, dev, t, adapter, usageStr);
            if (!ran && st->img) st->img->hooked = false;
        }
        if (!ran) {
            if (pdf_page* pdfPage = pdf_page_from_fz_page(ctx, page)) {
                pdf_run_page_with_usage(ctx, pdfPage, dev, base, usageStr, nullptr);
            } else {
                fz_run_page(ctx, page, dev, base, nullptr);
            }
        }
        if (hooked) *hooked = ran;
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

bool PdfSeparationEngine::describeImageObject(int xref, ImageResource* out, std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!out) {
        if (error) *error = "Null output.";
        return false;
    }
    if (!ctx_ || !doc_) {
        if (error) *error = "No document is loaded.";
        return false;
    }
    std::vector<ImageResource> one(1);
    one[0].key = xobjectKey(xref);
    one[0].origin = ImageOrigin::XObject;
    one[0].xref = xref;
    MetadataDiagnostics diag;
    imgmeta::completeResources(static_cast<fz_context*>(ctx_), static_cast<fz_document*>(doc_), nullptr, &one, &diag);
    *out = std::move(one[0]);
    if (error) error->clear();
    return true;
}

bool PdfSeparationEngine::scanObjects(int pageIndex, PageObjects* out, std::string* error) {
    return scanObjects(pageIndex, ScanOptions(), out, nullptr, error);
}

bool PdfSeparationEngine::scanObjects(int pageIndex, const ScanOptions& options, PageObjects* out,
                                      PageImageScan* images, std::string* error) {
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

    // Keep ObjectScanner's colour-conversion semantics identical to the pre-ICC-fix baseline
    // (16,440 PageObjects in scanner_equivalence_test), while PdfSeparationEngine::extractPage /
    // extractRegion keep ICC enabled for plate rendering.
    fz_disable_icc(ctx);
    struct RestoreIcc {
        fz_context* c;
        ~RestoreIcc() { fz_enable_icc(c); }
    } restoreIcc{ctx};

    PageObjects result;
    ScanState state;
    state.colorContext = ctx;
    state.out = &result;

    // Image detail (Phase 7.2). ImageDetail::None leaves every pointer null: the scan is the existing one.
    const ImageDetail detail = images ? options.imageDetail : ImageDetail::None;
    PageImageScan imageResult;
    std::unique_ptr<ImageScanState> imageState;
    std::unique_ptr<imgid::AdapterState> adapter;
    if (detail != ImageDetail::None) {
        imageResult.pageIndex = pageIndex;
        imageResult.detail = detail;
        imageState.reset(new ImageScanState());
        imageState->out = &imageResult;
        imageState->pageIndex = pageIndex;
        state.img = imageState.get();
        imageState->metadata = detail == ImageDetail::Metadata;
        if (detail == ImageDetail::Identity || detail == ImageDetail::Metadata) {
            const imgid::Capability cap = imgid::ensureCapability(ctx);  // once per process; no fz_try here
            if (cap.state == imgid::CapabilityState::Available) {
                adapter.reset(new imgid::AdapterState(pageIndex));
                imageState->adapter = adapter.get();
                imageResult.identity = IdentityStatus::Verified;
                if (cap.qualification != imgid::Qualification::Verified)
                    imageResult.identityNote = "MuPDF " + cap.version + " is not a qualified release (" +
                                               imgid::qualificationName(cap.qualification) + "); self-test passed";
            } else {  // Option C
                imageResult.identity = IdentityStatus::Disabled;
                imageResult.identityNote = "image identity disabled: " + cap.reason;
                imageState->noIdentityReason = MetaReason::IdentityDisabled;
                imageState->noIdentityDetail = cap.reason;
            }
        }
    }

    float widthPt = 0.f;
    float heightPt = 0.f;
    char err[256] = {0};
    int hooked = 0;

    // No fz_try in this frame: runScan() contains it.
    const bool ok = runScan(ctx, doc, pageIndex, &state, &widthPt, &heightPt, err, sizeof(err),
                            adapter.get(), &hooked, options.qualifyCmykReplacementSample, options.usage);
    if (!ok) {
        if (error) *error = err[0] ? err : "Failed to scan the page.";
        return false;
    }

    if (adapter) {
        adapter->finish();
        imageResult.diagnostics = adapter->diagnostics();
        if (!hooked) {
            imageResult.identity = IdentityStatus::Disabled;
            imageResult.identityNote = "image identity unavailable: not a PDF page";
            stripIdentity(&imageResult, imageResult.identityNote);
        } else if (adapter->failed()) {
            imageResult.identity = IdentityStatus::Degraded;
            imageResult.identityNote = "image identity withdrawn for this page: " + adapter->diagnostics().failure;
            stripIdentity(&imageResult, imageResult.identityNote);
        }
    }

    result.pageIndex = pageIndex;
    if (result.cmykAdmission.cmykFromIccDefault) {
        // Offer these paints as the DeviceCMYK operands they are. The description keeps the profile name.
        for (auto& object : result.objects)
            for (ObjColor* colour : {&object.fill, &object.stroke}) {
                const auto& space = colour->observedSpace;
                if (!space || space->classification != ObservedSpaceClass::ICCBased ||
                    space->componentCount != 4) continue;
                auto device = std::make_shared<ObservedColorSpace>(*space);
                device->classification = ObservedSpaceClass::DeviceCMYK;
                colour->observedSpace = std::move(device);
            }
    }
    result.pageWidthPt = widthPt;
    result.pageHeightPt = heightPt;
    if (detail == ImageDetail::Metadata) {
        if (imageResult.identity == IdentityStatus::Verified) {
            if (!metaCache_) metaCache_.reset(new imgmeta::MetadataCache());
            imgmeta::completeResources(ctx, doc, metaCache_.get(), &imageResult.resources, &imageResult.metadataDiagnostics);
            imageResult.metadata = MetadataStatus::Read;
        } else {
            imageResult.metadata = MetadataStatus::Unavailable;  // no verified identity: no resource to describe
        }
    }
    if (state.failed) result.truncated = true;
    *out = std::move(result);
    if (images && detail != ImageDetail::None) *images = std::move(imageResult);
    if (error) error->clear();
    return true;
}

#endif  // PDFFIX_HAVE_MUPDF

}  // namespace pdffix
