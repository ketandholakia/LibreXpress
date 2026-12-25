#include "WhitePlate.h"

#include "BarcodeCheck.h"
#include "MupdfContext.h"
#include "PdfCompare.h"
#include "PdfSeparationEngine.h"
#include "StepRepeat.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <locale>
#include <new>
#include <set>
#include <sstream>
#include <stdexcept>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#endif

namespace pdffix {

#if !PDFFIX_HAVE_MUPDF

std::string recordedWhitePlateInk(const std::string&, int) { return {}; }

bool planWhitePlate(const std::string&, const WhitePlateOptions&, const CancellationToken&,
                    const std::function<void(double)>&, WhitePlatePlan*, std::string* error) {
    if (error) *error = "The white plate requires MuPDF.";
    return false;
}

bool writeWhitePlate(const std::string&, const std::string&, const WhitePlateOptions&, const WhitePlatePlan&,
                     const pexport::FileStat*, const CancellationToken&, const std::function<void(double)>&,
                     PdfPublishResult* result, std::string* error, const std::shared_ptr<pexport::IFileOps>&) {
    if (result) *result = {};
    if (error) *error = "The white plate requires MuPDF.";
    return false;
}

bool checkWhitePlate(const std::string&, const std::string&, const WhitePlateOptions&, const WhitePlatePlan&,
                     const CancellationToken&, const std::function<void(double)>&, std::string* error) {
    if (error) *error = "The white plate requires MuPDF.";
    return false;
}

#else

namespace {

constexpr double kMmPerPt = 25.4 / 72.0;
constexpr double kPtPerMm = 72.0 / 25.4;
constexpr double kContourTolerancePx = 0.71;  // spec 5.5.5: <= 0.015 mm at 1200 ppi
constexpr int kMaxStripTilePx = 3800;         // extractRegionKeepingPage allows up to 4096
constexpr double kCheckPpi = 300.0;
constexpr int kMaxWhiteDiffLevels = 90;       // spec 5.7.3
constexpr double kMaxShrinkErrorMm = 0.03;    // spec 5.7.5

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

template <class F>
void guarded(fz_context* ctx, F f) {
    char message[256] = {};
    bool failed = false;
    fz_try(ctx) { f(); }
    fz_catch(ctx) {
        std::snprintf(message, sizeof(message), "%s", fz_convert_error(ctx, nullptr));
        failed = true;
    }
    if (failed) throw Failure(message);
}

std::string toLowerAscii(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool hasWhiteWord(const std::string& name) {
    const std::string lower = toLowerAscii(name);
    return lower.find("white") != std::string::npos || lower.find("weiss") != std::string::npos ||
           lower.find("blanc") != std::string::npos;
}

bool isReservedInkName(const std::string& name) {
    const std::string lower = toLowerAscii(name);
    return lower == "all" || lower == "none" || lower == "cyan" || lower == "magenta" ||
           lower == "yellow" || lower == "black";
}

bool isNameDisabled(const WhitePlateOptions& o, const InkPlane& plane) {
    const std::string title = layoutInkTitle({plane.kind, plane.name, plane.rgb});
    const std::string lowerTitle = toLowerAscii(title);
    const std::string lowerName = toLowerAscii(plane.name);
    for (const auto& dis : o.disabledInks) {
        const std::string ld = toLowerAscii(dis);
        if (ld == lowerTitle || (!lowerName.empty() && ld == lowerName)) return true;
    }
    return false;
}

struct Matrix {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Matrix inverse() const {
        const double det = a * d - b * c;
        return {d / det, -b / det, -c / det, a / det, (c * f - d * e) / det, (b * e - a * f) / det};
    }
    std::pair<double, double> apply(double x, double y) const { return {a * x + c * y + e, b * x + d * y + f}; }
};

struct OpenPdf {
    fz_context* ctx = nullptr;
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    Matrix toView;
    double widthPt = 0, heightPt = 0;
    fz_rect viewRect{};

    OpenPdf(const std::string& path, int pageIndex) {
        ctx = newMupdfContext(FZ_STORE_DEFAULT);
        if (!ctx) throw Failure("Could not create a MuPDF context.");
        try {
            guarded(ctx, [&] {
                fz_register_document_handlers(ctx);
                doc = pdf_open_document(ctx, path.c_str());
                if (pdf_needs_password(ctx, doc)) fz_throw(ctx, FZ_ERROR_ARGUMENT, "The PDF needs a password.");
                if (pageIndex < 0 || pageIndex >= pdf_count_pages(ctx, doc))
                    fz_throw(ctx, FZ_ERROR_ARGUMENT, "The page does not exist.");
                page = pdf_load_page(ctx, doc, pageIndex);
                fz_rect visible;
                fz_matrix m;
                pdf_page_transform(ctx, page, &visible, &m);
                viewRect = fz_transform_rect(visible, m);
                toView = {m.a, m.b, m.c, m.d, m.e, m.f};
                widthPt = viewRect.x1 - viewRect.x0;
                heightPt = viewRect.y1 - viewRect.y0;
            });
        } catch (...) {
            close();
            throw;
        }
    }
    ~OpenPdf() { close(); }
    OpenPdf(const OpenPdf&) = delete;
    OpenPdf& operator=(const OpenPdf&) = delete;

private:
    void close() {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
        if (ctx) fz_drop_context(ctx);
        page = nullptr;
        doc = nullptr;
        ctx = nullptr;
    }
};

std::string readWhiteMark(fz_context* ctx, pdf_obj* pageObj) {
    std::string out;
    guarded(ctx, [&] {
        pdf_obj* name = pdf_dict_getp(ctx, pageObj, "PieceInfo/LibreXpress/Private/WhitePlate/InkName");
        if (pdf_is_string(ctx, name)) out = pdf_to_str_buf(ctx, name);
    });
    return out;
}

/** Recognises LibreXpress step-and-repeat layouts without modifying what StepRepeat.cpp writes (MD-01). */
bool isStepRepeatLayout(fz_context* ctx, pdf_obj* pageObj) {
    bool isLayout = false;
    guarded(ctx, [&] {
        pdf_obj* hf = pdf_dict_getp(ctx, pageObj, "PieceInfo/LibreXpress/Private/HeightFactor");
        if (pdf_is_number(ctx, hf)) {
            isLayout = true;
            return;
        }
        pdf_obj* sr = pdf_dict_getp(ctx, pageObj, "PieceInfo/LibreXpress/Private/StepRepeat");
        if (sr != nullptr) {
            isLayout = true;
            return;
        }
        // Unmarked step-and-repeat layout: XObject/Label is a Form drawn 2 or more times on the page.
        // A layout with a single copy is allowed.
        pdf_obj* res = pdf_dict_get_inheritable(ctx, pageObj, PDF_NAME(Resources));
        pdf_obj* xobjs = pdf_dict_get(ctx, res, PDF_NAME(XObject));
        if (!pdf_is_dict(ctx, xobjs) || pdf_dict_len(ctx, xobjs) != 1) return;
        pdf_obj* label = pdf_dict_gets(ctx, xobjs, "Label");
        if (!label || !pdf_name_eq(ctx, pdf_dict_get(ctx, label, PDF_NAME(Subtype)), PDF_NAME(Form))) return;
        pdf_obj* contents = pdf_dict_get(ctx, pageObj, PDF_NAME(Contents));
        if (!pdf_is_stream(ctx, contents)) return;
        fz_buffer* buf = pdf_load_stream(ctx, contents);
        if (!buf) return;
        fz_try(ctx) {
            const char* data = reinterpret_cast<const char*>(buf->data);
            const std::string text(data, buf->len);
            size_t pos = 0;
            int count = 0;
            while ((pos = text.find("/Label Do", pos)) != std::string::npos) {
                ++count;
                pos += 9;
                if (count >= 2) {
                    isLayout = true;
                    break;
                }
            }
        }
        fz_always(ctx) fz_drop_buffer(ctx, buf);
        fz_catch(ctx) fz_rethrow(ctx);
    });
    return isLayout;
}

bool isCmykGroupCs(fz_context* ctx, pdf_obj* cs) {
    if (!cs) return true;  // inherited
    if (pdf_name_eq(ctx, cs, PDF_NAME(DeviceCMYK))) return true;
    if (pdf_is_array(ctx, cs) && pdf_array_len(ctx, cs) >= 2) {
        pdf_obj* kind = pdf_array_get(ctx, cs, 0);
        if (pdf_name_eq(ctx, kind, PDF_NAME(ICCBased))) {
            pdf_obj* icc = pdf_array_get(ctx, cs, 1);
            return pdf_to_int(ctx, pdf_dict_get(ctx, icc, PDF_NAME(N))) == 4;
        }
    }
    return false;
}

/** True ONLY if the page-level transparency group explicitly blends in a non-CMYK colour space. */
bool hasNonCmykTransparencyGroup(OpenPdf& pdf) {
    fz_context* ctx = pdf.ctx;
    bool bad = false;
    guarded(ctx, [&] {
        pdf_obj* pg = pdf_dict_get(ctx, pdf.page->obj, PDF_NAME(Group));
        if (pg && pdf_name_eq(ctx, pdf_dict_get(ctx, pg, PDF_NAME(S)), PDF_NAME(Transparency))) {
            pdf_obj* cs = pdf_dict_get(ctx, pg, PDF_NAME(CS));
            if (cs && !isCmykGroupCs(ctx, cs)) bad = true;
        }
    });
    return bad;
}

void refuseInvalidPage(OpenPdf& pdf, const WhitePlateOptions& o, const double area[4]) {
    const std::string existing = readWhiteMark(pdf.ctx, pdf.page->obj);
    if (!existing.empty())
        throw Failure("This page already has a white plate (\"" + existing + "\"). Start from the original label.");
    if (isStepRepeatLayout(pdf.ctx, pdf.page->obj))
        throw Failure("Make the white plate before step and repeat. A step and repeat layout cannot get a white plate.");
    if (hasNonCmykTransparencyGroup(pdf))
        throw Failure("The white plate cannot be added: the page does not blend its colours in CMYK, so other plates would change.");

    std::vector<std::string> visWarnings;
    std::string visError;
    if (!PdfSeparationEngine::detectPrintVisibilityLimitations(pdf.ctx, pdf.doc, o.pageIndex, &visWarnings, &visError))
        throw Failure(visError.empty() ? "Print visibility of the layers cannot be determined." : visError);
    if (!visWarnings.empty()) throw Failure(visWarnings.front());

    const fz_rect box = fz_make_rect(static_cast<float>(area[0]), static_cast<float>(area[1]),
                                     static_cast<float>(area[2]), static_cast<float>(area[3]));
    bool annotation = false, damaged = false;
    guarded(pdf.ctx, [&] {
        const auto prints = [&](pdf_annot* annot) {
            const int flags = pdf_annot_flags(pdf.ctx, annot);
            if (!(flags & PDF_ANNOT_IS_PRINT) || (flags & (PDF_ANNOT_IS_HIDDEN | PDF_ANNOT_IS_INVISIBLE)) ||
                pdf_annot_type(pdf.ctx, annot) == PDF_ANNOT_POPUP)
                return false;
            return !fz_is_empty_rect(fz_intersect_rect(pdf_bound_annot(pdf.ctx, annot), box));
        };
        for (pdf_annot* a = pdf_first_annot(pdf.ctx, pdf.page); a; a = pdf_next_annot(pdf.ctx, a))
            annotation |= prints(a);
        for (pdf_annot* a = pdf_first_widget(pdf.ctx, pdf.page); a; a = pdf_next_widget(pdf.ctx, a))
            annotation |= prints(a);

        fz_rect sinkBox = box;
        fz_device* sink = fz_new_bbox_device(pdf.ctx, &sinkBox);
        fz_try(pdf.ctx) {
            fz_cookie cookie = {};
            pdf_run_page_contents_with_usage(pdf.ctx, pdf.page, sink, fz_identity, "Print", &cookie);
            fz_close_device(pdf.ctx, sink);
            damaged = cookie.errors + cookie.incomplete > 0;
        }
        fz_always(pdf.ctx) fz_drop_device(pdf.ctx, sink);
        fz_catch(pdf.ctx) fz_rethrow(pdf.ctx);
    });
    if (damaged) throw Failure("Part of the page content is damaged and could not be drawn.");
    if (annotation)
        throw Failure("An annotation or form field that prints touches the label area.");
}

// ---- painted-coverage device (spec 5.2: detect white objects) ----------------------------------------------

struct PaintMaskDevice {
    fz_device super;
    fz_device* inner;
    fz_colorspace* gray;
    int groupStack[64];  // 1 if blend mode hides white (Multiply, Darken, ColorBurn)
    int groupDepth;
    int outW;
    int outH;
};

static const float kSolidBlack[1] = {0.f};

bool whiteHiddenByBlend(const PaintMaskDevice* d) {
    return d->groupDepth > 0 && d->groupStack[d->groupDepth - 1] != 0;
}

bool blendModeHidesWhite(int blendmode) {
    return blendmode == FZ_BLEND_MULTIPLY || blendmode == FZ_BLEND_DARKEN || blendmode == FZ_BLEND_COLOR_BURN;
}

void pmFillPath(fz_context* ctx, fz_device* dev, const fz_path* path, int even_odd, fz_matrix ctm,
                fz_colorspace*, const float*, float alpha, fz_color_params) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    if (whiteHiddenByBlend(d) || alpha <= 0.f) return;
    fz_fill_path(ctx, d->inner, path, even_odd, ctm, d->gray, kSolidBlack, 1.f, fz_default_color_params);
}

void pmStrokePath(fz_context* ctx, fz_device* dev, const fz_path* path, const fz_stroke_state* stroke, fz_matrix ctm,
                  fz_colorspace*, const float*, float alpha, fz_color_params) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    if (whiteHiddenByBlend(d) || alpha <= 0.f) return;
    fz_stroke_path(ctx, d->inner, path, stroke, ctm, d->gray, kSolidBlack, 1.f, fz_default_color_params);
}

void pmClipPath(fz_context* ctx, fz_device* dev, const fz_path* path, int even_odd, fz_matrix ctm, fz_rect scissor) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    fz_clip_path(ctx, d->inner, path, even_odd, ctm, scissor);
}

