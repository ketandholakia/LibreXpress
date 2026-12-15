#include "Bleed.h"

#include "MupdfContext.h"
#include "PageGeometry.h"
#include "PdfSeparationEngine.h"
#include "PlateRegionCompare.h"
#include "Preflight.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#endif

namespace pdffix {
namespace {

// Same tolerances as the coverage-aware bleed-missing rule in Preflight.cpp.
constexpr float kEps = 0.5f;
// Raw page-dict box comparison tolerance (PDF writers keep ~5 significant digits).
constexpr float kBoxTol = 0.02f;

bool whiteFill(const ObjColor& c) {
    if (!c.present) return false;
    constexpr float e = 0.002f;
    switch (c.kind) {
        case ColorSpaceKind::Cmyk:
            return c.comps.size() >= 4 && c.comps[0] < e && c.comps[1] < e && c.comps[2] < e &&
                   c.comps[3] < e;
        case ColorSpaceKind::Gray:
            return !c.comps.empty() && c.comps[0] > 1.f - e;
        case ColorSpaceKind::Rgb:
            return c.comps.size() >= 3 && c.comps[0] > 1.f - e && c.comps[1] > 1.f - e &&
                   c.comps[2] > 1.f - e;
        default:
            return false;
    }
}

// The paint test of the coverage-aware bleed-missing rule; keep both identical.
bool paints(const PageObject& o) {
    return (o.fill.present && !whiteFill(o.fill)) || o.stroke.present ||
           o.kind == ObjKind::Image || o.kind == ObjKind::Shading;
}

float bleedExtent(const float trim[4], const float bleed[4]) {
    return std::min(std::min(trim[0] - bleed[0], trim[1] - bleed[1]),
                    std::min(bleed[2] - trim[2], bleed[3] - trim[3]));
}

const char* edgeName(int edge) {
    static const char* names[4] = {"left", "bottom", "right", "top"};
    return names[edge];
}

std::string pagePrefix(int page) {
    return "Page " + std::to_string(page + 1) + ": ";
}

#if PDFFIX_HAVE_MUPDF

// ---- per-page raw facts that the object scan cannot provide ----------------

struct PageRawFacts {
    bool annots = false;
    bool pageGroup = false;
};

// Only POD locals in fz_try frames (fz_try may longjmp past destructors).
bool readPageRawFacts(const char* path, std::vector<PageRawFacts>* facts, std::string* error) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        if (error) *error = "Cannot create MuPDF context.";
        return false;
    }
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    bool ok = false;
    char message[512] = {};
    fz_var(doc);
    fz_var(page);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path);
        const int pages = pdf_count_pages(ctx, doc);
        facts->assign(static_cast<size_t>(pages), PageRawFacts{});
        for (int i = 0; i < pages; ++i) {
            page = pdf_load_page(ctx, doc, i);
            pdf_obj* annots = pdf_dict_get(ctx, page->obj, PDF_NAME(Annots));
            (*facts)[static_cast<size_t>(i)].annots =
                pdf_is_array(ctx, annots) && pdf_array_len(ctx, annots) > 0;
            (*facts)[static_cast<size_t>(i)].pageGroup =
                pdf_dict_get(ctx, page->obj, PDF_NAME(Group)) != nullptr;
            fz_drop_page(ctx, &page->super);
            page = nullptr;
        }
        ok = true;
    }
    fz_always(ctx) {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        std::snprintf(message, sizeof(message), "%s", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    if (!ok && error && error->empty()) *error = message;
    return ok;
}

// ---- mode 2: flat edge colors from the page raster -------------------------

struct StripCheck {
    bool flat = false;
    float cmyk[4] = {0.f, 0.f, 0.f, 0.f};
    std::string problem;  // user-facing reason when !flat
};

// Renders the `amount` strip just inside one trim edge and requires every plate
// to be uniform there. One pixel column/row adjacent to the trim line is
// excluded: the raster grid cannot place the trim exactly on a pixel boundary,
// so that pixel can catch an antialiasing sliver of edge artwork.
StripCheck checkEdgeColor(PdfSeparationEngine& engine, int page, const PageGeometry& g,
                          int edge, float amountPt) {
    StripCheck result;
    const float* t = g.trim;
    float x0, y0, x1, y1;
    if (edge == 0) { x0 = t[0]; y0 = t[1]; x1 = t[0] + amountPt; y1 = t[3]; }
    else if (edge == 1) { x0 = t[0]; y0 = t[1]; x1 = t[2]; y1 = t[1] + amountPt; }
    else if (edge == 2) { x0 = t[2] - amountPt; y0 = t[1]; x1 = t[2]; y1 = t[3]; }
    else { x0 = t[0]; y0 = t[3] - amountPt; x1 = t[2]; y1 = t[3]; }
    std::string error;
    PageSeparation render;
    if (!engine.extractRegion(page, x0, y0, x1, y1, 2.f, &render, &error)) {
        result.problem = "the strip could not be rendered (" + error + ")";
        return result;
    }
    if (render.widthPx < 3 || render.heightPx < 3) {
        result.problem = "the strip render is too small";
        return result;
    }
    // Pixel window with the trim-adjacent row/column excluded.
    int px0 = 0, py0 = 0, px1 = render.widthPx, py1 = render.heightPx;
    if (edge == 0) px0 = 1;
    else if (edge == 2) px1 -= 1;
    else if (edge == 1) py0 = 1;
    else py1 -= 1;
    result.flat = true;
    for (const InkPlane& plane : render.planes) {
        if (plane.pixels.size() != static_cast<size_t>(render.widthPx) * render.heightPx) {
            result.flat = false;
            result.problem = "the strip render has invalid plate data";
            return result;
        }
        int minimum = 255, maximum = 0;
        for (int y = py0; y < py1; ++y)
            for (int x = px0; x < px1; ++x) {
                const int value = plane.pixels[static_cast<size_t>(y) * render.widthPx + x];
                minimum = std::min(minimum, value);
                maximum = std::max(maximum, value);
            }
        if (minimum != maximum) {
            result.flat = false;
            result.problem = "the artwork along the " + std::string(edgeName(edge)) +
                             " edge is not one flat color";
            return result;
        }
        const float value = static_cast<float>(minimum) / 255.f;
        if (plane.kind == kInkSpot) {
            if (minimum > 0) {
                result.flat = false;
                result.problem = "the artwork along the " + std::string(edgeName(edge)) +
                                 " edge is the spot color \"" + plane.name + "\"";
                return result;
            }
            continue;
        }
        switch (plane.kind) {
            case kInkCyan: result.cmyk[0] = value; break;
            case kInkMagenta: result.cmyk[1] = value; break;
            case kInkYellow: result.cmyk[2] = value; break;
            case kInkBlack: result.cmyk[3] = value; break;
            default: break;
        }
    }
    return result;
}

// ---- verification helpers --------------------------------------------------

struct RawBoxes {
    int rotate = 0;
    bool hasTrim = false;
    bool hasBleed = false;
    float media[4] = {};
    float crop[4] = {};
    float trim[4] = {};
    float bleed[4] = {};
};

bool readRawBoxes(const char* path, std::vector<RawBoxes>* boxes, std::string* error) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        if (error) *error = "Cannot create MuPDF context.";
        return false;
    }
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    bool ok = false;
    char message[512] = {};
    fz_var(doc);
    fz_var(page);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path);
        const int pages = pdf_count_pages(ctx, doc);
        boxes->assign(static_cast<size_t>(pages), RawBoxes{});
        for (int i = 0; i < pages; ++i) {
            page = pdf_load_page(ctx, doc, i);
            RawBoxes& out = (*boxes)[static_cast<size_t>(i)];
            out.rotate = pdf_dict_get_int(ctx, page->obj, PDF_NAME(Rotate));
            fz_rect media = pdf_dict_get_inheritable_rect(ctx, page->obj, PDF_NAME(MediaBox));
            fz_rect crop = pdf_dict_get_inheritable_rect(ctx, page->obj, PDF_NAME(CropBox));
            fz_rect trim = pdf_dict_get_inheritable_rect(ctx, page->obj, PDF_NAME(TrimBox));
            fz_rect bleed = pdf_dict_get_inheritable_rect(ctx, page->obj, PDF_NAME(BleedBox));
            out.media[0] = media.x0; out.media[1] = media.y0;
            out.media[2] = media.x1; out.media[3] = media.y1;
            out.crop[0] = crop.x0; out.crop[1] = crop.y0;
            out.crop[2] = crop.x1; out.crop[3] = crop.y1;
            out.hasTrim = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(TrimBox)) != nullptr;
            out.hasBleed = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(BleedBox)) != nullptr;
            if (out.hasTrim) {
                out.trim[0] = trim.x0; out.trim[1] = trim.y0;
                out.trim[2] = trim.x1; out.trim[3] = trim.y1;
            }
            if (out.hasBleed) {
                out.bleed[0] = bleed.x0; out.bleed[1] = bleed.y0;
                out.bleed[2] = bleed.x1; out.bleed[3] = bleed.y1;
            }
            fz_drop_page(ctx, &page->super);
            page = nullptr;
        }
        ok = true;
    }
    fz_always(ctx) {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        std::snprintf(message, sizeof(message), "%s", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    if (!ok && error && error->empty()) *error = message;
    return ok;
}

bool boxesClose(const float a[4], const float b[4], float tol) {
    for (int i = 0; i < 4; ++i)
        if (std::fabs(a[i] - b[i]) > tol) return false;
    return true;
}

using PxRect = PlatePixelRect;  // identical fields; keeps the helper signatures short

PxRect toPx(float x0, float y0, float x1, float y1, float scale) {
    PxRect r;
    r.x = static_cast<int>(std::lround(x0 * scale));
    r.y = static_cast<int>(std::lround(y0 * scale));
    r.width = static_cast<int>(std::lround(x1 * scale)) - r.x;
    r.height = static_cast<int>(std::lround(y1 * scale)) - r.y;
    return r;
}

// One pixel column/row adjacent to the trim line is dropped on both sides of a
// mirrored pair: the raster grid cannot place the trim exactly on a pixel
// boundary and the adjacent pixel can catch an antialiasing sliver of the trim
// edge (a raster artifact, not a mirror difference).
void insetTrimSide(PxRect& source, PxRect& target, bool insetX, bool xAtMin,
                   bool insetY, bool yAtMin) {
    if (insetX) {
        if (xAtMin) { source.x += 1; source.width -= 1; target.width -= 1; }
        else { source.width -= 1; target.x += 1; target.width -= 1; }
    }
    if (insetY) {
        if (yAtMin) { source.y += 1; source.height -= 1; target.height -= 1; }
        else { source.height -= 1; target.y += 1; target.height -= 1; }
    }
}

// Compares all eight mirrored bleed regions of one rendered page against the
// flipped inside strips. `tolerance` absorbs sub-pixel antialiasing of exactly
// mirrored glyph edges (the mirror is geometrically exact; the sampling grid is
// not perfectly symmetric). Returns an empty string on success, else the reason.
std::string mirroredStripProblem(const PageSeparation& render, const PageGeometry& g,
                                 float tolerance) {
    const float scale = 2.f;
    const float* t = g.trim;
    const float* b = g.bleed;
    auto compare = [&](const char* what, bool flipX, bool flipY, bool insetX, bool xAtMin,
                       bool insetY, bool yAtMin, float sx0, float sy0, float sx1, float sy1,
                       float tx0, float ty0, float tx1, float ty1) -> std::string {
        PxRect source = toPx(sx0, sy0, sx1, sy1, scale);
        PxRect target = toPx(tx0, ty0, tx1, ty1, scale);
        const int w = std::min(source.width, target.width);
        const int h = std::min(source.height, target.height);
        source.width = target.width = w;
        source.height = target.height = h;
        insetTrimSide(source, target, insetX, xAtMin, insetY, yAtMin);
        // Level 2 forgives 2/255 rounding on exactly mirrored pixels.
        const PlaneComparison result =
            compareMirroredPlateRegions(render, source, target, flipX, flipY, 2);
        if (!result.comparable || result.worstDiffPercent > tolerance) {
            return std::string("mirrored ") + what + " strip differs (worst plate " +
                   result.worstPlane + ", " + std::to_string(result.worstDiffPercent) + "%)";
        }
        return {};
    };
    const float lb = t[0] - b[0], bb = t[1] - b[1], rb = b[2] - t[2], tb = b[3] - t[3];
    std::string problem;
    problem = compare("bottom-left corner", true, true, true, true, true, true,
                      t[0], t[1], t[0] + lb, t[1] + bb, b[0], b[1], t[0], t[1]);
    if (!problem.empty()) return problem;
    problem = compare("bottom", false, true, false, true, true, true,
                      t[0], t[1], t[2], t[1] + bb, t[0], b[1], t[2], t[1]);
    if (!problem.empty()) return problem;
    problem = compare("bottom-right corner", true, true, true, false, true, true,
                      t[2] - rb, t[1], t[2], t[1] + bb, t[2], b[1], b[2], t[1]);
    if (!problem.empty()) return problem;
    problem = compare("left", true, false, true, true, false, true,
                      t[0], t[1], t[0] + lb, t[3], b[0], t[1], t[0], t[3]);
    if (!problem.empty()) return problem;
    problem = compare("right", true, false, true, false, false, true,
                      t[2] - rb, t[1], t[2], t[3], t[2], t[1], b[2], t[3]);
    if (!problem.empty()) return problem;
    problem = compare("top-left corner", true, true, true, true, true, false,
                      t[0], t[3] - tb, t[0] + lb, t[3], b[0], t[3], t[0], b[3]);
    if (!problem.empty()) return problem;
    problem = compare("top", false, true, false, true, true, false,
                      t[0], t[3] - tb, t[2], t[3], t[0], t[3], t[2], b[3]);
    if (!problem.empty()) return problem;
    problem = compare("top-right corner", true, true, true, false, true, false,
                      t[2] - rb, t[3] - tb, t[2], t[3], t[2], t[3], b[2], b[3]);
    return problem;
}

// Mode 2: each filled bleed strip must render as the detected flat color
// (±1/255 per plate for renderer rounding), uniform, and spot-free.
std::string filledStripProblem(const PageSeparation& render, const PageGeometry& g,
                               const BleedPageDecision& decision) {
    const float scale = 2.f;
    const float* t = g.trim;
    const float* b = g.bleed;
    auto check = [&](int edge, float x0, float y0, float x1, float y1) -> std::string {
        PxRect strip = toPx(x0, y0, x1, y1, scale);
        // Inset the trim-adjacent side; the pixel straddling the trim line can
        // mix fill with original content at the raster boundary.
        if (edge == 0) strip.x += 1;
        else if (edge == 2) strip.width -= 1;
        else if (edge == 1) strip.y += 1;
        else strip.height -= 1;
        strip.width -= 1;
        strip.height -= 1;  // also drop the crop-boundary row/column
        if (strip.width <= 0 || strip.height <= 0) return {};
        for (const InkPlane& plane : render.planes) {
            int minimum = 255, maximum = 0;
            for (int y = strip.y; y < strip.y + strip.height; ++y)
                for (int x = strip.x; x < strip.x + strip.width; ++x) {
                    const int value =
                        plane.pixels[static_cast<size_t>(y) * render.widthPx + x];
                    minimum = std::min(minimum, value);
                    maximum = std::max(maximum, value);
                }
            if (minimum != maximum)
                return std::string("the filled ") + edgeName(edge) +
                       " strip is not uniform (" + plane.name + ")";
            float expected = 0.f;
            bool checked = true;
            switch (plane.kind) {
                case kInkCyan: expected = decision.edgeColors[edge][0]; break;
                case kInkMagenta: expected = decision.edgeColors[edge][1]; break;
                case kInkYellow: expected = decision.edgeColors[edge][2]; break;
                case kInkBlack: expected = decision.edgeColors[edge][3]; break;
                default: checked = plane.kind == kInkSpot ? minimum == 0 : checked; break;
            }
            if (checked && std::fabs(static_cast<float>(minimum) / 255.f - expected) > 1.01f / 255.f)
                return std::string("the filled ") + edgeName(edge) + " strip shows " +
                       plane.name + " instead of the detected color";
        }
        return {};
    };
    std::string problem = check(0, b[0], t[1], t[0], t[3]);
    if (!problem.empty()) return problem;
    problem = check(1, t[0], b[1], t[2], t[1]);
    if (!problem.empty()) return problem;
    problem = check(2, t[2], t[1], b[2], t[3]);
    if (!problem.empty()) return problem;
    return check(3, t[0], t[3], t[2], b[3]);
}

// ---- the PDF rewrite (ported from the Phase 4 spike, hardened) --------------

fz_buffer* allContents(fz_context* ctx, pdf_document* doc, pdf_obj* contents) {
    fz_buffer* buffer = fz_new_buffer(ctx, 1024);
    if (contents && pdf_is_array(ctx, contents)) {
        const int n = pdf_array_len(ctx, contents);
        for (int i = 0; i < n; ++i) {
            pdf_obj* part = pdf_array_get(ctx, contents, i);
            fz_buffer* piece = pdf_load_stream(ctx, part);
            fz_append_buffer(ctx, buffer, piece);
            fz_drop_buffer(ctx, piece);
        }
    } else if (contents && pdf_is_stream(ctx, contents)) {
        fz_buffer* piece = pdf_load_stream(ctx, contents);
        fz_append_buffer(ctx, buffer, piece);
        fz_drop_buffer(ctx, piece);
    }
    return buffer;
}

bool writeBleedInternal(const char* input, const char* output, const BleedPlan& plan,
                        std::string* error) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        if (error) *error = "Cannot create MuPDF context.";
        return false;
    }
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    pdf_obj* formDict = nullptr;
    pdf_obj* form = nullptr;
    pdf_obj* pageResources = nullptr;
    pdf_obj* xobjects = nullptr;
    pdf_obj* contentsObj = nullptr;
    fz_stream* inputStream = nullptr;
    fz_buffer* original = nullptr;
    fz_buffer* drawn = nullptr;
    bool ok = false;
    char message[512] = {};
    fz_var(doc); fz_var(page); fz_var(formDict); fz_var(form);
    fz_var(pageResources); fz_var(xobjects); fz_var(contentsObj);
    fz_var(inputStream); fz_var(original); fz_var(drawn);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, input);
        if (pdf_needs_password(ctx, doc))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Password-protected documents are not supported.");
        const int pages = pdf_count_pages(ctx, doc);
        if (pages < 0 || plan.pages.size() != static_cast<size_t>(pages))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Bleed plan page count no longer matches the source.");
        for (int i = 0; i < pages; ++i) {
            const BleedPageDecision& decision = plan.pages[static_cast<size_t>(i)];
            if (decision.page != i)
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "Bleed plan page index does not match the source.");
            if (!decision.fix) continue;
            page = pdf_load_page(ctx, doc, i);
            pdf_obj* rawTrim = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(TrimBox));
            if (!rawTrim)
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "Page %d lost its TrimBox.", i + 1);
            fz_rect trim = pdf_dict_get_inheritable_rect(ctx, page->obj, PDF_NAME(TrimBox));
            fz_rect media = pdf_dict_get_inheritable_rect(ctx, page->obj, PDF_NAME(MediaBox));
            const float amount = plan.amountPt;
            fz_rect expanded = {trim.x0 - amount, trim.y0 - amount,
                                trim.x1 + amount, trim.y1 + amount};
            media.x0 = fz_min(media.x0, expanded.x0);
            media.y0 = fz_min(media.y0, expanded.y0);
            media.x1 = fz_max(media.x1, expanded.x1);
            media.y1 = fz_max(media.y1, expanded.y1);

            // The inherited resource dictionary is borrowed: copy it for the form
            // and the page; ancestors and shared Form XObjects are never edited.
            pdf_obj* inherited = pdf_page_resources(ctx, page);
            formDict = pdf_new_dict(ctx, doc, 8);
            pdf_dict_put(ctx, formDict, PDF_NAME(Type), PDF_NAME(XObject));
            pdf_dict_put(ctx, formDict, PDF_NAME(Subtype), PDF_NAME(Form));
            pdf_dict_put_int(ctx, formDict, PDF_NAME(FormType), 1);
            pdf_dict_put_rect(ctx, formDict, PDF_NAME(BBox), media);
            pdf_dict_put_drop(ctx, formDict, PDF_NAME(Resources),
                              inherited ? pdf_copy_dict(ctx, inherited)
                                        : pdf_new_dict(ctx, doc, 4));
            // pdf_dict_get returns a borrowed pointer: the page dict keeps
            // ownership, so the old contents must NOT be dropped here.
            pdf_obj* oldContents = pdf_dict_get(ctx, page->obj, PDF_NAME(Contents));
            original = allContents(ctx, doc, oldContents);
            form = pdf_add_stream(ctx, doc, original, formDict, 0);
            fz_drop_buffer(ctx, original); original = nullptr;
            pdf_drop_obj(ctx, formDict); formDict = nullptr;

            pageResources = inherited ? pdf_copy_dict(ctx, inherited)
                                      : pdf_new_dict(ctx, doc, 4);
            pdf_obj* previousXobjects = pdf_dict_get(ctx, pageResources, PDF_NAME(XObject));
            xobjects = previousXobjects ? pdf_copy_dict(ctx, previousXobjects)
                                        : pdf_new_dict(ctx, doc, 2);
            // A unique resource name keeps an existing /XObject entry of the
            // original content resolvable.
            char name[64];
            std::snprintf(name, sizeof(name), "PdffixBleedSource");
            for (int attempt = 0; pdf_dict_gets(ctx, xobjects, name); ++attempt)
                std::snprintf(name, sizeof(name), "PdffixBleedSource%d", attempt + 1);
            pdf_dict_puts(ctx, xobjects, name, form);
            pdf_dict_put(ctx, pageResources, PDF_NAME(XObject), xobjects);
            pdf_drop_obj(ctx, xobjects); xobjects = nullptr;
            pdf_dict_put(ctx, page->obj, PDF_NAME(Resources), pageResources);
            pdf_drop_obj(ctx, pageResources); pageResources = nullptr;
            pdf_drop_obj(ctx, form); form = nullptr;

            drawn = fz_new_buffer(ctx, 2048);
            if (plan.mode == BleedMode::Mirror) {
                for (int xside = -1; xside <= 1; ++xside) {
                    for (int yside = -1; yside <= 1; ++yside) {
                        if (!xside && !yside) continue;
                        const float x0 = xside < 0 ? expanded.x0 : xside > 0 ? trim.x1 : trim.x0;
                        const float x1 = xside < 0 ? trim.x0 : xside > 0 ? expanded.x1 : trim.x1;
                        const float y0 = yside < 0 ? expanded.y0 : yside > 0 ? trim.y1 : trim.y0;
                        const float y1 = yside < 0 ? trim.y0 : yside > 0 ? expanded.y1 : trim.y1;
                        const float sx = xside ? -1.f : 1.f, sy = yside ? -1.f : 1.f;
                        const float tx = xside < 0 ? 2 * trim.x0 : xside > 0 ? 2 * trim.x1 : 0;
                        const float ty = yside < 0 ? 2 * trim.y0 : yside > 0 ? 2 * trim.y1 : 0;
                        fz_append_printf(ctx, drawn,
                            "q %.5f %.5f %.5f %.5f re W n %.0f 0 0 %.0f %.5f %.5f cm /%s Do Q\n",
                            x0, y0, x1 - x0, y1 - y0, sx, sy, tx, ty, name);
                    }
                }
                fz_append_printf(ctx, drawn, "q /%s Do Q\n", name);
            } else if (plan.mode == BleedMode::ExtendEdges) {
                // Strips first (they stay under the untouched original content);
                // each edge keeps its own detected flat process color.
                fz_append_string(ctx, drawn, "/DeviceCMYK cs\n");
                const float rects[4][4] = {
                    {expanded.x0, trim.y0, trim.x0, trim.y1},
                    {trim.x0, expanded.y0, trim.x1, trim.y0},
                    {trim.x1, trim.y0, expanded.x1, trim.y1},
                    {trim.x0, trim.y1, trim.x1, expanded.y1},
                };
                for (int edge = 0; edge < 4; ++edge) {
                    const float* c = decision.edgeColors[edge];
                    fz_append_printf(ctx, drawn, "%.5f %.5f %.5f %.5f sc\n%.5f %.5f %.5f %.5f re f\n",
                                     c[0], c[1], c[2], c[3],
                                     rects[edge][0], rects[edge][1],
                                     rects[edge][2] - rects[edge][0],
                                     rects[edge][3] - rects[edge][1]);
                }
                fz_append_printf(ctx, drawn, "q /%s Do Q\n", name);
            } else {
                // Scale artwork: one uniform scale about the trim center; the
                // unscaled original is intentionally not drawn (the trim content
                // changes by design).
                const float cx = (trim.x0 + trim.x1) / 2.f;
                const float cy = (trim.y0 + trim.y1) / 2.f;
                const float sx = (expanded.x1 - expanded.x0) / (trim.x1 - trim.x0);
                const float sy = (expanded.y1 - expanded.y0) / (trim.y1 - trim.y0);
                const float scale = fz_max(sx, sy);
                fz_append_printf(ctx, drawn,
                    "q %.5f 0 0 %.5f %.5f %.5f cm /%s Do Q\n",
                    scale, scale, (1.f - scale) * cx, (1.f - scale) * cy, name);
            }
            contentsObj = pdf_add_stream(ctx, doc, drawn, nullptr, 0);
            pdf_dict_put(ctx, page->obj, PDF_NAME(Contents), contentsObj);
            pdf_drop_obj(ctx, contentsObj); contentsObj = nullptr;
            fz_drop_buffer(ctx, drawn); drawn = nullptr;
            pdf_dict_put_rect(ctx, page->obj, PDF_NAME(MediaBox), media);
            pdf_dict_put_rect(ctx, page->obj, PDF_NAME(CropBox), media);
            pdf_dict_put_rect(ctx, page->obj, PDF_NAME(BleedBox), expanded);
            fz_drop_page(ctx, &page->super); page = nullptr;
        }
        pdf_write_options save = pdf_default_write_options;
        save.do_garbage = 1;
        pdf_save_document(ctx, doc, output, &save);
        ok = true;
    }
    fz_always(ctx) {
        pdf_drop_obj(ctx, contentsObj);
        pdf_drop_obj(ctx, form);
        pdf_drop_obj(ctx, formDict);
        pdf_drop_obj(ctx, pageResources);
        pdf_drop_obj(ctx, xobjects);
        fz_drop_buffer(ctx, drawn);
        fz_drop_buffer(ctx, original);
        fz_drop_stream(ctx, inputStream);
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        std::snprintf(message, sizeof(message), "%s", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    if (error) {
        if (!ok) *error = message;
        else error->clear();
    }
    return ok;
}

#endif  // PDFFIX_HAVE_MUPDF

}  // namespace

