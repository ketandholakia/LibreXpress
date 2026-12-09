// Phase 7.0 SPIKE (experimental, NOT production): copy of core/ObjectScanner.cpp's device and
// clip logic, extended with image-identity instrumentation (Option A: wrapped run processor).
//
// The copy is deliberately kept textually close to the production scanner so that equivalence
// results are meaningful. Everything below the "Phase 7.0 additions" markers is new.
// Memory-safety rules of the production file apply: no fz_try frame owns objects with
// destructors; every callback keeps C++ exceptions away from MuPDF's C frames.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "ObjectModel.h"
#include "PdfSeparationEngine.h"
#include "phase7_scanner_exp.h"

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

namespace pdffix::p7exp {



namespace {

constexpr size_t kMaxObjects = 250000;
constexpr int kCurveSteps = 16;

// ---------------------------------------------------------------------------
// Scan state (heap, owned by scanObjects) and the derived device
// ---------------------------------------------------------------------------

struct Exp;  // Phase 7.0 additions: identity bookkeeping (defined below)

struct ScanState {
    PageObjects* out = nullptr;
    std::vector<fz_rect> clips;      // effective clip after each push
    std::vector<fz_rect> maskAreas;  // areas of soft masks currently being defined
    int maskDepth = 0;               // >0 while a soft mask's own artwork is running
    bool failed = false;
    Exp* ex = nullptr;               // Phase 7.0: null in Control mode
    PageScan* ps = nullptr;          // Phase 7.0: instrumentation output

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

// ===========================================================================
// Phase 7.0 additions (everything between here and "end of Phase 7.0 additions")
// ===========================================================================

/** Plain-data result of reading an image XObject dictionary (safe inside fz_try). */
struct RawMeta {
    int ok;
    char filters[192];
    int maskKind;  // 0 none, 1 stencil, 2 explicit /Mask stream, 3 colour key, 4 /SMask, 5 /SMaskInData
    int interpolate, intent, decode, opi, alternates;
};

struct Frame {
    int depth;  // resource-stack depth at which this content stream runs
    std::string key;  // p<page> | f<form xref> | ? (pattern, ... : no Do operator announced it)
    int inlineNext;
};

struct Pending {
    fz_image* image = nullptr;
    fz_image* mask = nullptr;
    ImageIdentity base;
    size_t op = 0;
};

struct Exp {
    Options opt;
    int pageIndex = 0;
    std::vector<Frame> frames;
    bool announceValid = false;
    std::string announceKey;
    std::vector<Pending> pending;  // a stack: a soft mask can paint images while an image is painted
    std::unordered_map<int, RawMeta> cache;
    void (*origDoImage)(fz_context*, pdf_processor*, const char*, fz_image*) = nullptr;
    void (*origBI)(fz_context*, pdf_processor*, fz_image*, const char*) = nullptr;
    void (*origDoForm)(fz_context*, pdf_processor*, const char*, pdf_obj*) = nullptr;
    void (*origPush)(fz_context*, pdf_processor*, pdf_obj*) = nullptr;
};

thread_local ScanState* g_st = nullptr;  // spike simplification; production keys state by processor

int rstackDepth(pdf_processor* proc) {
    int d = 0;
    for (pdf_resource_stack* n = proc->rstack; n; n = n->next) ++d;
    return d;
}

void trimFrames(Exp* ex, int depth) {
    while (!ex->frames.empty() && ex->frames.back().depth > depth) ex->frames.pop_back();
}

/** MuPDF part: look the XObject up exactly as the interpreter does. POD locals only. */
pdf_obj* lookupXObject(fz_context* ctx, pdf_processor* proc, const char* name, int* xref) {
    pdf_obj* x = nullptr;
    *xref = 0;
    fz_try(ctx) {
        x = pdf_lookup_resource(ctx, proc->rstack, PDF_NAME(XObject), name);
        if (x) *xref = pdf_to_num(ctx, x);
    }
    fz_catch(ctx) { fz_report_error(ctx); }
    return x;
}

/** MuPDF part: read the image dictionary. POD locals only. */
void readMeta(fz_context* ctx, pdf_obj* xobj, RawMeta* m) {
    std::memset(m, 0, sizeof(*m));
    if (!xobj) return;
    fz_try(ctx) {
        pdf_obj* f = pdf_dict_get(ctx, xobj, PDF_NAME(Filter));
        if (pdf_is_name(ctx, f)) {
            std::snprintf(m->filters, sizeof(m->filters), "%s", pdf_to_name(ctx, f));
        } else if (pdf_is_array(ctx, f)) {
            const int n = pdf_array_len(ctx, f);
            size_t used = 0;
            for (int i = 0; i < n && used + 2 < sizeof(m->filters); ++i) {
                const int w = std::snprintf(m->filters + used, sizeof(m->filters) - used, "%s%s",
                                            i ? "|" : "", pdf_to_name(ctx, pdf_array_get(ctx, f, i)));
                if (w < 0) break;
                used += static_cast<size_t>(w);
            }
        }
        if (pdf_to_bool(ctx, pdf_dict_get(ctx, xobj, PDF_NAME(ImageMask)))) {
            m->maskKind = 1;
        } else if (pdf_dict_get(ctx, xobj, PDF_NAME(SMask))) {
            m->maskKind = 4;
        } else {
            pdf_obj* mk = pdf_dict_get(ctx, xobj, PDF_NAME(Mask));
            if (mk) m->maskKind = pdf_is_array(ctx, mk) ? 3 : 2;
            else if (pdf_to_int(ctx, pdf_dict_get(ctx, xobj, PDF_NAME(SMaskInData))) > 0) m->maskKind = 5;
        }
        m->interpolate = pdf_to_bool(ctx, pdf_dict_gets(ctx, xobj, "Interpolate"));
        m->intent = pdf_dict_gets(ctx, xobj, "Intent") != nullptr;
        m->decode = pdf_dict_gets(ctx, xobj, "Decode") != nullptr;
        m->opi = pdf_dict_gets(ctx, xobj, "OPI") != nullptr;
        m->alternates = pdf_dict_gets(ctx, xobj, "Alternates") != nullptr;
        m->ok = 1;
    }
    fz_catch(ctx) { fz_report_error(ctx); }
}

const char* maskName(int k) {
    switch (k) {
        case 0: return "None";
        case 1: return "Stencil";
        case 2: return "ExplicitMask";
        case 3: return "ColorKey";
        case 4: return "SoftMask";
        case 5: return "SoftMaskInData";
    }
    return "Unknown";
}

std::string derivedMask(const fz_image* img) {
    if (!img) return "Unknown(NoImage)";
    if (img->imagemask) return "Stencil(derived)";
    if (img->use_colorkey) return "ColorKey(derived)";
    if (img->mask) return "MaskPresent(derived,unclassified)";
    return "None(derived)";
}

void applyImageFields(fz_context* ctx, fz_image* img, ImageIdentity* id) {
    if (!img) return;
    id->widthPx = img->w;
    id->heightPx = img->h;
    id->bpc = img->bpc;
    const int t = fz_compressed_image_type(ctx, img);
    id->encoding = t == FZ_IMAGE_UNKNOWN ? "Unavailable(NoCompressedBuffer)" : fz_image_type_name(t);
}

void applyMeta(const RawMeta& m, ImageIdentity* id) {
    if (!m.ok) {
        id->filters = "Unavailable(ParseError)";
        id->mask = "Unknown(ParseError)";
        return;
    }
    id->filters = m.filters;
    id->mask = maskName(m.maskKind);
    std::string f;
    auto add = [&f](const char* s) { f += f.empty() ? "" : ","; f += s; };
    if (m.interpolate) add("interpolate");
    if (m.decode) add("decode");
    if (m.intent) add("intent");
    if (m.opi) add("opi");
    if (m.alternates) add("alternates");
    id->flags = f;
}

void fillFormPath(const Exp* ex, ImageIdentity* id) {
    for (const Frame& f : ex->frames) {
        if (f.key.size() > 1 && f.key[0] == 'f' && f.key[1] != '?') id->formPath.push_back(std::atoi(f.key.c_str() + 1));
    }
    if (!ex->frames.empty()) id->container = ex->frames.back().key;
}

/** Called by the wrapped op_Do_image / op_BI before the original operator runs. */
size_t beginImageOp(fz_context* ctx, ScanState* st, pdf_processor* proc, bool inl, const char* name,
                    fz_image* image) {
    Exp* ex = st ? st->ex : nullptr;
    if (!ex) return static_cast<size_t>(-1);
    try {
        const int depth = rstackDepth(proc);
        trimFrames(ex, depth);
        OpEvent ev;
        ev.op = inl ? "BI" : "Do_image";
        ev.name = name ? name : "";
        ev.depth = depth;
        ImageIdentity b;
        b.name = ev.name;
        fillFormPath(ex, &b);
        applyImageFields(ctx, image, &b);
        if (inl) {
            b.origin = "Inline";
            if (ex->frames.empty()) {
                b.key = "i:?:" + std::to_string(0);
            } else {
                Frame& fr = ex->frames.back();
                b.key = "i:" + fr.key + ":" + std::to_string(fr.inlineNext++);
            }
            b.filters = "Unavailable(InlineDictionaryDiscarded)";
            b.mask = derivedMask(image);
        } else {
            int xref = 0;
            pdf_obj* x = lookupXObject(ctx, proc, name, &xref);
            if (x && xref > 0) {
                b.origin = "XObject";
                b.xref = xref;
                b.key = "x" + std::to_string(xref);
                if (!ex->opt.extractMetadata) {
                    b.filters = "Unavailable(NotExtracted)";
                    b.mask = "Unknown(NotExtracted)";
                } else {
                    auto it = ex->cache.find(xref);
                    if (it == ex->cache.end()) {
                        RawMeta m;
                        readMeta(ctx, x, &m);
                        it = ex->cache.emplace(xref, m).first;
                    }
                    applyMeta(it->second, &b);
                }
            } else {
                b.origin = "Unknown";
                b.key = x ? "direct:" + ev.name : "unresolved:" + ev.name;
                b.filters = "Unavailable(ResourceUnresolved)";
                b.mask = derivedMask(image);
            }
        }
        st->ps->ops.push_back(ev);
        Pending p;
        p.image = image;
        p.mask = image ? image->mask : nullptr;
        p.base = b;
        p.op = st->ps->ops.size() - 1;
        ex->pending.push_back(std::move(p));
        return p.op;
    } catch (...) {
        st->ps->error = "wrapper exception in beginImageOp";
        return static_cast<size_t>(-1);
    }
}

void endImageOp(ScanState* st, size_t op) {
    if (!st || !st->ex || op == static_cast<size_t>(-1)) return;
    try {
        OpEvent& e = st->ps->ops[op];
        const int n = e.fillImage + e.fillMask + e.clipOwn;
        if (n == 0) ++st->ps->hiddenOps;
        if (n > 1) ++st->ps->multiCallbackOps;
        if (!st->ex->pending.empty()) st->ex->pending.pop_back();
    } catch (...) {
    }
}

int beginFormOp(fz_context* ctx, ScanState* st, pdf_processor* proc, const char* name, pdf_obj* form) {
    Exp* ex = st ? st->ex : nullptr;
    if (!ex) return 0;
    int depth = 0;
    try {
        depth = rstackDepth(proc);
        trimFrames(ex, depth);
        const int xref = pdf_to_num(ctx, form);
        ex->announceValid = true;
        ex->announceKey = xref > 0 ? "f" + std::to_string(xref) : "f?";
        OpEvent ev;
        ev.op = "Do_form";
        ev.name = name ? name : "";
        ev.xref = xref;
        ev.depth = depth;
        st->ps->ops.push_back(ev);
    } catch (...) {
        st->ps->error = "wrapper exception in beginFormOp";
    }
    return depth;
}

void endFormOp(ScanState* st, int depth) {
    if (!st || !st->ex) return;
    st->ex->announceValid = false;
    trimFrames(st->ex, depth);
}

void notePush(ScanState* st, pdf_processor* proc) {
    Exp* ex = st ? st->ex : nullptr;
    if (!ex) return;
    try {
        const int depth = rstackDepth(proc);
        while (!ex->frames.empty() && ex->frames.back().depth >= depth) ex->frames.pop_back();
        Frame f;
        f.depth = depth;
        f.key = ex->announceValid ? ex->announceKey : std::string("?");
        f.inlineNext = 0;
        ex->announceValid = false;
        ex->frames.push_back(std::move(f));
    } catch (...) {
        st->ps->error = "wrapper exception in notePush";
    }
}

void wDoImage(fz_context* ctx, pdf_processor* proc, const char* name, fz_image* image) {
    ScanState* st = g_st;
    size_t op = beginImageOp(ctx, st, proc, false, name, image);
    fz_try(ctx) st->ex->origDoImage(ctx, proc, name, image);
    fz_always(ctx) endImageOp(st, op);
    fz_catch(ctx) fz_rethrow(ctx);
}

void wBI(fz_context* ctx, pdf_processor* proc, fz_image* image, const char* csname) {
    ScanState* st = g_st;
    size_t op = beginImageOp(ctx, st, proc, true, nullptr, image);
    fz_try(ctx) st->ex->origBI(ctx, proc, image, csname);
    fz_always(ctx) endImageOp(st, op);
    fz_catch(ctx) fz_rethrow(ctx);
}

void wDoForm(fz_context* ctx, pdf_processor* proc, const char* name, pdf_obj* form) {
    ScanState* st = g_st;
    const int depth = beginFormOp(ctx, st, proc, name, form);
    fz_try(ctx) st->ex->origDoForm(ctx, proc, name, form);
    fz_always(ctx) endFormOp(st, depth);
    fz_catch(ctx) fz_rethrow(ctx);
}

void wPush(fz_context* ctx, pdf_processor* proc, pdf_obj* res) {
    ScanState* st = g_st;
    notePush(st, proc);
    if (st && st->ex && st->ex->origPush) st->ex->origPush(ctx, proc, res);
}

void installWrappers(pdf_processor* proc, ScanState* st) {
    Exp* ex = st->ex;
    ex->origDoImage = proc->op_Do_image;
    ex->origBI = proc->op_BI;
    ex->origDoForm = proc->op_Do_form;
    ex->origPush = proc->push_resources;
    proc->op_Do_image = wDoImage;
    proc->op_BI = wBI;
    proc->op_Do_form = wDoForm;
    proc->push_resources = wPush;
}

/** Identity of one image callback, from the innermost pending operator (if any). */
ImageIdentity identityFor(ScanState* st, fz_context* ctx, fz_image* img, fz_matrix ctm, int kind) {
    ImageIdentity id;
    Exp* ex = st->ex;
    bool matched = false;
    if (!ex->pending.empty()) {
        Pending& p = ex->pending.back();
        OpEvent& ev = st->ps->ops[p.op];
        if (img == p.image) {
            id = p.base;
            id.pointerMatched = true;
            matched = true;
            if (kind == 0) ++ev.fillImage;
            else if (kind == 1) ++ev.fillMask;
            else ++ev.clipOwn;
        } else if (p.mask && img == p.mask) {
            id = p.base;
            id.origin = "MaskOf(" + p.base.origin + ")";
            matched = true;
            ++ev.clipOfMask;
        } else {
            ++ev.otherImageCallbacks;
        }
    }
    if (!matched) {
        id.origin = "Unknown";
        id.key = "unattributed";
        id.filters = "Unavailable(NoOperatorContext)";
        id.mask = derivedMask(img);
        ++st->ps->unattributedCallbacks;
    }
    id.deviceKind = kind;
    applyImageFields(ctx, img, &id);
    id.ctm[0] = ctm.a; id.ctm[1] = ctm.b; id.ctm[2] = ctm.c;
    id.ctm[3] = ctm.d; id.ctm[4] = ctm.e; id.ctm[5] = ctm.f;
    return id;
}

void noteResult(ScanState* st, ImageIdentity idn, size_t objectsBefore, const char* dropReason) {
    try {
        idn.seq = int(st->ps->identities.size() + st->ps->notRecorded.size());
        if (!dropReason && st->out->objects.size() > objectsBefore) {
            idn.objectId = st->out->objects.back().id;
            idn.recorded = true;
            st->ps->identities.push_back(std::move(idn));
        } else {
            idn.dropReason = dropReason ? dropReason : "clipped-away";
            st->ps->notRecorded.push_back(std::move(idn));
        }
    } catch (...) {
    }
}

// ===========================================================================
// end of Phase 7.0 additions (callback changes below are marked "P7")
// ===========================================================================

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
    ImageIdentity idn;  // P7
    if (st && st->ex) {
        try { idn = identityFor(st, ctx, img, ctm, 0); } catch (...) {}
    }
    if (!active(st)) {
        if (st && st->ex) noteResult(st, std::move(idn), 0, st->maskDepth > 0 ? "inside-soft-mask-definition" : "scan-failed");
        return;
    }
    const size_t before = st->out->objects.size();  // P7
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
    if (st->ex) noteResult(st, std::move(idn), before, nullptr);  // P7
}

void cbFillImageMask(fz_context* ctx, fz_device* dev, fz_image* img, fz_matrix ctm,
                     fz_colorspace* cs, const float* color, float alpha, fz_color_params cp) {
    ScanState* st = stateOf(dev);
    ImageIdentity idn;  // P7
    if (st && st->ex) {
        try { idn = identityFor(st, ctx, img, ctm, 1); } catch (...) {}
    }
    if (!active(st)) {
        if (st && st->ex) noteResult(st, std::move(idn), 0, st->maskDepth > 0 ? "inside-soft-mask-definition" : "scan-failed");
        return;
    }
    const size_t before = st->out->objects.size();  // P7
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
    if (st->ex) noteResult(st, std::move(idn), before, nullptr);  // P7
}

void cbClipImageMask(fz_context* ctx, fz_device* dev, fz_image* img, fz_matrix ctm, fz_rect scissor) {
    ScanState* st = stateOf(dev);
    if (!st) return;
    if (st->ex) {  // P7: record the use, never change the clip logic
        try { st->ps->clipUses.push_back(identityFor(st, ctx, img, ctm, 2)); } catch (...) {}
    }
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

// P7: the same device the production runScan() builds (callback list copied verbatim).
fz_device* newScanDevice(fz_context* ctx, ScanState* st) {
    ScanDevice* sd = fz_new_derived_device(ctx, ScanDevice);
    fz_device* dev = &sd->super;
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
    return dev;
}

void announcePage(ScanState* st) {
    try {
        st->ex->announceValid = true;
        st->ex->announceKey = "p" + std::to_string(st->ex->pageIndex);
    } catch (...) {
    }
}

/** Mirrors pdf_run_annot_with_usage() (minus MuPDF's internal local-xref push for unsaved edits). */
void runAnnotWrapped(fz_context* ctx, pdf_document* pdoc, pdf_page* ppage, pdf_annot* annot,
                     fz_device* dev, fz_matrix base, fz_default_colorspaces* dcs, ScanState* st) {
    pdf_processor* proc = nullptr;
    int pushed = 0;
    fz_var(proc);
    fz_var(pushed);
    fz_try(ctx) {
        int skip = 0;
        if (pdf_name_eq(ctx, pdf_dict_get(ctx, pdf_annot_obj(ctx, annot), PDF_NAME(Subtype)), PDF_NAME(Widget))) {
            pdf_obj* ft = pdf_dict_get_inheritable(ctx, pdf_annot_obj(ctx, annot), PDF_NAME(FT));
            pdf_obj* t = pdf_dict_get_inheritable(ctx, pdf_annot_obj(ctx, annot), PDF_NAME(T));
            if (!ft || !t) skip = 1;  // MuPDF shows widgets only with both /FT and /T
        }
        if (!skip) {
            fz_rect box;
            fz_matrix pageCtm;
            pdf_page_transform(ctx, ppage, &box, &pageCtm);
            const fz_matrix ctm = fz_concat(pageCtm, base);
            proc = pdf_new_run_processor(ctx, pdoc, dev, ctm, -1, "View", nullptr, dcs, nullptr, nullptr, nullptr);
            installWrappers(proc, st);
            announcePage(st);
            pdf_processor_push_resources(ctx, proc, pdf_page_resources(ctx, ppage));
            pushed = 1;
            pdf_process_annot(ctx, proc, annot, nullptr);
            pdf_close_processor(ctx, proc);
        }
    }
    fz_always(ctx) {
        if (pushed) pdf_drop_obj(ctx, pdf_processor_pop_resources(ctx, proc));
        pdf_drop_processor(ctx, proc);
    }
    fz_catch(ctx) { fz_rethrow(ctx); }
}

/**
 * Option A page run: mirrors pdf_run_page_with_usage() (contents, annotations, widgets) but
 * builds its own run processor so op_Do_image / op_BI / op_Do_form / push_resources can be wrapped.
 * POD locals only.
 */
bool runScanWrapped(fz_context* ctx, fz_document* doc, int pageIndex, ScanState* st, float* widthPt,
                    float* heightPt, char* err, size_t errCap) {
    fz_page* page = nullptr;
    fz_device* dev = nullptr;
    pdf_processor* proc = nullptr;
    fz_default_colorspaces* dcs = nullptr;
    fz_path* path = nullptr;
    int clipped = 0;
    bool ok = false;
    fz_var(page);
    fz_var(dev);
    fz_var(proc);
    fz_var(dcs);
    fz_var(path);
    fz_var(clipped);

    fz_try(ctx) {
        page = fz_load_page(ctx, doc, pageIndex);
        pdf_page* ppage = pdf_page_from_fz_page(ctx, page);
        pdf_document* pdoc = pdf_document_from_fz_document(ctx, doc);
        if (!ppage || !pdoc) fz_throw(ctx, FZ_ERROR_ARGUMENT, "Not a PDF page.");
        const fz_rect bounds = fz_bound_page(ctx, page);
        *widthPt = bounds.x1 - bounds.x0;
        *heightPt = bounds.y1 - bounds.y0;
        if (*widthPt <= 1.f || *heightPt <= 1.f) {
            fz_throw(ctx, FZ_ERROR_GENERIC, "Page has degenerate dimensions.");
        }
        dev = newScanDevice(ctx, st);
        pdf_update_page(ctx, ppage);

        const fz_matrix base = fz_translate(-bounds.x0, -bounds.y0);
        dcs = pdf_load_default_colorspaces(ctx, pdoc, ppage);
        if (dcs) fz_set_default_colorspaces(ctx, dev, dcs);

        fz_rect box;
        fz_matrix pageCtm;
        pdf_page_transform(ctx, ppage, &box, &pageCtm);
        const fz_matrix ctm = fz_concat(pageCtm, base);
        pdf_obj* resources = pdf_page_resources(ctx, ppage);
        pdf_obj* contents = pdf_page_contents(ctx, ppage);
        const fz_rect mediabox = pdf_dict_get_inheritable_rect(ctx, ppage->obj, PDF_NAME(MediaBox));
        pdf_obj* cb = pdf_dict_get_inheritable(ctx, ppage->obj, PDF_NAME(CropBox));
        if (!cb) cb = pdf_dict_get_inheritable(ctx, ppage->obj, PDF_NAME(MediaBox));
        const fz_rect cropbox = pdf_to_rect(ctx, cb);
        if (cropbox.x0 > mediabox.x0 || cropbox.x1 < mediabox.x1 || cropbox.y0 > mediabox.y0 ||
            cropbox.y1 < mediabox.y1) {
            path = fz_new_path(ctx);
            fz_rectto(ctx, path, cropbox.x0, cropbox.y0, cropbox.x1, cropbox.y1);
            fz_clip_path(ctx, dev, path, 1, ctm, fz_infinite_rect);
            clipped = 1;
        }

        proc = pdf_new_run_processor(ctx, pdoc, dev, ctm, -1, "View", nullptr, dcs, nullptr, nullptr, nullptr);
        installWrappers(proc, st);
        announcePage(st);
        pdf_process_contents(ctx, proc, pdoc, resources, contents, nullptr, nullptr);
        pdf_close_processor(ctx, proc);
        if (clipped) {
            fz_pop_clip(ctx, dev);
            clipped = 0;
        }
        pdf_drop_processor(ctx, proc);
        proc = nullptr;

        for (pdf_annot* a = pdf_first_annot(ctx, ppage); a; a = pdf_next_annot(ctx, a)) runAnnotWrapped(ctx, pdoc, ppage, a, dev, base, dcs, st);
        for (pdf_annot* a = pdf_first_widget(ctx, ppage); a; a = pdf_next_widget(ctx, a)) runAnnotWrapped(ctx, pdoc, ppage, a, dev, base, dcs, st);

        fz_close_device(ctx, dev);
        ok = true;
    }
    fz_always(ctx) {
        fz_drop_path(ctx, path);
        pdf_drop_processor(ctx, proc);
        fz_drop_default_colorspaces(ctx, dcs);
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

bool scanPage(fz_context* ctx, fz_document* doc, int pageIndex, const Options& opt, PageScan* out) {
    if (!ctx || !doc || !out) return false;
    *out = PageScan();
    PageObjects result;
    ScanState state;
    state.out = &result;
    state.ps = out;
    std::unique_ptr<Exp> ex;
    if (opt.mode == RunMode::Wrapped) {
        ex.reset(new Exp());
        ex->opt = opt;
        ex->pageIndex = pageIndex;
        state.ex = ex.get();
    }
    float widthPt = 0.f, heightPt = 0.f;
    char err[256] = {0};
    const auto t0 = std::chrono::steady_clock::now();
    g_st = &state;
    // No fz_try in this frame: the run functions contain it.
    const bool ok = opt.mode == RunMode::Wrapped
                        ? runScanWrapped(ctx, doc, pageIndex, &state, &widthPt, &heightPt, err, sizeof(err))
                        : runScan(ctx, doc, pageIndex, &state, &widthPt, &heightPt, err, sizeof(err));
    g_st = nullptr;
    out->seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!ok) {
        out->error = err[0] ? err : "Failed to scan the page.";
        return false;
    }
    result.pageIndex = pageIndex;
    result.pageWidthPt = widthPt;
    result.pageHeightPt = heightPt;
    if (state.failed) result.truncated = true;
    out->page = std::move(result);
    return true;
}

}  // namespace pdffix::p7exp