void pmClipStrokePath(fz_context* ctx, fz_device* dev, const fz_path* path, const fz_stroke_state* stroke,
                      fz_matrix ctm, fz_rect scissor) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    fz_clip_stroke_path(ctx, d->inner, path, stroke, ctm, scissor);
}

void pmFillText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix ctm,
                fz_colorspace*, const float*, float alpha, fz_color_params) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    if (whiteHiddenByBlend(d) || alpha <= 0.f) return;
    fz_fill_text(ctx, d->inner, text, ctm, d->gray, kSolidBlack, 1.f, fz_default_color_params);
}

void pmStrokeText(fz_context* ctx, fz_device* dev, const fz_text* text, const fz_stroke_state* stroke, fz_matrix ctm,
                  fz_colorspace*, const float*, float alpha, fz_color_params) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    if (whiteHiddenByBlend(d) || alpha <= 0.f) return;
    fz_stroke_text(ctx, d->inner, text, stroke, ctm, d->gray, kSolidBlack, 1.f, fz_default_color_params);
}

void pmClipText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix ctm, fz_rect scissor) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    fz_clip_text(ctx, d->inner, text, ctm, scissor);
}

void pmClipStrokeText(fz_context* ctx, fz_device* dev, const fz_text* text, const fz_stroke_state* stroke,
                      fz_matrix ctm, fz_rect scissor) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    fz_clip_stroke_text(ctx, d->inner, text, stroke, ctm, scissor);
}

void pmIgnoreText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix ctm) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    fz_ignore_text(ctx, d->inner, text, ctm);
}

/** Paints ONLY where the shading actually draws opaque pixels (handles radial shadings without Extend). */
void pmFillShade(fz_context* ctx, fz_device* dev, fz_shade* shade, fz_matrix ctm, float alpha, fz_color_params cp) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    if (whiteHiddenByBlend(d) || alpha <= 0.f) return;
    fz_rect b = fz_bound_shade(ctx, shade, ctm);
    b = fz_intersect_rect(b, fz_make_rect(0, 0, static_cast<float>(d->outW), static_cast<float>(d->outH)));
    if (fz_is_empty_rect(b)) return;
    fz_irect ib = fz_round_rect(b);
    if (fz_is_empty_irect(ib)) return;
    fz_pixmap* spix = fz_new_pixmap_with_bbox(ctx, fz_device_gray(ctx), ib, nullptr, 1);
    fz_try(ctx) {
        fz_clear_pixmap_with_value(ctx, spix, 0);
        fz_device* sdev = fz_new_draw_device(ctx, fz_identity, spix);
        fz_try(ctx) {
            fz_fill_shade(ctx, sdev, shade, ctm, alpha, cp);
            fz_close_device(ctx, sdev);
        }
        fz_always(ctx) fz_drop_device(ctx, sdev);
        fz_catch(ctx) fz_rethrow(ctx);
        // Convert alpha > 0 into a 1-bit image mask and paint solid black into d->inner.
        const int sw = spix->w, sh = spix->h;
        fz_pixmap* alphaPix = fz_new_pixmap(ctx, fz_device_gray(ctx), sw, sh, nullptr, 0);
        fz_try(ctx) {
            for (int y = 0; y < sh; ++y) {
                const uint8_t* src = spix->samples + static_cast<size_t>(y) * spix->stride;
                uint8_t* dst = alphaPix->samples + static_cast<size_t>(y) * alphaPix->stride;
                // In MuPDF image masks, 0 = painted and 255 = transparent.
                for (int x = 0; x < sw; ++x) dst[x] = src[x * 2 + 1] > 10 ? 0 : 255;
            }
            fz_image* img = fz_new_image_from_pixmap(ctx, alphaPix, nullptr);
            fz_try(ctx) {
                const fz_matrix im = fz_concat(fz_scale(static_cast<float>(sw), static_cast<float>(sh)),
                                               fz_translate(static_cast<float>(ib.x0), static_cast<float>(ib.y0)));
                fz_fill_image_mask(ctx, d->inner, img, im, d->gray, kSolidBlack, 1.f, fz_default_color_params);
            }
            fz_always(ctx) fz_drop_image(ctx, img);
            fz_catch(ctx) fz_rethrow(ctx);
        }
        fz_always(ctx) fz_drop_pixmap(ctx, alphaPix);
        fz_catch(ctx) fz_rethrow(ctx);
    }
    fz_always(ctx) fz_drop_pixmap(ctx, spix);
    fz_catch(ctx) fz_rethrow(ctx);
}