const char* bleedModeName(BleedMode mode) {
    switch (mode) {
        case BleedMode::Mirror: return "Mirror edges";
        case BleedMode::ExtendEdges: return "Extend edge colors";
        case BleedMode::ScaleArtwork: return "Scale artwork";
    }
    return "?";
}

bool bleedModeFromName(const std::string& name, BleedMode* out) {
    std::string key;
    for (char c : name) key.push_back(static_cast<char>(std::tolower(
        static_cast<unsigned char>(c))));
    if (key == "mirror" || key == "mirror edges") { *out = BleedMode::Mirror; return true; }
    if (key == "extend" || key == "extend edge colors" || key == "extendedges") {
        *out = BleedMode::ExtendEdges;
        return true;
    }
    if (key == "scale" || key == "scale artwork" || key == "scaleartwork") {
        *out = BleedMode::ScaleArtwork;
        return true;
    }
    return false;
}

std::string bleedVerificationNote(BleedMode mode) {
    switch (mode) {
        case BleedMode::Mirror:
            return "Re-opened the output: boxes re-read, 0% inside-trim plates, every "
                   "mirrored strip equals the flipped inside strip, preflight clean, "
                   "spot names unchanged.";
        case BleedMode::ExtendEdges:
            return "Re-opened the output: boxes re-read, 0% inside-trim plates, bleed "
                   "strips filled with the detected flat colors, preflight clean, "
                   "spot names unchanged.";
        case BleedMode::ScaleArtwork:
            return "Re-opened the output: boxes re-read, the scaled background covers the "
                   "bleed box, preflight clean, spot names unchanged. The trim content is "
                   "scaled by design and was not plate-compared.";
    }
    return {};
}