void pmFillImage(fz_context* ctx, fz_device* dev, fz_image*, fz_matrix ctm, float alpha, fz_color_params) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    if (whiteHiddenByBlend(d) || alpha <= 0.f) return;
    fz_path* path = fz_new_path(ctx);
    fz_try(ctx) {
        fz_moveto(ctx, path, 0, 0);
        fz_lineto(ctx, path, 1, 0);
        fz_lineto(ctx, path, 1, 1);
        fz_lineto(ctx, path, 0, 1);
        fz_closepath(ctx, path);
        fz_fill_path(ctx, d->inner, path, 0, ctm, d->gray, kSolidBlack, 1.f, fz_default_color_params);
    }
    fz_always(ctx) fz_drop_path(ctx, path);
    fz_catch(ctx) fz_rethrow(ctx);
}

void pmFillImageMask(fz_context* ctx, fz_device* dev, fz_image* image, fz_matrix ctm,
                     fz_colorspace*, const float*, float alpha, fz_color_params) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    if (whiteHiddenByBlend(d) || alpha <= 0.f) return;
    fz_fill_image_mask(ctx, d->inner, image, ctm, d->gray, kSolidBlack, 1.f, fz_default_color_params);
}

void pmClipImageMask(fz_context* ctx, fz_device* dev, fz_image* image, fz_matrix ctm, fz_rect scissor) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    fz_clip_image_mask(ctx, d->inner, image, ctm, scissor);
}

void pmPopClip(fz_context* ctx, fz_device* dev) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    fz_pop_clip(ctx, d->inner);
}

void pmBeginMask(fz_context* ctx, fz_device* dev, fz_rect area, int luminosity,
                 fz_colorspace* cs, const float* bc, fz_color_params cp) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    fz_begin_mask(ctx, d->inner, area, luminosity, cs, bc, cp);
}

void pmEndMask(fz_context* ctx, fz_device* dev, fz_function* transfer) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    if (d->inner->end_mask) d->inner->end_mask(ctx, d->inner, transfer);
}

void pmBeginGroup(fz_context* ctx, fz_device* dev, fz_rect area, fz_colorspace* cs,
                  int isolated, int knockout, int blendmode, float alpha) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    const int hidden = (whiteHiddenByBlend(d) || blendModeHidesWhite(blendmode)) ? 1 : 0;
    if (d->groupDepth < 64) d->groupStack[d->groupDepth++] = hidden;
    fz_begin_group(ctx, d->inner, area, cs, isolated, knockout, blendmode, alpha);
}

void pmEndGroup(fz_context* ctx, fz_device* dev) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    if (d->groupDepth > 0) --d->groupDepth;
    fz_end_group(ctx, d->inner);
}

void pmCloseDevice(fz_context* ctx, fz_device* dev) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    fz_close_device(ctx, d->inner);
}

void pmDropDevice(fz_context* ctx, fz_device* dev) {
    auto* d = reinterpret_cast<PaintMaskDevice*>(dev);
    fz_drop_device(ctx, d->inner);
}

void renderPaintedStrip(fz_context* ctx, fz_display_list* list, double x0, double y0, double scaleX, double scaleY,
                        int outW, int outH, BitMask* outMask, int dstX0, int dstY0) {
    fz_pixmap* pix = nullptr;
    fz_device* draw = nullptr;
    PaintMaskDevice* pm = nullptr;
    fz_var(pix);
    fz_var(draw);
    fz_var(pm);
    guarded(ctx, [&] {
        fz_try(ctx) {
            const fz_irect bbox = fz_make_irect(0, 0, outW, outH);
            pix = fz_new_pixmap_with_bbox(ctx, fz_device_gray(ctx), bbox, nullptr, 0);
            fz_clear_pixmap_with_value(ctx, pix, 255);
            draw = fz_new_draw_device(ctx, fz_identity, pix);
            pm = fz_new_derived_device(ctx, PaintMaskDevice);
            pm->inner = draw;
            draw = nullptr;
            pm->gray = fz_device_gray(ctx);
            pm->groupDepth = 0;
            pm->outW = outW;
            pm->outH = outH;
            pm->super.fill_path = pmFillPath;
            pm->super.stroke_path = pmStrokePath;
            pm->super.clip_path = pmClipPath;
            pm->super.clip_stroke_path = pmClipStrokePath;
            pm->super.fill_text = pmFillText;
            pm->super.stroke_text = pmStrokeText;
            pm->super.clip_text = pmClipText;
            pm->super.clip_stroke_text = pmClipStrokeText;
            pm->super.ignore_text = pmIgnoreText;
            pm->super.fill_shade = pmFillShade;
            pm->super.fill_image = pmFillImage;
            pm->super.fill_image_mask = pmFillImageMask;
            pm->super.clip_image_mask = pmClipImageMask;
            pm->super.pop_clip = pmPopClip;
            pm->super.begin_mask = pmBeginMask;
            pm->super.end_mask = pmEndMask;
            pm->super.begin_group = pmBeginGroup;
            pm->super.end_group = pmEndGroup;
            pm->super.close_device = pmCloseDevice;
            pm->super.drop_device = pmDropDevice;
            const fz_matrix ctm = fz_concat(fz_translate(static_cast<float>(-x0), static_cast<float>(-y0)),
                                            fz_scale(static_cast<float>(scaleX), static_cast<float>(scaleY)));
            fz_run_display_list(ctx, list, &pm->super, ctm, fz_make_rect(0, 0, static_cast<float>(outW), static_cast<float>(outH)), nullptr);
            fz_close_device(ctx, &pm->super);
        }
        fz_always(ctx) {
            fz_drop_device(ctx, &pm->super);
            fz_drop_device(ctx, draw);
        }
        fz_catch(ctx) {
            fz_drop_pixmap(ctx, pix);
            fz_rethrow(ctx);
        }
        const int cw = std::min(outW, outMask->width - dstX0);
        const int ch = std::min(outH, outMask->height - dstY0);
        for (int y = 0; y < ch; ++y) {
            const uint8_t* row = pix->samples + static_cast<size_t>(y) * pix->stride;
            for (int x = 0; x < cw; ++x) {
                if (row[x] < 245) outMask->set(dstX0 + x, dstY0 + y, true);
            }
        }
        fz_drop_pixmap(ctx, pix);
    });
}

std::string formatReal(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.4f", v);
    std::string out = buf;
    if (out.find('.') != std::string::npos) {
        while (!out.empty() && out.back() == '0') out.pop_back();
        if (!out.empty() && out.back() == '.') out.pop_back();
    }
    if (out == "-0" || out.empty()) out = "0";
    return out;
}

std::string uniqueResourceName(fz_context* ctx, pdf_obj* dict, const char* prefix) {
    for (int i = 0; i < 10000; ++i) {
        const std::string candidate = std::string(prefix) + std::to_string(i);
        if (!dict || !pdf_dict_gets(ctx, dict, candidate.c_str())) return candidate;
    }
    throw Failure("Could not allocate a unique PDF resource name.");
}

/** Always makes a private indirect copy of a dictionary so shared resources on other pages are never modified. */
pdf_obj* makePrivateSubdict(fz_context* ctx, pdf_document* doc, pdf_obj* parent, pdf_obj* key) {
    pdf_obj* existing = pdf_dict_get(ctx, parent, key);
    pdf_obj* copy = pdf_is_dict(ctx, existing) ? pdf_copy_dict(ctx, existing) : pdf_new_dict(ctx, doc, 2);
    pdf_obj* ref = pdf_add_object(ctx, doc, copy);
    pdf_drop_obj(ctx, copy);
    pdf_dict_put_drop(ctx, parent, key, ref);
    return pdf_dict_get(ctx, parent, key);
}

void writeWhiteMark(fz_context* ctx, pdf_document* doc, pdf_obj* pageObj, const WhitePlateOptions& o) {
    char now[32] = {};
    const std::time_t seconds = std::time(nullptr);
    if (const std::tm* utc = std::gmtime(&seconds)) std::strftime(now, sizeof(now), "D:%Y%m%d%H%M%SZ", utc);
    guarded(ctx, [&] {
        pdf_obj* pieceInfo = pdf_dict_get(ctx, pageObj, PDF_NAME(PieceInfo));
        if (!pdf_is_dict(ctx, pieceInfo)) {
            pieceInfo = pdf_new_dict(ctx, doc, 2);
            pdf_dict_put_drop(ctx, pageObj, PDF_NAME(PieceInfo), pieceInfo);
        }
        pdf_obj* lx = pdf_dict_gets(ctx, pieceInfo, "LibreXpress");
        if (!pdf_is_dict(ctx, lx)) {
            lx = pdf_new_dict(ctx, doc, 2);
            pdf_dict_puts_drop(ctx, pieceInfo, "LibreXpress", lx);
        }
        if (now[0]) pdf_dict_puts_drop(ctx, lx, "LastModified", pdf_new_text_string(ctx, now));
        pdf_obj* priv = pdf_dict_get(ctx, lx, PDF_NAME(Private));
        if (!pdf_is_dict(ctx, priv)) {
            priv = pdf_new_dict(ctx, doc, 4);
            pdf_dict_put_drop(ctx, lx, PDF_NAME(Private), priv);
        }
        pdf_obj* wp = pdf_new_dict(ctx, doc, 4);
        pdf_dict_puts_drop(ctx, wp, "InkName", pdf_new_text_string(ctx, o.inkName.c_str()));
        pdf_dict_puts_drop(ctx, wp, "ShrinkMm", pdf_new_real(ctx, static_cast<float>(o.shrinkMm)));
        pdf_dict_puts_drop(ctx, wp, "Mode", pdf_new_text_string(ctx, o.mode == WhitePlateOptions::Mode::WholeLabelArea ? "whole" : "artwork"));
        pdf_dict_puts_drop(ctx, priv, "WhitePlate", wp);
    });
}

void wrapPageContentsWithSaveRestore(fz_context* ctx, pdf_document* doc, pdf_obj* pageObj, const std::string& whiteOps) {
    const bool drawWhiteLast = true;  // spec 5.5.2: drawing first lets artwork wipe it out
    guarded(ctx, [&] {
        pdf_obj* contents = pdf_dict_get(ctx, pageObj, PDF_NAME(Contents));
        pdf_obj* array = pdf_new_array(ctx, doc, 4);
        fz_try(ctx) {
            const auto addBytes = [&](const char* data, size_t len) {
                fz_buffer* buf = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char*>(data), len);
                pdf_obj* obj = nullptr;
                fz_try(ctx) obj = pdf_add_stream(ctx, doc, buf, nullptr, 0);
                fz_always(ctx) fz_drop_buffer(ctx, buf);
                fz_catch(ctx) fz_rethrow(ctx);
                pdf_array_push_drop(ctx, array, obj);
            };
            if (!drawWhiteLast) addBytes(whiteOps.data(), whiteOps.size());
            addBytes("q\n", 2);
            if (pdf_is_array(ctx, contents)) {
                const int n = pdf_array_len(ctx, contents);
                for (int i = 0; i < n; ++i) {
                    addBytes("\n", 1);
                    pdf_array_push(ctx, array, pdf_array_get(ctx, contents, i));
                }
            } else if (contents) {
                pdf_array_push(ctx, array, contents);
            }
            const std::string tail = drawWhiteLast ? ("\nQ\n" + whiteOps) : "\nQ\n";
            addBytes(tail.data(), tail.size());
            pdf_dict_put(ctx, pageObj, PDF_NAME(Contents), array);
        }
        fz_always(ctx) pdf_drop_obj(ctx, array);
        fz_catch(ctx) fz_rethrow(ctx);
    });
}

void addWhiteResources(fz_context* ctx, pdf_document* doc, pdf_obj* pageObj, const std::string& inkName,
                       std::string* outCsName, std::string* outGsName) {
    guarded(ctx, [&] {
        // Always copy Resources, ColorSpace, and ExtGState so shared dicts on other pages are untouched.
        pdf_obj* inherited = pdf_dict_get_inheritable(ctx, pageObj, PDF_NAME(Resources));
        pdf_obj* resCopy = pdf_is_dict(ctx, inherited) ? pdf_copy_dict(ctx, inherited) : pdf_new_dict(ctx, doc, 2);
        pdf_obj* resRef = pdf_add_object(ctx, doc, resCopy);
        pdf_drop_obj(ctx, resCopy);
        pdf_dict_put_drop(ctx, pageObj, PDF_NAME(Resources), resRef);
        pdf_obj* res = pdf_dict_get(ctx, pageObj, PDF_NAME(Resources));

        pdf_obj* csDict = makePrivateSubdict(ctx, doc, res, PDF_NAME(ColorSpace));
        *outCsName = uniqueResourceName(ctx, csDict, "LXWCS");
        pdf_obj* fn = pdf_new_dict(ctx, doc, 5);
        pdf_dict_put_int(ctx, fn, PDF_NAME(FunctionType), 2);
        pdf_obj* dom = pdf_new_array(ctx, doc, 2);
        pdf_array_push_real(ctx, dom, 0.f);
        pdf_array_push_real(ctx, dom, 1.f);
        pdf_dict_put_drop(ctx, fn, PDF_NAME(Domain), dom);
        pdf_obj* c0 = pdf_new_array(ctx, doc, 4);
        for (int i = 0; i < 4; ++i) pdf_array_push_real(ctx, c0, 0.f);
        pdf_dict_put_drop(ctx, fn, PDF_NAME(C0), c0);
        pdf_obj* c1 = pdf_new_array(ctx, doc, 4);
        pdf_array_push_real(ctx, c1, 0.15f);
        pdf_array_push_real(ctx, c1, 0.f);
        pdf_array_push_real(ctx, c1, 0.f);
        pdf_array_push_real(ctx, c1, 0.f);
        pdf_dict_put_drop(ctx, fn, PDF_NAME(C1), c1);
        pdf_dict_put_real(ctx, fn, PDF_NAME(N), 1.f);
        pdf_obj* fnRef = pdf_add_object(ctx, doc, fn);
        pdf_drop_obj(ctx, fn);

        pdf_obj* sep = pdf_new_array(ctx, doc, 4);
        pdf_array_push(ctx, sep, PDF_NAME(Separation));
        pdf_array_push_drop(ctx, sep, pdf_new_name(ctx, inkName.c_str()));
        pdf_array_push(ctx, sep, PDF_NAME(DeviceCMYK));
        pdf_array_push_drop(ctx, sep, fnRef);
        pdf_obj* sepRef = pdf_add_object(ctx, doc, sep);
        pdf_drop_obj(ctx, sep);
        pdf_dict_puts_drop(ctx, csDict, outCsName->c_str(), sepRef);

        pdf_obj* gsDict = makePrivateSubdict(ctx, doc, res, PDF_NAME(ExtGState));
        *outGsName = uniqueResourceName(ctx, gsDict, "LXWGS");
        pdf_obj* gs = pdf_new_dict(ctx, doc, 5);
        pdf_dict_put(ctx, gs, PDF_NAME(Type), PDF_NAME(ExtGState));
        pdf_dict_put_bool(ctx, gs, PDF_NAME(OP), 1);
        pdf_dict_put_bool(ctx, gs, PDF_NAME(op), 1);
        pdf_dict_put_int(ctx, gs, PDF_NAME(OPM), 1);
        pdf_dict_put(ctx, gs, PDF_NAME(BM), PDF_NAME(Normal));
        pdf_obj* gsRef = pdf_add_object(ctx, doc, gs);
        pdf_drop_obj(ctx, gs);
        pdf_dict_puts_drop(ctx, gsDict, outGsName->c_str(), gsRef);
    });
}

void writeWhitePdf(const std::string& input, const std::string& output, const WhitePlateOptions& o,
                   const WhitePlatePlan& plan) {
    OpenPdf pdf(input, o.pageIndex);
    std::string csName, gsName;
    addWhiteResources(pdf.ctx, pdf.doc, pdf.page->obj, o.inkName, &csName, &gsName);
    const Matrix toPdf = pdf.toView.inverse();

    std::ostringstream ops;
    ops.imbue(std::locale::classic());
    ops << "q\n/" << gsName << " gs\n/" << csName << " cs 1 scn\n";
    for (const auto& loop : plan.contours) {
        if (loop.points.size() < 3) continue;
        for (size_t i = 0; i < loop.points.size(); ++i) {
            const auto [px, py] = toPdf.apply(loop.points[i].x, loop.points[i].y);
            ops << formatReal(px) << ' ' << formatReal(py) << (i == 0 ? " m\n" : " l\n");
        }
        ops << "h\n";
    }
    ops << "f*\nQ\n";

    wrapPageContentsWithSaveRestore(pdf.ctx, pdf.doc, pdf.page->obj, ops.str());
    writeWhiteMark(pdf.ctx, pdf.doc, pdf.page->obj, o);

    guarded(pdf.ctx, [&] {
        pdf_write_options wo = pdf_default_write_options;
        wo.do_garbage = 2;
        wo.do_compress = 1;
        pdf_save_document(pdf.ctx, pdf.doc, output.c_str(), &wo);
    });
}

int findPlaneIndex(const PageSeparation& page, const std::string& name) {
    const std::string lower = toLowerAscii(name);
    for (size_t i = 0; i < page.planes.size(); ++i) {
        if (toLowerAscii(page.planes[i].name) == lower) return static_cast<int>(i);
        if (toLowerAscii(layoutInkTitle({page.planes[i].kind, page.planes[i].name, page.planes[i].rgb})) == lower)
            return static_cast<int>(i);
    }
    return -1;
}

bool computeArea(const OpenPdf& pdf, const WhitePlateOptions& o, double area[4], std::string* error) {
    const double lx0 = o.labelPt[0], ly0 = o.labelPt[1], lx1 = o.labelPt[2], ly1 = o.labelPt[3];
    if (!(lx1 > lx0) || !(ly1 > ly0)) {
        if (error) *error = "Choose the label area first.";
        return false;
    }
    if (o.bleedPt < 0) {
        if (error) *error = "Bleed cannot be negative.";
        return false;
    }
    area[0] = std::max(0.0, lx0 - o.bleedPt);
    area[1] = std::max(0.0, ly0 - o.bleedPt);
    area[2] = std::min(pdf.widthPt, lx1 + o.bleedPt);
    area[3] = std::min(pdf.heightPt, ly1 + o.bleedPt);
    const double w = area[2] - area[0], h = area[3] - area[1];
    if (w <= 0.5 || h <= 0.5) {
        if (error) *error = "The label area is outside the page.";
        return false;
    }
    if (w > kMaxWhitePlateSidePt + 0.05 || h > kMaxWhitePlateSidePt + 0.05) {
        if (error) *error = "The label area is too large. Make the white plate before step and repeat.";
        return false;
    }
    return true;
}