int BleedPlan::fixCount() const {
    int n = 0;
    for (const BleedPageDecision& d : pages) n += d.fix ? 1 : 0;
    return n;
}

int BleedPlan::skipCount() const {
    int n = 0;
    for (const BleedPageDecision& d : pages) n += d.fix ? 0 : 1;
    return n;
}

bool planBleed(const std::string& input, const PreflightProfile& profile,
               BleedMode mode, BleedPlan* plan, std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (!plan) return fail("Missing result plan.");
    *plan = {};
    const float amount = profile.limits.minBleedPt;
    if (!(amount > 0.f))
        return fail("The active profile has no minimum bleed, so no bleed can be added.");
    plan->mode = mode;
    plan->amountPt = amount;
#if !PDFFIX_HAVE_MUPDF
    (void)input;
    return fail("Adding bleed requires MuPDF.");
#else
    auto skip = [&](int page, const std::string& why) {
        BleedPageDecision d;
        d.page = page;
        d.fix = false;
        d.reason = pagePrefix(page) + why;
        plan->pages.push_back(std::move(d));
    };
    std::vector<PageRawFacts> facts;
    if (!readPageRawFacts(input.c_str(), &facts, error)) return false;
    PdfSeparationEngine engine;
    if (!engine.loadDocument(input, error)) return false;
    const int pages = engine.pageCount();
    if (static_cast<int>(facts.size()) != pages)
        return fail("The document page count is inconsistent.");
    for (int i = 0; i < pages; ++i) {
        PageGeometry g;
        if (!engine.pageGeometry(i, &g, error)) return false;
        if (!g.available) {
            skip(i, "the page boxes could not be read");
            continue;
        }
        if (!g.hasTrim) {
            skip(i, "no TrimBox; a trim cannot be inferred");
            continue;
        }
        const float* t = g.trim;
        if (2.f * amount >= std::min(t[2] - t[0], t[3] - t[1])) {
            skip(i, "the bleed amount does not fit the trim size");
            continue;
        }
        PageObjects objects;
        if (!engine.scanObjects(i, &objects, error)) return false;
        if (objects.truncated) {
            skip(i, "the object scan is incomplete; the content cannot be rewritten safely");
            continue;
        }
        std::vector<const PageObject*> painted;
        for (const PageObject& o : objects.objects)
            if (paints(o)) painted.push_back(&o);
        if (painted.empty()) {
            skip(i, "no painted artwork; there is nothing to bleed");
            continue;
        }
        const auto& raw = facts[static_cast<size_t>(i)];
        if (raw.annots) {
            skip(i, "the page has annotations; they are not part of the page content "
                    "and would be clipped or misplaced by the new boxes");
            continue;
        }
        if (raw.pageGroup) {
            skip(i, "the page has a page-level transparency group; wrapping the content "
                    "could change its compositing");
            continue;
        }
        // Already enough bleed: a sufficient BleedBox and no missing-bleed finding
        // means the page needs no work, regardless of artwork already in the bleed.
        const bool missingFinding = [&] {
            for (const PreflightFinding& f : runPreflight(objects, profile, &g))
                if (f.code == "bleed-missing") return true;
            return false;
        }();
        if (g.hasBleed && bleedExtent(t, g.bleed) >= amount - 0.05f && !missingFinding) {
            char value[32];
            std::snprintf(value, sizeof(value), "%.1f", bleedExtent(t, g.bleed) * 25.4f / 72.f);
            skip(i, std::string("the BleedBox already extends about ") + value +
                    " mm beyond the trim and no artwork is missing bleed");
            continue;
        }
        // Existing partial bleed: mirrored or filled strips would double artwork
        // that already reaches past a trim edge.
        bool partial = false;
        for (const PageObject* o : painted) {
            const char* which = nullptr;
            float beyond = 0.f;
            if (o->x0 < t[0] - kEps) { which = "left"; beyond = t[0] - o->x0; }
            else if (o->x1 > t[2] + kEps) { which = "right"; beyond = o->x1 - t[2]; }
            else if (o->y0 < t[1] - kEps) { which = "bottom"; beyond = t[1] - o->y0; }
            else if (o->y1 > t[3] + kEps) { which = "top"; beyond = o->y1 - t[3]; }
            if (which) {
                char value[32];
                std::snprintf(value, sizeof(value), "%.1f", beyond);
                skip(i, std::string("artwork already extends ") + value +
                        " pt past the " + which +
                        " trim edge; adding bleed would double it");
                partial = true;
                break;
            }
        }
        if (partial) continue;
        if (mode == BleedMode::ExtendEdges) {
            BleedPageDecision d;
            d.page = i;
            bool allFlat = true;
            std::string problems;
            for (int edge = 0; edge < 4; ++edge) {
                const StripCheck check = checkEdgeColor(engine, i, g, edge, amount);
                if (check.flat) {
                    for (int k = 0; k < 4; ++k) d.edgeColors[edge][k] = check.cmyk[k];
                } else {
                    allFlat = false;
                    if (!problems.empty()) problems += "; ";
                    problems += check.problem;
                }
            }
            if (!allFlat) {
                skip(i, "extend-edges needs one flat process color along every edge (" +
                        problems + ")");
                continue;
            }
            d.fix = true;
            plan->pages.push_back(std::move(d));
            continue;
        }
        if (mode == BleedMode::ScaleArtwork) {
            if (painted.size() != 1) {
                skip(i, "scale artwork needs exactly one painted background and nothing "
                        "else on the page; this page has " +
                        std::to_string(painted.size()) + " painted objects");
                continue;
            }
            const PageObject& bg = *painted[0];
            const bool background = bg.kind == ObjKind::Image ||
                (bg.kind == ObjKind::Path && bg.fill.present && !bg.stroke.present);
            if (!background) {
                skip(i, "scale artwork needs a full-bleed image or filled rectangle as "
                        "the only painted object");
                continue;
            }
            if (bg.x0 > t[0] + kEps || bg.y0 > t[1] + kEps ||
                bg.x1 < t[2] - kEps || bg.y1 < t[3] - kEps) {
                skip(i, "the background does not cover the whole TrimBox");
                continue;
            }
        }
        BleedPageDecision d;
        d.page = i;
        d.fix = true;
        plan->pages.push_back(std::move(d));
    }
    if (error) error->clear();
    return true;
#endif
}