bool rectContainsRect(const std::array<double, 4>& outer, const std::array<double, 4>& inner, double tol = 0.5) {
    return outer[0] <= inner[0] + tol && outer[1] <= inner[1] + tol &&
           outer[2] >= inner[2] - tol && outer[3] >= inner[3] - tol;
}

/** Oriented barcode box covering the quiet zone required by that barcode kind along the code's reading direction. */
std::array<double, 4> barcodeBoxWithQuietZone(const FoundBarcode& code, const double area[4]) {
    if (code.isTwoDimensional()) {
        double bx0 = 1e9, by0 = 1e9, bx1 = -1e9, by1 = -1e9;
        for (int i = 0; i < 4; ++i) {
            bx0 = std::min(bx0, code.cornersPt[2 * i]);
            by0 = std::min(by0, code.cornersPt[2 * i + 1]);
            bx1 = std::max(bx1, code.cornersPt[2 * i]);
            by1 = std::max(by1, code.cornersPt[2 * i + 1]);
        }
        const double pad = 2.0 * kPtPerMm;
        return {std::max(area[0], bx0 - pad), std::max(area[1], by0 - pad),
                std::min(area[2], bx1 + pad), std::min(area[3], by1 + pad)};
    }
    double leftQ = 10.0, rightQ = 10.0;
    if (code.kind == FoundBarcode::Kind::Ean13) { leftQ = 11.0; rightQ = 7.0; }
    else if (code.kind == FoundBarcode::Kind::Ean8) { leftQ = 7.0; rightQ = 7.0; }
    else if (code.kind == FoundBarcode::Kind::UpcA) { leftQ = 9.0; rightQ = 9.0; }
    else if (code.kind == FoundBarcode::Kind::UpcE) { leftQ = 9.0; rightQ = 7.0; }

    const double padL = code.measured ? code.moduleMm * kPtPerMm * leftQ : 3.0 * kPtPerMm;
    const double padR = code.measured ? code.moduleMm * kPtPerMm * rightQ : 3.0 * kPtPerMm;
    const double padSide = 1.5 * kPtPerMm;

    // Reading direction unit vector from corner 0->1 (left edge to right edge of code).
    const double dx = code.cornersPt[2] - code.cornersPt[0];
    const double dy = code.cornersPt[3] - code.cornersPt[1];
    const double len = std::hypot(dx, dy);
    const double ux = len > 1e-6 ? dx / len : 1.0;
    const double uy = len > 1e-6 ? dy / len : 0.0;
    const double vx = -uy, vy = ux;

    double bx0 = 1e9, by0 = 1e9, bx1 = -1e9, by1 = -1e9;
    for (int i = 0; i < 4; ++i) {
        const double px = code.cornersPt[2 * i], py = code.cornersPt[2 * i + 1];
        const double extraAlong = (i == 0 || i == 3) ? -padL : padR;
        const double extraAcross = (i == 0 || i == 1) ? -padSide : padSide;
        const double qx = px + ux * extraAlong + vx * extraAcross;
        const double qy = py + uy * extraAlong + vy * extraAcross;
        bx0 = std::min(bx0, qx);
        by0 = std::min(by0, qy);
        bx1 = std::max(bx1, qx);
        by1 = std::max(by1, qy);
    }
    return {std::max(area[0], bx0), std::max(area[1], by0), std::min(area[2], bx1), std::min(area[3], by1)};
}

/** Checks if a point lies inside any exception excluded from shrink checking (boxes or kept small parts). */
bool inShrinkException(double px, double py, const WhitePlateOptions& o, const WhitePlatePlan& plan, double padPt) {
    for (const auto& b : o.boxesPt) {
        if (px >= b[0] - padPt && px <= b[2] + padPt && py >= b[1] - padPt && py <= b[3] + padPt) return true;
    }
    if (o.smallParts == WhitePlateOptions::SmallParts::KeepWithoutShrink) {
        for (const auto& lp : plan.lostParts) {
            if (px >= lp.rectPt[0] - padPt && px <= lp.rectPt[2] + padPt &&
                py >= lp.rectPt[1] - padPt && py <= lp.rectPt[3] + padPt)
                return true;
        }
    }
    return false;
}

/**
 * Single shared pre-shrink mask builder used by BOTH planWhitePlate and verifyShrinkAt1200Ppi.
 * Draws the original page in identical kMaxStripTilePx x kMaxStripTilePx tiles over `area`,
 * applies white-object filtering, 8-neighbor edge-fringe filling, and enclosed faint-part filling.
 * Returns the 1-bit pre-shrink artwork mask. Never weakens or duplicates rules.
 */
BitMask buildPreShrinkMask(OpenPdf& pdf, PdfSeparationEngine& engine, const WhitePlateOptions& o,
                           const double area[4], double ppi, const CancellationToken& cancel,
                           const std::function<void(double)>& progress,
                           std::vector<WhitePlatePlan::WhiteObject>* outWhiteObjects,
                           std::vector<LayoutInk>* outInks,
                           std::string* outOtherWhiteInk) {
    const double scale = ppi / 72.0;
    const double areaW = area[2] - area[0];
    const double areaH = area[3] - area[1];
    const int widthPx = std::max(1, static_cast<int>(std::ceil(areaW * scale)));
    const int heightPx = std::max(1, static_cast<int>(std::ceil(areaH * scale)));

    // Build display list once for the painted-coverage pass.
    fz_display_list* list = nullptr;
    guarded(pdf.ctx, [&] {
        list = fz_new_display_list(pdf.ctx,
                                   fz_make_rect(0, 0, static_cast<float>(pdf.widthPt), static_cast<float>(pdf.heightPt)));
        fz_device* ldev = fz_new_list_device(pdf.ctx, list);
        fz_try(pdf.ctx) {
            fz_cookie cookie = {};
            pdf_run_page_contents_with_usage(pdf.ctx, pdf.page, ldev, fz_identity, "Print", &cookie);
            fz_close_device(pdf.ctx, ldev);
        }
        fz_always(pdf.ctx) fz_drop_device(pdf.ctx, ldev);
        fz_catch(pdf.ctx) {
            fz_drop_display_list(pdf.ctx, list);
            list = nullptr;
            fz_rethrow(pdf.ctx);
        }
    });
    struct ListGuard {
        fz_context* ctx;
        fz_display_list* list;
        ~ListGuard() { if (list) fz_drop_display_list(ctx, list); }
    } listGuard{pdf.ctx, list};

    // Floor so a 5% PDF tint quantized by MuPDF (12/255) still reaches the 5% threshold.
    const uint8_t thresh = static_cast<uint8_t>(std::floor(std::clamp(o.inkThreshold, 0.0, 1.0) * 255.0));
    BitMask artMask(widthPx, heightPx, false);
    BitMask anyInkMask(widthPx, heightPx, false);
    BitMask paintedMask(widthPx, heightPx, false);

    const int tilesX = (widthPx + kMaxStripTilePx - 1) / kMaxStripTilePx;
    const int tilesY = (heightPx + kMaxStripTilePx - 1) / kMaxStripTilePx;
    const int totalTiles = tilesX * tilesY;
    int doneTiles = 0;

    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
            const int px0 = tx * kMaxStripTilePx;
            const int py0 = ty * kMaxStripTilePx;
            const int px1 = std::min(widthPx, px0 + kMaxStripTilePx);
            const int py1 = std::min(heightPx, py0 + kMaxStripTilePx);
            const double x0 = area[0] + px0 / scale;
            const double y0 = area[1] + py0 / scale;
            const double x1 = area[0] + px1 / scale;
            const double y1 = area[1] + py1 / scale;

            PageSeparation sep;
            std::string drawErr;
            int contentErrs = 0;
            if (!engine.extractRegionKeepingPage(o.pageIndex, static_cast<float>(x0), static_cast<float>(y0),
                                                 static_cast<float>(x1), static_cast<float>(y1),
                                                 static_cast<float>(scale), &sep, &drawErr, RenderUsage::Print,
                                                 &contentErrs))
                throw Failure(drawErr);
            if (contentErrs > 0) throw Failure("Part of the page content is damaged and could not be drawn.");

            if (doneTiles == 0 && outInks) {
                const std::string wantLower = toLowerAscii(o.inkName);
                std::string otherWhite;
                for (const auto& plane : sep.planes) {
                    const LayoutInk ink{plane.kind, plane.name, plane.rgb};
                    outInks->push_back(ink);
                    const std::string title = layoutInkTitle(ink);
                    if (toLowerAscii(title) == wantLower || (!plane.name.empty() && toLowerAscii(plane.name) == wantLower))
                        throw Failure("This page already has an ink named \"" + o.inkName + "\".");
                    if (otherWhite.empty() && hasWhiteWord(title)) otherWhite = title;
                }
                if (outOtherWhiteInk) *outOtherWhiteInk = otherWhite;
                if (!otherWhite.empty() && !o.confirmOtherWhiteInk)
                    throw Failure("The page already has an ink named \"" + otherWhite +
                                  "\". Confirm that it is not a white plate before continuing.");
            }

            const int cw = std::min(sep.widthPx, px1 - px0);
            const int ch = std::min(sep.heightPx, py1 - py0);
            std::vector<bool> enabled(sep.planes.size(), true);
            for (size_t p = 0; p < sep.planes.size(); ++p) enabled[p] = !isNameDisabled(o, sep.planes[p]);

            for (int y = 0; y < ch; ++y) {
                const size_t row = static_cast<size_t>(y) * sep.widthPx;
                for (int x = 0; x < cw; ++x) {
                    const size_t idx = row + x;
                    bool anyEnabled = false, anyAll = false;
                    for (size_t p = 0; p < sep.planes.size(); ++p) {
                        const uint8_t v = sep.planes[p].pixels[idx];
                        // Any ink (> 0.5%) means the spot is NOT a white object (spec 5.2.1).
                        if (v >= 2) anyAll = true;
                        if (v >= thresh && enabled[p]) anyEnabled = true;
                    }
                    if (anyEnabled) artMask.set(px0 + x, py0 + y, true);
                    if (anyAll) anyInkMask.set(px0 + x, py0 + y, true);
                }
            }

            if (list) {
                renderPaintedStrip(pdf.ctx, list, x0, y0, scale, scale, px1 - px0, py1 - py0,
                                   &paintedMask, px0, py0);
            }

            ++doneTiles;
            if (progress) progress(0.6 * doneTiles / totalTiles);
        }
    }

    // White objects from whole connected parts (no per-pixel sliver deletion).
    BitMask paintedOrInk = paintedMask;
    orMask(&paintedOrInk, anyInkMask);
    subtractMask(&paintedMask, anyInkMask);
    const auto whiteParts = filterWhiteObjectParts(&paintedMask, paintedOrInk, o.includeEdgeWhiteObjects, 6);
    if (outWhiteObjects) {
        for (const auto& part : whiteParts) {
            WhitePlatePlan::WhiteObject obj;
            obj.rectPt[0] = area[0] + part.x0 / scale;
            obj.rectPt[1] = area[1] + part.y0 / scale;
            obj.rectPt[2] = area[0] + (part.x1 + 1) / scale;
            obj.rectPt[3] = area[1] + (part.y1 + 1) / scale;
            obj.touchesEdge = part.touchesEdge;
            obj.pixels = part.pixels;
            outWhiteObjects->push_back(obj);
        }
    }

    if (o.includeWhiteObjects) {
        orMask(&artMask, paintedMask);
        fillEdgesTouchingWhite(&artMask, anyInkMask, paintedMask);
    }
    paintedMask = {};
    anyInkMask = {};

    // Fill enclosed 1-px-wide faint parts (no 2x2 block and not touching unpainted/ink-free space).
    fillEnclosedFaintParts(&artMask, paintedOrInk);
    return artMask;
}