bool writeBleed(const std::string& input, const std::string& output, const BleedPlan& plan,
                std::string* error) {
#if !PDFFIX_HAVE_MUPDF
    (void)input; (void)output; (void)plan;
    if (error) *error = "Adding bleed requires MuPDF.";
    return false;
#else
    return writeBleedInternal(input.c_str(), output.c_str(), plan, error);
#endif
}

bool verifyBleedOutput(const std::string& original, const std::string& output,
                       const PreflightProfile& profile, const BleedPlan& plan,
                       std::string* error) {
#if !PDFFIX_HAVE_MUPDF
    (void)original; (void)output; (void)profile; (void)plan;
    if (error) *error = "Adding bleed requires MuPDF.";
    return false;
#else
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    const BleedMode mode = plan.mode;
    const float amountPt = plan.amountPt;
    PdfSeparationEngine before, after;
    if (!before.loadDocument(original, error) || !after.loadDocument(output, error))
        return fail(error && !error->empty() ? *error : "Cannot re-open the saved PDF.");
    if (before.pageCount() != after.pageCount())
        return fail("The saved PDF has a different page count.");
    std::vector<RawBoxes> boxesBefore, boxesAfter;
    if (!readRawBoxes(original.c_str(), &boxesBefore, error) ||
        !readRawBoxes(output.c_str(), &boxesAfter, error))
        return fail(error && !error->empty() ? *error : "Cannot re-read the page boxes.");
    std::set<int> fixed;
    for (const BleedPageDecision& d : plan.pages)
        if (d.fix) fixed.insert(d.page);
    for (int i = 0; i < after.pageCount(); ++i) {
        const RawBoxes& was = boxesBefore[static_cast<size_t>(i)];
        const RawBoxes& now = boxesAfter[static_cast<size_t>(i)];
        if (!fixed.count(i)) {
            if (was.rotate != now.rotate || !boxesClose(was.media, now.media, kBoxTol) ||
                !boxesClose(was.crop, now.crop, kBoxTol) ||
                !boxesClose(was.trim, now.trim, kBoxTol) ||
                was.hasBleed != now.hasBleed ||
                (was.hasBleed && !boxesClose(was.bleed, now.bleed, kBoxTol)))
                return fail(pagePrefix(i) + "the page should have been skipped but its boxes changed");
            continue;
        }
        // Fixed page: boxes, spot names, preflight, plates.
        if (was.rotate != now.rotate)
            return fail(pagePrefix(i) + "the page rotation changed");
        if (!was.hasTrim || !boxesClose(was.trim, now.trim, kBoxTol))
            return fail(pagePrefix(i) + "the TrimBox changed");
        if (!now.hasBleed)
            return fail(pagePrefix(i) + "the BleedBox is missing");
        const float expected[4] = {was.trim[0] - amountPt, was.trim[1] - amountPt,
                                   was.trim[2] + amountPt, was.trim[3] + amountPt};
        if (!boxesClose(now.bleed, expected, kBoxTol))
            return fail(pagePrefix(i) + "the BleedBox is not the TrimBox plus the bleed amount");
        // The MediaBox must enclose the bleed box and never shrink below the original.
        const float enclose[4] = {std::min(expected[0], was.media[0]),
                                  std::min(expected[1], was.media[1]),
                                  std::max(expected[2], was.media[2]),
                                  std::max(expected[3], was.media[3])};
        if (now.media[0] > enclose[0] + kBoxTol || now.media[1] > enclose[1] + kBoxTol ||
            now.media[2] < enclose[2] - kBoxTol || now.media[3] < enclose[3] - kBoxTol)
            return fail(pagePrefix(i) + "the MediaBox does not enclose the bleed box");
        if (!boxesClose(now.crop, now.media, kBoxTol))
            return fail(pagePrefix(i) + "the CropBox does not match the MediaBox");
        PageGeometry gBefore, gAfter;
        std::string problem;
        if (!before.pageGeometry(i, &gBefore, &problem) ||
            !after.pageGeometry(i, &gAfter, &problem))
            return fail(pagePrefix(i) + problem);
        std::vector<std::string> spotsBefore = gBefore.spotNames, spotsAfter = gAfter.spotNames;
        std::sort(spotsBefore.begin(), spotsBefore.end());
        std::sort(spotsAfter.begin(), spotsAfter.end());
        if (spotsBefore != spotsAfter)
            return fail(pagePrefix(i) + "the spot plate names changed");
        PageObjects newObjects;
        if (!after.scanObjects(i, &newObjects, &problem) || newObjects.truncated)
            return fail(pagePrefix(i) +
                        (problem.empty() ? "the object scan of the output is incomplete" : problem));
        bool bleedFinding = false;
        for (const PreflightFinding& f : runPreflight(newObjects, profile, &gAfter))
            if (f.code == "bleed-missing" || f.code == "bleed-box-small") bleedFinding = true;
        if (bleedFinding)
            return fail(pagePrefix(i) + "re-run preflight still reports bleed findings");
        if (mode == BleedMode::ScaleArtwork) {
            std::vector<const PageObject*> painted;
            for (const PageObject& o : newObjects.objects)
                if (paints(o)) painted.push_back(&o);
            if (painted.size() != 1) {
                char detail[256] = {};
                std::snprintf(detail, sizeof(detail),
                              "the scaled page does not have exactly one painted object "
                              "(scan found %d objects, %d painted)",
                              static_cast<int>(newObjects.objects.size()),
                              static_cast<int>(painted.size()));
                return fail(pagePrefix(i) + detail);
            }
            const PageObject& bg = *painted[0];
            if (bg.x0 > gAfter.bleed[0] + kEps || bg.y0 > gAfter.bleed[1] + kEps ||
                bg.x1 < gAfter.bleed[2] - kEps || bg.y1 < gAfter.bleed[3] - kEps)
                return fail(pagePrefix(i) + "the scaled background does not cover the bleed box");
            continue;
        }
        constexpr float scale = 2.f;
        PageSeparation a, b;
        if (!before.extractRegion(i, gBefore.trim[0], gBefore.trim[1], gBefore.trim[2],
                                  gBefore.trim[3], scale, &a, &problem) ||
            !after.extractRegion(i, gAfter.trim[0], gAfter.trim[1], gAfter.trim[2],
                                 gAfter.trim[3], scale, &b, &problem))
            return fail(pagePrefix(i) + problem);
        const int w = std::min(a.widthPx, b.widthPx);
        const int h = std::min(a.heightPx, b.heightPx);
        const PlaneComparison inside =
            comparePlateRegions(a, {0, 0, w, h}, b, {0, 0, w, h}, 0);
        if (!inside.comparable || inside.worstDiffPercent != 0.f)
            return fail(pagePrefix(i) + "the inside-trim plates changed (worst plate " +
                        inside.worstPlane + ")");
        if (mode == BleedMode::Mirror || mode == BleedMode::ExtendEdges) {
            PageSeparation render;
            if (!after.extractRegion(i, 0.f, 0.f, gAfter.cropWidthPt, gAfter.cropHeightPt,
                                     scale, &render, &problem))
                return fail(pagePrefix(i) + problem);
            if (mode == BleedMode::Mirror) {
                // 2% differing pixels absorbs the sub-pixel antialiasing of exactly
                // mirrored glyph edges (measured 0.44-0.66% on the fixtures); a
                // misplaced or unflipped mirror would differ by orders of magnitude.
                const std::string strips = mirroredStripProblem(render, gAfter, 2.f);
                if (!strips.empty()) return fail(pagePrefix(i) + strips);
            } else {
                const BleedPageDecision* decision = nullptr;
                for (const BleedPageDecision& d : plan.pages)
                    if (d.page == i) decision = &d;
                if (!decision)
                    return fail(pagePrefix(i) + "the plan has no decision for this page");
                const std::string strips = filledStripProblem(render, gAfter, *decision);
                if (!strips.empty()) return fail(pagePrefix(i) + strips);
            }
        }
    }
    if (error) error->clear();
    return true;
#endif
}