/**
 * Checks actual 2D Euclidean shrink distance at 1200 ppi over the WHOLE label area (full width)
 * by rebuilding the pre-shrink mask from the original file with the EXACT same function and tiles
 * as planWhitePlate (never reusing plan.mask), shrinking in strips with shrinkMaskStripPair, and
 * comparing against the finished white plate. Limit: 0.03 mm.
 */
void verifyShrinkAt1200Ppi(OpenPdf& origPdf, PdfSeparationEngine& origEng, PdfSeparationEngine& outEng,
                           const WhitePlateOptions& o, const WhitePlatePlan& plan,
                           const CancellationToken& cancel) {
    if (o.mode != WhitePlateOptions::Mode::UnderArtwork) return;
    constexpr double kVerifyPpi = 1200.0;
    const double scale = kVerifyPpi / 72.0;

    // Rebuild the pre-shrink artwork mask independently from the original file (shared function & tiling).
    const BitMask artMask = buildPreShrinkMask(origPdf, origEng, o, plan.areaPt, kVerifyPpi, cancel,
                                               {}, nullptr, nullptr, nullptr);
    const int widthPx = artMask.width;
    const int heightPx = artMask.height;

    const double shrinkPx = o.shrinkMm * kPtPerMm * scale;
    const double tolPx = kMaxShrinkErrorMm * kPtPerMm * scale;
    const double outerShrinkPx = shrinkPx + tolPx;
    const double innerShrinkPx = std::max(0.0, shrinkPx - tolPx);
    const int stripCoreH = widthPx > 10000 ? 512 : 2048;

    const KeepEdges keepBleed{
        o.bleedPt > 0.01 && plan.areaPt[0] <= o.labelPt[0] - 0.01,
        o.bleedPt > 0.01 && plan.areaPt[1] <= o.labelPt[1] - 0.01,
        o.bleedPt > 0.01 && plan.areaPt[2] >= o.labelPt[2] + 0.01,
        o.bleedPt > 0.01 && plan.areaPt[3] >= o.labelPt[3] + 0.01,
    };

    const int tilesX = (widthPx + kMaxStripTilePx - 1) / kMaxStripTilePx;
    const double padPt = (o.shrinkMm + 0.05) * kPtPerMm;

    for (int coreY0 = 0; coreY0 < heightPx; coreY0 += stripCoreH) {
        if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
        const int coreY1 = std::min(heightPx, coreY0 + stripCoreH);
        const int coreH = coreY1 - coreY0;

        BitMask outWhiteMask(widthPx, coreH, false);
        for (int tx = 0; tx < tilesX; ++tx) {
            if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
            const int px0 = tx * kMaxStripTilePx;
            const int px1 = std::min(widthPx, px0 + kMaxStripTilePx);
            const double x0 = plan.areaPt[0] + px0 / scale;
            const double x1 = plan.areaPt[0] + px1 / scale;
            const double cy0 = plan.areaPt[1] + coreY0 / scale;
            const double cy1 = plan.areaPt[1] + coreY1 / scale;

            PageSeparation outTile;
            std::string err;
            int c2 = 0;
            if (!outEng.extractRegionKeepingPage(o.pageIndex, static_cast<float>(x0), static_cast<float>(cy0),
                                                 static_cast<float>(x1), static_cast<float>(cy1),
                                                 static_cast<float>(scale), &outTile, &err, RenderUsage::Print, &c2))
                throw Failure(err);
            if (c2 > 0) throw Failure("Part of the page content is damaged and could not be checked.");
            const int whiteIdx = findPlaneIndex(outTile, o.inkName);
            if (whiteIdx >= 0) {
                const auto& wp = outTile.planes[whiteIdx].pixels;
                const int ow = std::min(outTile.widthPx, px1 - px0);
                const int oh = std::min(outTile.heightPx, coreH);
                for (int y = 0; y < oh; ++y) {
                    const size_t row = static_cast<size_t>(y) * outTile.widthPx;
                    for (int x = 0; x < ow; ++x) {
                        if (wp[row + x] >= 128) outWhiteMask.set(px0 + x, y, true);
                    }
                }
            }
        }

        BitMask mustBeWhite, mayBeWhite;
        if (shrinkPx >= tolPx) {
            shrinkMaskStripPair(artMask, outerShrinkPx, innerShrinkPx, coreY0, coreY1, keepBleed,
                                &mustBeWhite, &mayBeWhite);
        } else {
            // Below 0.03 mm shrink, allow white up to (0.03 mm - shrink) outside the mask in all directions.
            mustBeWhite = shrinkMaskStrip(artMask, outerShrinkPx, coreY0, coreY1, keepBleed);
            mayBeWhite = dilateMaskStrip(artMask, tolPx - shrinkPx, coreY0, coreY1, keepBleed);
        }

        for (int y = 0; y < coreH; ++y) {
            const double py = plan.areaPt[1] + (coreY0 + y + 0.5) / scale;
            const uint8_t* mustRow = mustBeWhite.bits.data() + static_cast<size_t>(y) * mustBeWhite.rowBytes;
            const uint8_t* mayRow = mayBeWhite.bits.data() + static_cast<size_t>(y) * mayBeWhite.rowBytes;
            const uint8_t* outRow = outWhiteMask.bits.data() + static_cast<size_t>(y) * outWhiteMask.rowBytes;
            for (int b = 0; b < outWhiteMask.rowBytes; ++b) {
                const uint8_t missing = static_cast<uint8_t>(mustRow[b] & ~outRow[b]);
                const uint8_t extra = static_cast<uint8_t>(outRow[b] & ~mayRow[b]);
                if (missing == 0 && extra == 0) continue;
                const int xBase = b << 3;
                const int xEnd = std::min(widthPx, xBase + 8);
                for (int x = xBase; x < xEnd; ++x) {
                    const uint8_t bit = static_cast<uint8_t>(1u << (x & 7));
                    if (!(missing & bit) && !(extra & bit)) continue;
                    const double px = plan.areaPt[0] + (x + 0.5) / scale;
                    if (inShrinkException(px, py, o, plan, padPt)) continue;
                    if (missing & bit) {
                        throw Failure("Measured shrink in the finished file is more than " +
                                      formatReal(o.shrinkMm + kMaxShrinkErrorMm) + " mm (target " +
                                      formatReal(o.shrinkMm) + " mm).");
                    }
                    if (extra & bit) {
                        if (o.shrinkMm < kMaxShrinkErrorMm) {
                            throw Failure("White extends more than " +
                                          formatReal(kMaxShrinkErrorMm - o.shrinkMm) +
                                          " mm outside the artwork (target shrink " +
                                          formatReal(o.shrinkMm) + " mm).");
                        }
                        throw Failure("Measured shrink in the finished file is less than " +
                                      formatReal(o.shrinkMm - kMaxShrinkErrorMm) + " mm (target " +
                                      formatReal(o.shrinkMm) + " mm).");
                    }
                }
            }
        }
    }
}

}  // namespace

std::string recordedWhitePlateInk(const std::string& input, int pageIndex) {
    try {
        OpenPdf pdf(input, pageIndex);
        return readWhiteMark(pdf.ctx, pdf.page->obj);
    } catch (...) {
        return {};
    }
}

bool planWhitePlate(const std::string& input, const WhitePlateOptions& o, const CancellationToken& cancel,
                    const std::function<void(double)>& progress, WhitePlatePlan* plan, std::string* error) {
    if (!plan) return false;
    *plan = {};
    try {
        if (o.inkName.empty()) throw Failure("Type a name for the white ink.");
        if (isReservedInkName(o.inkName))
            throw Failure("\"" + o.inkName + "\" is a reserved or process ink name. Choose another name for the white ink.");
        if (!std::isfinite(o.shrinkMm) || o.shrinkMm < 0.0 || o.shrinkMm > 1.0)
            throw Failure("Shrink must be between 0 and 1 mm.");
        if (!std::isfinite(o.ppi) || o.ppi < 150.0 || o.ppi > 2400.0)
            throw Failure("Invalid resolution.");
        if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");

        OpenPdf pdf(input, o.pageIndex);
        double area[4] = {};
        if (!computeArea(pdf, o, area, error)) return false;
        std::copy(area, area + 4, plan->areaPt);
        refuseInvalidPage(pdf, o, area);

        const double scale = o.ppi / 72.0;
        const double areaW = area[2] - area[0];
        const double areaH = area[3] - area[1];
        const int widthPx = std::max(1, static_cast<int>(std::ceil(areaW * scale)));
        const int heightPx = std::max(1, static_cast<int>(std::ceil(areaH * scale)));
        plan->ppi = o.ppi;
        plan->widthPx = widthPx;
        plan->heightPx = heightPx;

        PdfSeparationEngine engine;
        std::string loadErr;
        if (!engine.loadDocument(input, &loadErr)) throw Failure(loadErr);

        const KeepEdges keepBleed{
            o.bleedPt > 0.01 && area[0] <= o.labelPt[0] - 0.01,
            o.bleedPt > 0.01 && area[1] <= o.labelPt[1] - 0.01,
            o.bleedPt > 0.01 && area[2] >= o.labelPt[2] + 0.01,
            o.bleedPt > 0.01 && area[3] >= o.labelPt[3] + 0.01,
        };

        const double shrinkPx = o.shrinkMm * kPtPerMm * scale;
        BitMask finalMask;
        bool hadArtwork = false;

        if (o.mode == WhitePlateOptions::Mode::WholeLabelArea) {
            PageSeparation sep;
            std::string drawErr;
            int contentErrs = 0;
            if (!engine.extractRegionKeepingPage(o.pageIndex, static_cast<float>(area[0]), static_cast<float>(area[1]),
                                                 static_cast<float>(std::min(area[2], area[0] + kMaxStripTilePx / scale)),
                                                 static_cast<float>(std::min(area[3], area[1] + kMaxStripTilePx / scale)),
                                                 static_cast<float>(scale), &sep, &drawErr, RenderUsage::Print,
                                                 &contentErrs))
                throw Failure(drawErr);
            if (contentErrs > 0) throw Failure("Part of the page content is damaged and could not be drawn.");
            const std::string wantLower = toLowerAscii(o.inkName);
            for (const auto& plane : sep.planes) {
                const LayoutInk ink{plane.kind, plane.name, plane.rgb};
                plan->inks.push_back(ink);
                const std::string title = layoutInkTitle(ink);
                if (toLowerAscii(title) == wantLower || (!plane.name.empty() && toLowerAscii(plane.name) == wantLower))
                    throw Failure("This page already has an ink named \"" + o.inkName + "\".");
                if (plan->otherWhiteInk.empty() && hasWhiteWord(title)) plan->otherWhiteInk = title;
            }
            if (!plan->otherWhiteInk.empty() && !o.confirmOtherWhiteInk)
                throw Failure("The page already has an ink named \"" + plan->otherWhiteInk +
                              "\". Confirm that it is not a white plate before continuing.");
            BitMask whole(widthPx, heightPx, true);
            finalMask = shrinkPx > 0 ? shrinkMask(whole, shrinkPx, keepBleed) : std::move(whole);
        } else {
            BitMask artMask = buildPreShrinkMask(pdf, engine, o, area, o.ppi, cancel, progress,
                                                 &plan->whiteObjects, &plan->inks, &plan->otherWhiteInk);
            hadArtwork = artMask.anySet();

            BitMask shrunk = shrinkPx > 0 ? shrinkMask(artMask, shrinkPx, keepBleed) : std::move(artMask);
            if (shrinkPx > 0) {
                BitMask lostMask;
                const auto lost = findLostParts(artMask, shrunk,
                                                o.smallParts == WhitePlateOptions::SmallParts::KeepWithoutShrink ? &lostMask : nullptr);
                artMask = {};  // free immediately
                for (const auto& part : lost) {
                    WhitePlatePlan::LostPart lp;
                    lp.rectPt[0] = area[0] + part.x0 / scale;
                    lp.rectPt[1] = area[1] + part.y0 / scale;
                    lp.rectPt[2] = area[0] + (part.x1 + 1) / scale;
                    lp.rectPt[3] = area[1] + (part.y1 + 1) / scale;
                    lp.pixels = part.pixels;
                    plan->lostParts.push_back(lp);
                }
                if (o.smallParts == WhitePlateOptions::SmallParts::KeepWithoutShrink && !lost.empty()) {
                    orMask(&shrunk, lostMask);
                }
                if (!lost.empty()) {
                    plan->warnings.push_back(
                        std::to_string(lost.size()) +
                        (o.smallParts == WhitePlateOptions::SmallParts::NoWhite
                             ? " small parts get no white. They will look weak on clear material."
                             : " small parts kept their white without shrink."));
                }
            }
            finalMask = std::move(shrunk);
        }

        // Solid white boxes (spec 5.4): never shrunk.
        for (const auto& box : o.boxesPt) {
            const int bx0 = static_cast<int>(std::floor((box[0] - area[0]) * scale));
            const int by0 = static_cast<int>(std::floor((box[1] - area[1]) * scale));
            const int bx1 = static_cast<int>(std::ceil((box[2] - area[0]) * scale));
            const int by1 = static_cast<int>(std::ceil((box[3] - area[1]) * scale));
            fillRectMask(&finalMask, bx0, by0, bx1, by1, true);
        }

        if (!finalMask.anySet()) {
            if (hadArtwork && shrinkPx > 0) {
                throw Failure("All artwork parts are too small for this shrink (" + formatReal(o.shrinkMm) +
                              " mm). Use a smaller shrink or choose \"White without shrink\".");
            }
            throw Failure("No artwork was found in the label area for the chosen inks.");
        }

        if (progress) progress(0.8);
        if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");

        const uint64_t totalPx = static_cast<uint64_t>(widthPx) * heightPx;
        plan->coveragePercent = totalPx > 0 ? 100.0 * finalMask.countSet() / totalPx : 0.0;

        auto loops = traceMaskContours(finalMask, kContourTolerancePx);
        for (auto& loop : loops) {
            for (auto& pt : loop.points) {
                pt.x = area[0] + pt.x / scale;
                pt.y = area[1] + pt.y / scale;
            }
        }
        plan->contours = std::move(loops);
        plan->mask = std::move(finalMask);

        // Suggest white boxes for barcodes inside the label area (spec 5.4.2-5.4.4).
        if (o.mode == WhitePlateOptions::Mode::UnderArtwork) {
            BarcodeSearch bs;
            bs.pageIndex = o.pageIndex;
            BarcodeReport bcReport;
            std::string bcErr;
            if (findBarcodes(input, bs, cancel, {}, &bcReport, &bcErr)) {
                for (const auto& code : bcReport.codes) {
                    const auto sug = barcodeBoxWithQuietZone(code, area);
                    if (sug[2] <= sug[0] || sug[3] <= sug[1]) continue;
                    plan->suggestedBarcodeBoxes.push_back(sug);
                    bool covered = false;
                    for (const auto& box : o.boxesPt) {
                        if (rectContainsRect(box, sug, 0.5)) {
                            covered = true;
                            break;
                        }
                    }
                    if (!covered)
                        plan->warnings.push_back("A barcode has no white box covering its quiet zones. A scanner needs white between the bars.");
                }
            }
        }

        if (progress) progress(1.0);
        if (error) error->clear();
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

bool checkWhitePlate(const std::string& input, const std::string& output, const WhitePlateOptions& o,
                     const WhitePlatePlan& plan, const CancellationToken& cancel,
                     const std::function<void(double)>& progress, std::string* error) {
    try {
        OpenPdf origPdf(input, o.pageIndex);
        OpenPdf outPdf(output, o.pageIndex);
        if (std::abs(origPdf.widthPt - outPdf.widthPt) > 0.1 || std::abs(origPdf.heightPt - outPdf.heightPt) > 0.1)
            throw Failure("The finished page size does not match the original page.");

        PdfSeparationEngine origEng, outEng;
        std::string err;
        if (!origEng.loadDocument(input, &err)) throw Failure(err);
        if (!outEng.loadDocument(output, &err)) throw Failure(err);

        const double scale = kCheckPpi / 72.0;
        const double wPt = origPdf.widthPt, hPt = origPdf.heightPt;
        const double tilePt = kMaxStripTilePx / scale;
        const int nx = std::max(1, static_cast<int>(std::ceil(wPt / tilePt)));
        const int ny = std::max(1, static_cast<int>(std::ceil(hPt / tilePt)));
        const int total = nx * ny;
        int done = 0;
        bool sawWhiteInk = false;

        // Check 1, 2, 4: whole-page plate comparison & no unexpected white outside label area.
        for (int ty = 0; ty < ny; ++ty) {
            for (int tx = 0; tx < nx; ++tx) {
                if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
                const double x0 = tx * tilePt, y0 = ty * tilePt;
                const double x1 = std::min(wPt, x0 + tilePt), y1 = std::min(hPt, y0 + tilePt);
                PageSeparation origTile, outTile;
                int cOrig = 0, cOut = 0;
                if (!origEng.extractRegionKeepingPage(o.pageIndex, static_cast<float>(x0), static_cast<float>(y0),
                                                      static_cast<float>(x1), static_cast<float>(y1),
                                                      static_cast<float>(scale), &origTile, &err, RenderUsage::Print, &cOrig))
                    throw Failure(err);
                if (!outEng.extractRegionKeepingPage(o.pageIndex, static_cast<float>(x0), static_cast<float>(y0),
                                                     static_cast<float>(x1), static_cast<float>(y1),
                                                     static_cast<float>(scale), &outTile, &err, RenderUsage::Print, &cOut))
                    throw Failure(err);
                if (cOrig > 0 || cOut > 0)
                    throw Failure("Part of the page content is damaged and could not be checked.");

                const int whiteIdx = findPlaneIndex(outTile, o.inkName);
                if (whiteIdx >= 0) sawWhiteInk = true;

                // Check 2: no unexpected new ink.
                for (size_t p = 0; p < outTile.planes.size(); ++p) {
                    if (static_cast<int>(p) == whiteIdx) continue;
                    const std::string title = layoutInkTitle({outTile.planes[p].kind, outTile.planes[p].name, outTile.planes[p].rgb});
                    if (findPlaneIndex(origTile, title) < 0)
                        throw Failure("An unexpected new ink appeared in the finished file: " + title + ".");
                }

                // Check 1: every existing plate must match original at 300 ppi (2-level tolerance) via PlateComparer.
                PageSeparation outWithoutWhite = outTile;
                if (whiteIdx >= 0) outWithoutWhite.planes.erase(outWithoutWhite.planes.begin() + whiteIdx);
                PlateComparer comparer(outTile.widthPx, outTile.heightPx, 2);
                std::string cmpErr;
                if (!comparer.addTile(outWithoutWhite, origTile, 0, 0, {0, 0, outTile.widthPx, outTile.heightPx}, &cmpErr))
                    throw Failure(cmpErr.empty() ? "Could not compare existing ink plates." : cmpErr);
                PageCompareResult cmp;
                comparer.finish(static_cast<float>(x1 - x0), static_cast<float>(y1 - y0), &cmp);
                if (cmp.state != PageCompareResult::State::NoDifferenceFound) {
                    if (!cmp.changedInks.empty())
                        throw Failure("Adding the white plate changed an existing ink plate (" + cmp.changedInks.front().ink + ").");
                    throw Failure("Adding the white plate changed existing ink plates.");
                }

                // Check 4: no white ink outside label area + bleed (allow at most 1 check pixel = 1/scale pt).
                if (whiteIdx >= 0) {
                    const double oneCheckPxPt = 1.0 / scale;
                    const auto& wp = outTile.planes[whiteIdx].pixels;
                    for (int y = 0; y < outTile.heightPx; ++y) {
                        const double py = y0 + (y + 0.5) / scale;
                        for (int x = 0; x < outTile.widthPx; ++x) {
                            const double px = x0 + (x + 0.5) / scale;
                            const bool outside = px < plan.areaPt[0] - oneCheckPxPt || px > plan.areaPt[2] + oneCheckPxPt ||
                                                 py < plan.areaPt[1] - oneCheckPxPt || py > plan.areaPt[3] + oneCheckPxPt;
                            if (outside && wp[static_cast<size_t>(y) * outTile.widthPx + x] > kMaxWhiteDiffLevels)
                                throw Failure("White ink appeared outside the label area.");
                        }
                    }
                }

                ++done;
                if (progress) progress(0.5 * done / total);
            }
        }
        if (!sawWhiteInk) throw Failure("The white ink \"" + o.inkName + "\" is missing from the finished file.");

        // Check 3: draw white plate from exact origin of plan.areaPt so each 300 ppi pixel covers exactly 4x4 plan pixels.
        // Compare directly against the exact average of those plan pixels (no neighborhood search!).
        if (!plan.mask.empty()) {
            const int ratio = std::max(1, static_cast<int>(std::lround(plan.ppi / kCheckPpi)));
            const double areaW = plan.areaPt[2] - plan.areaPt[0];
            const double areaH = plan.areaPt[3] - plan.areaPt[1];
            const int checkW = std::max(1, static_cast<int>(std::floor(areaW * scale)));
            const int checkH = std::max(1, static_cast<int>(std::floor(areaH * scale)));
            const int tilesX = (checkW + kMaxStripTilePx - 1) / kMaxStripTilePx;
            const int tilesY = (checkH + kMaxStripTilePx - 1) / kMaxStripTilePx;
            for (int ty = 0; ty < tilesY; ++ty) {
                for (int tx = 0; tx < tilesX; ++tx) {
                    if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
                    const int px0 = tx * kMaxStripTilePx;
                    const int py0 = ty * kMaxStripTilePx;
                    const int px1 = std::min(checkW, px0 + kMaxStripTilePx);
                    const int py1 = std::min(checkH, py0 + kMaxStripTilePx);
                    const double x0 = plan.areaPt[0] + px0 / scale;
                    const double y0 = plan.areaPt[1] + py0 / scale;
                    const double x1 = plan.areaPt[0] + px1 / scale;
                    const double y1 = plan.areaPt[1] + py1 / scale;
                    PageSeparation tile;
                    int cErr = 0;
                    if (!outEng.extractRegionKeepingPage(o.pageIndex, static_cast<float>(x0), static_cast<float>(y0),
                                                         static_cast<float>(x1), static_cast<float>(y1),
                                                         static_cast<float>(scale), &tile, &err, RenderUsage::Print, &cErr))
                        throw Failure(err);
                    if (cErr > 0) throw Failure("Part of the page content is damaged and could not be checked.");
                    const int whiteIdx = findPlaneIndex(tile, o.inkName);
                    if (whiteIdx < 0) throw Failure("The white ink \"" + o.inkName + "\" is missing from the finished file.");
                    const auto& wp = tile.planes[whiteIdx].pixels;
                    const int cw = std::min(tile.widthPx, px1 - px0);
                    const int ch = std::min(tile.heightPx, py1 - py0);
                    for (int y = 0; y < ch; ++y) {
                        const double py = y0 + (y + 0.5) / scale;
                        if (py < 0.5 || py > hPt - 0.5) continue;  // page edge exception (spec 5.7.3)
                        for (int x = 0; x < cw; ++x) {
                            const double px = x0 + (x + 0.5) / scale;
                            if (px < 0.5 || px > wPt - 0.5) continue;
                            int sum = 0, count = 0;
                            const int mx0 = (px0 + x) * ratio;
                            const int my0 = (py0 + y) * ratio;
                            for (int dy = 0; dy < ratio; ++dy) {
                                for (int dx = 0; dx < ratio; ++dx) {
                                    const int mx = mx0 + dx, my = my0 + dy;
                                    if (mx < plan.widthPx && my < plan.heightPx) {
                                        sum += plan.mask.get(mx, my) ? 255 : 0;
                                        ++count;
                                    }
                                }
                            }
                            const int expected = count > 0 ? (sum / count) : 0;
                            const int actual = wp[static_cast<size_t>(y) * tile.widthPx + x];
                            if (std::abs(actual - expected) > kMaxWhiteDiffLevels)
                                throw Failure("The white plate does not match the planned shape.");
                        }
                    }
                }
            }
        }

        // Check 5: measure shrink at 1200 ppi in the finished file (spec 5.7.5).
        verifyShrinkAt1200Ppi(origPdf, origEng, outEng, o, plan, cancel);

        if (progress) progress(1.0);
        if (error) error->clear();
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

bool writeWhitePlate(const std::string& input, const std::string& output, const WhitePlateOptions& o,
                     const WhitePlatePlan& plan, const pexport::FileStat* expectedSource,
                     const CancellationToken& cancel, const std::function<void(double)>& progress,
                     PdfPublishResult* result, std::string* error,
                     const std::shared_ptr<pexport::IFileOps>& fileOps) {
    if (result) *result = {};
    try {
        if (plan.contours.empty()) throw Failure("No artwork was found in the label area for the chosen inks.");
        const auto ops = fileOps ? fileOps : pexport::makeWinFileOps();
        const auto writer = [&](const std::string& staged, std::string* wErr) {
            try {
                writeWhitePdf(input, staged, o, plan);
                return true;
            } catch (const std::exception& e) {
                if (wErr) *wErr = e.what();
                return false;
            }
        };
        const auto verifier = [&](const std::string& staged, std::string* vErr) {
            return checkWhitePlate(input, staged, o, plan, cancel, progress, vErr);
        };
        PdfPublishResult pub;
        if (!publishVerifiedPdf(input, output, "white plate", expectedSource, cancel, ops, writer, verifier, &pub, error))
            return false;
        if (result) *result = pub;
        if (error) error->clear();
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

#endif

}  // namespace pdffix