bool applyBleed(const std::string& input, const std::string& output,
                const PreflightProfile& profile, BleedMode mode,
                FixupCount* report, std::string* error) {
    return applyBleed(input, output, profile, mode, {}, nullptr, nullptr, report, nullptr, error);
}

bool applyBleed(const std::string& input, const std::string& output,
                const PreflightProfile& profile, BleedMode mode,
                const CancellationToken& cancel,
                const std::shared_ptr<pexport::IFileOps>& ops,
                const pexport::FileStat* expectedSource,
                FixupCount* report,
                PdfPublishResult* publishResult,
                std::string* error) {
    namespace fs = std::filesystem;
    if (publishResult) *publishResult = PdfPublishResult();
    if (!report) {
        if (publishResult) {
            publishResult->status = PdfPublishStatus::InvalidInput;
            publishResult->error = "Missing result report.";
        }
        if (error) *error = "Missing result report.";
        return false;
    }
    if (input.empty() || output.empty()) {
        if (publishResult) {
            publishResult->status = PdfPublishStatus::InvalidInput;
            publishResult->error = "Input and output are required.";
        }
        if (error) *error = "Input and output are required.";
        return false;
    }

    BleedPlan plan;
    FixupCount entry{"bleed"};
    std::vector<int> fixedPages;

    auto generateFn = [&](const std::string& stagedPath, std::string* genError) -> bool {
        if (!planBleed(input, profile, mode, &plan, genError)) return false;
        if (cancel.isCancellationRequested()) {
            if (genError) *genError = "Bleed generation cancelled.";
            return false;
        }
        entry = FixupCount{"bleed"};
        entry.willChange = plan.fixCount();
        entry.skipped = plan.skipCount();
        for (const BleedPageDecision& d : plan.pages) {
            if (!d.fix) entry.reasons.push_back(d.reason);
            else fixedPages.push_back(d.page);
        }
        if (plan.fixCount() == 0) {
            std::error_code ec;
            fs::copy_file(fs::u8path(input), fs::u8path(stagedPath), fs::copy_options::overwrite_existing, ec);
            if (ec) {
                if (genError) *genError = "Could not stage the output PDF.";
                return false;
            }
            return true;
        }
        std::string problem;
        if (!writeBleed(input, stagedPath, plan, &problem)) {
            if (genError) *genError = problem.empty() ? "The bleed rewrite failed." : problem;
            return false;
        }
        return true;
    };

    auto verifyFn = [&](const std::string& stagedPath, std::string* verifyError) -> bool {
        if (plan.fixCount() == 0) {
            PdfSeparationEngine check;
            std::string problem;
            if (!check.loadDocument(stagedPath, &problem)) {
                if (verifyError) {
                    *verifyError = problem.empty() ? "The staged output could not be re-opened." : problem;
                }
                return false;
            }
            entry.changed = 0;
            entry.verified = true;
            entry.verification = plan.skipCount()
                ? "No page needed bleed; every page was skipped (see reasons)."
                : "The document has no pages to bleed.";
            return true;
        }
        std::string problem;
        if (!verifyBleedOutput(input, stagedPath, profile, plan, &problem)) {
            if (verifyError) *verifyError = problem.empty() ? "The bleed verification failed." : problem;
            return false;
        }
        entry.changed = static_cast<int>(fixedPages.size());
        entry.verified = true;
        entry.verification = bleedVerificationNote(mode);
        return true;
    };

    const bool ok = publishVerifiedPdf(input, output, "bleed", expectedSource, cancel, ops,
                                       generateFn, verifyFn, publishResult, error);
    if (ok) *report = std::move(entry);
    return ok;
}

}  // namespace pdffix
