#include "Trapping.h"

#include "MupdfContext.h"
#include "PdfSeparationEngine.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#endif

namespace pdffix {

#if !PDFFIX_HAVE_MUPDF

bool isTrapExcludedInkName(const std::string&) { return false; }
bool isPageMarkedTrapped(const std::string&, int) { return false; }
double estimateNeutralDensity(const std::vector<uint8_t>&, const std::vector<LayoutInk>&, uint8_t*) { return 0.0; }

bool planTrapping(const std::string&, const TrappingOptions&, const CancellationToken&,
                  const std::function<void(double)>&, TrappingPlan*, std::string* error) {
    if (error) *error = "Trapping requires MuPDF.";
    return false;
}
bool writeTrapping(const std::string&, const std::string&, const TrappingOptions&, const TrappingPlan&,
                   const pexport::FileStat*, const CancellationToken&, const std::function<void(double)>&,
                   PdfPublishResult* result, std::string* error, const std::shared_ptr<pexport::IFileOps>&) {
    if (result) *result = {};
    if (error) *error = "Trapping requires MuPDF.";
    return false;
}
bool checkTrapping(const std::string&, const std::string&, const TrappingOptions&, const TrappingPlan&,
                   const CancellationToken&, const std::function<void(double)>&, std::string* error) {
    if (error) *error = "Trapping requires MuPDF.";
    return false;
}

#else

namespace {

constexpr double kPtPerMm = 72.0 / 25.4;
constexpr double kMmPerPt = 25.4 / 72.0;
constexpr int kMaxTilePx = 3800;
constexpr int kInkDeltaMin = 26;       // ~10% of 255 (rule 4.1.1)
constexpr double kDensityMin = 0.1;    // rules 4.1.2 and 4.2
constexpr double kContourTolPx = 0.5;
constexpr uint8_t kQuantStep = 4;      // tolerate slight anti-aliasing / rounding within a flat region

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

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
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

std::string colorKey(const std::vector<uint8_t>& tints) {
    std::ostringstream oss;
    for (size_t i = 0; i < tints.size(); ++i) {
        if (i) oss << ',';
        oss << static_cast<int>(tints[i]);
    }
    return oss.str();
}

std::string makePairKey(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a < b) return colorKey(a) + "|" + colorKey(b);
    return colorKey(b) + "|" + colorKey(a);
}

bool isInkInList(const std::vector<std::string>& list, const LayoutInk& ink) {
    const std::string title = layoutInkTitle(ink);
    const std::string lt = toLowerAscii(title);
    const std::string ln = toLowerAscii(ink.name);
    for (const auto& d : list) {
        const std::string ld = toLowerAscii(d);
        if (ld == lt || (!ln.empty() && ld == ln)) return true;
    }
    return false;
}

bool isInkDisabled(const TrappingOptions& o, const LayoutInk& ink) {
    return isInkInList(o.disabledInks, ink);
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

bool hasTrapMark(fz_context* ctx, pdf_obj* pageObj) {
    bool marked = false;
    guarded(ctx, [&] {
        pdf_obj* p = pdf_dict_getp(ctx, pageObj, "PieceInfo/LibreXpress/Private/Trapping");
        marked = (p != nullptr);
    });
    return marked;
}

bool isStepRepeatLayout(fz_context* ctx, pdf_obj* pageObj) {
    bool isLayout = false;
    guarded(ctx, [&] {
        if (pdf_is_number(ctx, pdf_dict_getp(ctx, pageObj, "PieceInfo/LibreXpress/Private/HeightFactor"))) {
            isLayout = true;
            return;
        }
        if (pdf_dict_getp(ctx, pageObj, "PieceInfo/LibreXpress/Private/StepRepeat") != nullptr) {
            isLayout = true;
            return;
        }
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
            const std::string text(reinterpret_cast<const char*>(buf->data), buf->len);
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
    if (!cs) return true;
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

bool hasNonCmykPageGroup(OpenPdf& pdf) {
    bool bad = false;
    guarded(pdf.ctx, [&] {
        pdf_obj* pg = pdf_dict_get(pdf.ctx, pdf.page->obj, PDF_NAME(Group));
        if (pg && pdf_name_eq(pdf.ctx, pdf_dict_get(pdf.ctx, pg, PDF_NAME(S)), PDF_NAME(Transparency))) {
            pdf_obj* cs = pdf_dict_get(pdf.ctx, pg, PDF_NAME(CS));
            if (cs && !isCmykGroupCs(pdf.ctx, cs)) bad = true;
        }
    });
    return bad;
}

void refuseInvalidPage(OpenPdf& pdf) {
    if (hasTrapMark(pdf.ctx, pdf.page->obj))
        throw Failure("This page is already marked as trapped. Start from the original file.");
    if (isStepRepeatLayout(pdf.ctx, pdf.page->obj))
        throw Failure("Trap the label before step and repeat. A step and repeat layout cannot be trapped.");
    if (hasNonCmykPageGroup(pdf))
        throw Failure("Trapping cannot be added: the page does not blend its colours in CMYK.");

    bool damaged = false;
    guarded(pdf.ctx, [&] {
        fz_rect sinkBox = pdf.viewRect;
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
}

// ---- Non-flat artwork mask device (marks gradients and images for spec 4.1) --------------------------------

struct NonFlatDevice {
    fz_device super;
    fz_device* inner;
    fz_colorspace* gray;
};

static const float kSolidBlack[1] = {0.f};
static const float kSolidWhite[1] = {1.f};

// Paint flat artwork as WHITE (overwriting earlier images/gradients) and images/gradients as BLACK,
// so a pixel stays non-flat (< 128) ONLY where an image or gradient actually shows on top.
void nfFillPath(fz_context* ctx, fz_device* dev, const fz_path* path, int eo, fz_matrix ctm,
                fz_colorspace*, const float*, float alpha, fz_color_params cp) {
    if (alpha <= 0.f) return;
    auto* d = reinterpret_cast<NonFlatDevice*>(dev);
    fz_fill_path(ctx, d->inner, path, eo, ctm, d->gray, kSolidWhite, 1.f, cp);
}
void nfStrokePath(fz_context* ctx, fz_device* dev, const fz_path* path, const fz_stroke_state* st,
                  fz_matrix ctm, fz_colorspace*, const float*, float alpha, fz_color_params cp) {
    if (alpha <= 0.f) return;
    auto* d = reinterpret_cast<NonFlatDevice*>(dev);
    fz_stroke_path(ctx, d->inner, path, st, ctm, d->gray, kSolidWhite, 1.f, cp);
}
void nfFillText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix ctm,
                fz_colorspace*, const float*, float alpha, fz_color_params cp) {
    if (alpha <= 0.f) return;
    auto* d = reinterpret_cast<NonFlatDevice*>(dev);
    fz_fill_text(ctx, d->inner, text, ctm, d->gray, kSolidWhite, 1.f, cp);
}
void nfStrokeText(fz_context* ctx, fz_device* dev, const fz_text* text, const fz_stroke_state* st,
                  fz_matrix ctm, fz_colorspace*, const float*, float alpha, fz_color_params cp) {
    if (alpha <= 0.f) return;
    auto* d = reinterpret_cast<NonFlatDevice*>(dev);
    fz_stroke_text(ctx, d->inner, text, st, ctm, d->gray, kSolidWhite, 1.f, cp);
}
void nfIgnoreText(fz_context*, fz_device*, const fz_text*, fz_matrix) {}

void nfClipPath(fz_context* ctx, fz_device* dev, const fz_path* p, int eo, fz_matrix ctm, fz_rect s) {
    fz_clip_path(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner, p, eo, ctm, s);
}
void nfClipStrokePath(fz_context* ctx, fz_device* dev, const fz_path* p, const fz_stroke_state* st, fz_matrix ctm, fz_rect s) {
    fz_clip_stroke_path(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner, p, st, ctm, s);
}
void nfClipText(fz_context* ctx, fz_device* dev, const fz_text* t, fz_matrix ctm, fz_rect s) {
    fz_clip_text(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner, t, ctm, s);
}
void nfClipStrokeText(fz_context* ctx, fz_device* dev, const fz_text* t, const fz_stroke_state* st, fz_matrix ctm, fz_rect s) {
    fz_clip_stroke_text(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner, t, st, ctm, s);
}
void nfClipImageMask(fz_context* ctx, fz_device* dev, fz_image* img, fz_matrix ctm, fz_rect s) {
    fz_clip_image_mask(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner, img, ctm, s);
}
void nfPopClip(fz_context* ctx, fz_device* dev) {
    fz_pop_clip(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner);
}
void nfFillShade(fz_context* ctx, fz_device* dev, fz_shade* shade, fz_matrix ctm, float alpha, fz_color_params cp) {
    if (alpha <= 0.f) return;
    auto* d = reinterpret_cast<NonFlatDevice*>(dev);
    const fz_rect b = fz_bound_shade(ctx, shade, ctm);
    if (fz_is_empty_rect(b)) return;
    fz_path* path = fz_new_path(ctx);
    fz_try(ctx) {
        fz_moveto(ctx, path, b.x0, b.y0);
        fz_lineto(ctx, path, b.x1, b.y0);
        fz_lineto(ctx, path, b.x1, b.y1);
        fz_lineto(ctx, path, b.x0, b.y1);
        fz_closepath(ctx, path);
        fz_fill_path(ctx, d->inner, path, 0, fz_identity, d->gray, kSolidBlack, 1.f, cp);
    }
    fz_always(ctx) fz_drop_path(ctx, path);
    fz_catch(ctx) fz_rethrow(ctx);
}
void nfFillImage(fz_context* ctx, fz_device* dev, fz_image*, fz_matrix ctm, float alpha, fz_color_params cp) {
    if (alpha <= 0.f) return;
    auto* d = reinterpret_cast<NonFlatDevice*>(dev);
    fz_path* path = fz_new_path(ctx);
    fz_try(ctx) {
        fz_moveto(ctx, path, 0, 0);
        fz_lineto(ctx, path, 1, 0);
        fz_lineto(ctx, path, 1, 1);
        fz_lineto(ctx, path, 0, 1);
        fz_closepath(ctx, path);
        fz_fill_path(ctx, d->inner, path, 0, ctm, d->gray, kSolidBlack, 1.f, cp);
    }
    fz_always(ctx) fz_drop_path(ctx, path);
    fz_catch(ctx) fz_rethrow(ctx);
}
void nfFillImageMask(fz_context* ctx, fz_device* dev, fz_image* img, fz_matrix ctm, fz_colorspace*, const float*, float alpha, fz_color_params cp) {
    if (alpha <= 0.f) return;
    auto* d = reinterpret_cast<NonFlatDevice*>(dev);
    fz_fill_image_mask(ctx, d->inner, img, ctm, d->gray, kSolidBlack, 1.f, cp);
}
void nfBeginMask(fz_context* ctx, fz_device* dev, fz_rect a, int lum, fz_colorspace* cs, const float* bc, fz_color_params cp) {
    fz_begin_mask(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner, a, lum, cs, bc, cp);
}
void nfEndMask(fz_context* ctx, fz_device* dev, fz_function* t) {
    auto* d = reinterpret_cast<NonFlatDevice*>(dev);
    if (d->inner->end_mask) d->inner->end_mask(ctx, d->inner, t);
}
void nfBeginGroup(fz_context* ctx, fz_device* dev, fz_rect a, fz_colorspace* cs, int iso, int ko, int bm, float alpha) {
    fz_begin_group(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner, a, cs, iso, ko, bm, alpha);
}
void nfEndGroup(fz_context* ctx, fz_device* dev) {
    fz_end_group(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner);
}
void nfCloseDevice(fz_context* ctx, fz_device* dev) {
    fz_close_device(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner);
}
void nfDropDevice(fz_context* ctx, fz_device* dev) {
    fz_drop_device(ctx, reinterpret_cast<NonFlatDevice*>(dev)->inner);
}

BitMask renderNonFlatTile(fz_context* ctx, fz_display_list* list, double x0, double y0,
                          double scale, int outW, int outH) {
    BitMask mask(outW, outH, false);
    if (!list || outW <= 0 || outH <= 0) return mask;
    fz_pixmap* pix = nullptr;
    fz_device* draw = nullptr;
    NonFlatDevice* nf = nullptr;
    fz_var(pix); fz_var(draw); fz_var(nf);
    guarded(ctx, [&] {
        fz_try(ctx) {
            pix = fz_new_pixmap_with_bbox(ctx, fz_device_gray(ctx), fz_make_irect(0, 0, outW, outH), nullptr, 0);
            fz_clear_pixmap_with_value(ctx, pix, 255);
            draw = fz_new_draw_device(ctx, fz_identity, pix);
            nf = fz_new_derived_device(ctx, NonFlatDevice);
            nf->inner = draw;
            draw = nullptr;
            nf->gray = fz_device_gray(ctx);
            nf->super.fill_path = nfFillPath;
            nf->super.stroke_path = nfStrokePath;
            nf->super.fill_text = nfFillText;
            nf->super.stroke_text = nfStrokeText;
            nf->super.ignore_text = nfIgnoreText;
            nf->super.clip_path = nfClipPath;
            nf->super.clip_stroke_path = nfClipStrokePath;
            nf->super.clip_text = nfClipText;
            nf->super.clip_stroke_text = nfClipStrokeText;
            nf->super.clip_image_mask = nfClipImageMask;
            nf->super.pop_clip = nfPopClip;
            nf->super.fill_shade = nfFillShade;
            nf->super.fill_image = nfFillImage;
            nf->super.fill_image_mask = nfFillImageMask;
            nf->super.begin_mask = nfBeginMask;
            nf->super.end_mask = nfEndMask;
            nf->super.begin_group = nfBeginGroup;
            nf->super.end_group = nfEndGroup;
            nf->super.close_device = nfCloseDevice;
            nf->super.drop_device = nfDropDevice;
            const fz_matrix ctm = fz_concat(fz_translate(static_cast<float>(-x0), static_cast<float>(-y0)),
                                            fz_scale(static_cast<float>(scale), static_cast<float>(scale)));
            fz_run_display_list(ctx, list, &nf->super, ctm,
                                fz_make_rect(0, 0, static_cast<float>(outW), static_cast<float>(outH)), nullptr);
            fz_close_device(ctx, &nf->super);
        }
        fz_always(ctx) {
            fz_drop_device(ctx, &nf->super);
            fz_drop_device(ctx, draw);
        }
        fz_catch(ctx) {
            fz_drop_pixmap(ctx, pix);
            fz_rethrow(ctx);
        }
        for (int y = 0; y < outH; ++y) {
            const uint8_t* row = pix->samples + static_cast<size_t>(y) * pix->stride;
            for (int x = 0; x < outW; ++x) {
                if (row[x] < 128) mask.set(x, y, true);
            }
        }
        fz_drop_pixmap(ctx, pix);
    });
    return mask;
}

uint8_t quantizeInk(uint8_t v) {
    if (v <= 2) return 0;
    if (v >= 253) return 255;
    return static_cast<uint8_t>(std::min(255, ((v + kQuantStep / 2) / kQuantStep) * kQuantStep));
}

bool passesOpposingInkRule(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b,
                           const std::vector<bool>& excluded) {
    bool up = false, down = false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (i < excluded.size() && excluded[i]) continue;
        const int diff = static_cast<int>(b[i]) - static_cast<int>(a[i]);
        if (diff >= kInkDeltaMin) up = true;
        else if (diff <= -kInkDeltaMin) down = true;
        if (up && down) return true;
    }
    return false;
}

bool passesSharedInkRule(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b,
                         double ndA, double ndB, const std::vector<LayoutInk>& inks,
                         const std::vector<bool>& excluded) {
    std::vector<uint8_t> common(a.size(), 0);
    for (size_t i = 0; i < a.size(); ++i) {
        if (i < excluded.size() && excluded[i]) continue;
        common[i] = std::min(a[i], b[i]);
    }
    const double ndCommon = estimateNeutralDensity(common, inks);
    return ndCommon <= ndA - kDensityMin && ndCommon <= ndB - kDensityMin;
}

void addRectUnion(std::vector<std::array<double, 4>>& rects, const std::array<double, 4>& r) {
    if (!rects.empty()) {
        auto& last = rects.back();
        // Coalesce nearby rectangles to keep the preview list compact.
        const double pad = 4.0;
        if (r[0] <= last[2] + pad && r[2] >= last[0] - pad && r[1] <= last[3] + pad && r[3] >= last[1] - pad) {
            last[0] = std::min(last[0], r[0]);
            last[1] = std::min(last[1], r[1]);
            last[2] = std::max(last[2], r[2]);
            last[3] = std::max(last[3], r[3]);
            return;
        }
    }
    if (rects.size() < 512) rects.push_back(r);
}

struct VecHash {
    size_t operator()(const std::vector<uint8_t>& v) const {
        size_t h = 14695981039346656037ull;
        for (uint8_t b : v) {
            h ^= b;
            h *= 1099511628211ull;
        }
        return h;
    }
};

struct PairAccum {
    TrapPair meta;
    bool hasAnyStrip = false;
    bool sawAnyThin = false;
    std::vector<TrapStrip> strips;
};

}  // namespace

bool isTrapExcludedInkName(const std::string& inkName) {
    const std::string l = toLowerAscii(inkName);
    if (l.empty()) return false;
    // "All" and "None" only as the whole ink name.
    if (l == "all" || l == "none") return true;
    // Never exclude process inks by name.
    if (l == "cyan" || l == "magenta" || l == "yellow" || l == "black") return false;

    // Split into whole words on non-alphanumeric boundaries.
    std::vector<std::string> words;
    std::string cur;
    for (unsigned char ch : l) {
        if (std::isalnum(ch)) cur.push_back(static_cast<char>(ch));
        else if (!cur.empty()) { words.push_back(std::move(cur)); cur.clear(); }
    }
    if (!cur.empty()) words.push_back(std::move(cur));

    static const char* const kExcludedWords[] = {
        "white", "weiss", "blanc", "varnish", "lack", "vernis", "lacquer",
        "dieline", "diecut"
    };
    for (const auto& w : words) {
        for (const char* ex : kExcludedWords) {
            if (w == ex) return true;
        }
    }
    // Two-word die-line names ("die cut", "die line").
    for (size_t i = 0; i + 1 < words.size(); ++i) {
        if (words[i] == "die" && (words[i + 1] == "cut" || words[i + 1] == "line")) return true;
    }
    return false;
}

bool isPageMarkedTrapped(const std::string& input, int pageIndex) {
    try {
        OpenPdf pdf(input, pageIndex);
        return hasTrapMark(pdf.ctx, pdf.page->obj);
    } catch (...) {
        return false;
    }
}

double estimateNeutralDensity(const std::vector<uint8_t>& tints, const std::vector<LayoutInk>& inks,
                              uint8_t outRgb[3]) {
    double r = 1.0, g = 1.0, b = 1.0;
    double processNd = 0.0;
    double spotLum = 1.0;
    const size_t n = std::min(tints.size(), inks.size());
    for (size_t i = 0; i < n; ++i) {
        if (tints[i] == 0) continue;
        const double t = tints[i] / 255.0;
        const double ir = std::clamp<double>(inks[i].rgb.r, 0.0, 1.0);
        const double ig = std::clamp<double>(inks[i].rgb.g, 0.0, 1.0);
        const double ib = std::clamp<double>(inks[i].rgb.b, 0.0, 1.0);
        r *= 1.0 - t * (1.0 - ir);
        g *= 1.0 - t * (1.0 - ig);
        b *= 1.0 - t * (1.0 - ib);
        switch (inks[i].kind) {
            case kInkCyan:    processNd += t * 0.61; break;
            case kInkMagenta: processNd += t * 0.76; break;
            case kInkYellow:  processNd += t * 0.16; break;
            case kInkBlack:   processNd += t * 1.70; break;
            default: {
                const double sl = std::max(0.01, 1.0 - t * (1.0 - (0.2126 * ir + 0.7152 * ig + 0.0722 * ib)));
                spotLum *= sl;
                break;
            }
        }
    }
    if (outRgb) {
        outRgb[0] = static_cast<uint8_t>(std::lround(std::clamp(r, 0.0, 1.0) * 255.0));
        outRgb[1] = static_cast<uint8_t>(std::lround(std::clamp(g, 0.0, 1.0) * 255.0));
        outRgb[2] = static_cast<uint8_t>(std::lround(std::clamp(b, 0.0, 1.0) * 255.0));
    }
    return processNd + (-std::log10(std::max(0.001, spotLum)));
}

bool planTrapping(const std::string& input, const TrappingOptions& o, const CancellationToken& cancel,
                  const std::function<void(double)>& progress, TrappingPlan* plan, std::string* error) {
    if (!plan) return false;
    *plan = {};
    try {
        if (!std::isfinite(o.widthMm) || o.widthMm <= 0.0 || o.widthMm > 1.0)
            throw Failure("Trap width must be between 0.01 and 1.0 mm.");
        if (!std::isfinite(o.ppi) || o.ppi < 150.0 || o.ppi > 2400.0)
            throw Failure("Invalid trapping resolution.");
        if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");

        OpenPdf pdf(input, o.pageIndex);
        refuseInvalidPage(pdf);
        plan->pagePt[0] = 0; plan->pagePt[1] = 0;
        plan->pagePt[2] = pdf.widthPt; plan->pagePt[3] = pdf.heightPt;
        plan->ppi = o.ppi;
        plan->widthMm = o.widthMm;

        // Build display list once for the non-flat (gradient/image) pass.
        fz_display_list* list = nullptr;
        guarded(pdf.ctx, [&] {
            list = fz_new_display_list(pdf.ctx, fz_make_rect(0, 0, static_cast<float>(pdf.widthPt), static_cast<float>(pdf.heightPt)));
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

        PdfSeparationEngine engine;
        std::string loadErr;
        if (!engine.loadDocument(input, &loadErr)) throw Failure(loadErr);

        const double scale = o.ppi / 72.0;
        const int widthPx = std::max(1, static_cast<int>(std::ceil(pdf.widthPt * scale)));
        const int heightPx = std::max(1, static_cast<int>(std::ceil(pdf.heightPt * scale)));
        const double trapWidthPx = o.widthMm * kPtPerMm * scale;
        const double minAreaHalfPx = 1.5 * trapWidthPx;  // rule 4.1.3: at least 3 trap widths wide
        const int padPx = static_cast<int>(std::ceil(2.0 * trapWidthPx)) + 4;
        const int coreStep = kMaxTilePx - 2 * padPx;

        std::map<std::string, PairAccum> pairMap;
        std::vector<uint8_t> paperTints;

        const int tilesX = (widthPx + coreStep - 1) / coreStep;
        const int tilesY = (heightPx + coreStep - 1) / coreStep;
        const int totalTiles = tilesX * tilesY;
        int doneTiles = 0;

        for (int ty = 0; ty < tilesY; ++ty) {
            for (int tx = 0; tx < tilesX; ++tx) {
                if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
                const int cx0 = tx * coreStep;
                const int cy0 = ty * coreStep;
                const int cx1 = std::min(widthPx, cx0 + coreStep);
                const int cy1 = std::min(heightPx, cy0 + coreStep);
                const int sx0 = std::max(0, cx0 - padPx);
                const int sy0 = std::max(0, cy0 - padPx);
                const int sx1 = std::min(widthPx, cx1 + padPx);
                const int sy1 = std::min(heightPx, cy1 + padPx);
                const int tw = sx1 - sx0;
                const int th = sy1 - sy0;
                const double x0Pt = sx0 / scale, y0Pt = sy0 / scale;
                const double x1Pt = sx1 / scale, y1Pt = sy1 / scale;

                PageSeparation sep;
                std::string drawErr;
                int contentErrs = 0;
                if (!engine.extractRegionKeepingPage(o.pageIndex, static_cast<float>(x0Pt), static_cast<float>(y0Pt),
                                                     static_cast<float>(x1Pt), static_cast<float>(y1Pt),
                                                     static_cast<float>(scale), &sep, &drawErr, RenderUsage::Print,
                                                     &contentErrs))
                    throw Failure(drawErr);
                if (contentErrs > 0) throw Failure("Part of the page content is damaged and could not be drawn.");

                if (doneTiles == 0) {
                    plan->inks.reserve(sep.planes.size());
                    plan->inkExcluded.reserve(sep.planes.size());
                    for (const auto& pl : sep.planes) {
                        LayoutInk ink{pl.kind, pl.name, pl.rgb};
                        const std::string title = layoutInkTitle(ink);
                        bool excluded = false;
                        if (o.useExplicitInkSelection) {
                            // Dialog ticks decide authoritatively (even for auto-excluded inks).
                            excluded = !isInkInList(o.enabledInks, ink);
                        } else {
                            excluded = (ink.kind == kInkSpot && isTrapExcludedInkName(title)) || isInkDisabled(o, ink);
                        }
                        plan->inks.push_back(ink);
                        plan->inkExcluded.push_back(excluded);
                    }
                    paperTints.assign(plan->inks.size(), 0);
                }

                const size_t nInks = plan->inks.size();
                const int cw = std::min(sep.widthPx, tw);
                const int ch = std::min(sep.heightPx, th);
                const BitMask nonFlat = renderNonFlatTile(pdf.ctx, list, x0Pt, y0Pt, scale, cw, ch);

                // Assign compact uint16_t colour IDs to every pixel in this tile (0 = paper/excluded, 0xFFFF = non-flat).
                static constexpr uint16_t kNonFlatId = 0xFFFF;
                std::vector<uint16_t> colorIds(static_cast<size_t>(cw) * ch, 0);
                std::vector<TrapColor> colors;
                std::unordered_map<std::vector<uint8_t>, uint16_t, VecHash> colorLookup;
                // Reserve id 0 = paper.
                TrapColor paper;
                paper.tints = paperTints;
                paper.density = estimateNeutralDensity(paperTints, plan->inks, paper.rgb);
                colors.push_back(paper);
                colorLookup.emplace(paperTints, uint16_t{0});

                std::vector<uint8_t> tmp(nInks, 0);
                for (int y = 0; y < ch; ++y) {
                    const size_t row = static_cast<size_t>(y) * sep.widthPx;
                    const size_t outRow = static_cast<size_t>(y) * cw;
                    for (int x = 0; x < cw; ++x) {
                        if (nonFlat.get(x, y)) {
                            colorIds[outRow + x] = kNonFlatId;
                            continue;
                        }
                        const size_t idx = row + x;
                        bool any = false;
                        for (size_t p = 0; p < nInks; ++p) {
                            if (plan->inkExcluded[p]) {
                                tmp[p] = 0;
                                continue;
                            }
                            const uint8_t q = quantizeInk(sep.planes[p].pixels[idx]);
                            tmp[p] = q;
                            if (q > 0) any = true;
                        }
                        if (!any) {
                            colorIds[outRow + x] = 0;
                            continue;
                        }
                        auto it = colorLookup.find(tmp);
                        if (it == colorLookup.end()) {
                            if (colors.size() >= 65530) {
                                colorIds[outRow + x] = kNonFlatId;
                                continue;
                            }
                            TrapColor tc;
                            tc.tints = tmp;
                            tc.density = estimateNeutralDensity(tmp, plan->inks, tc.rgb);
                            const uint16_t id = static_cast<uint16_t>(colors.size());
                            colors.push_back(std::move(tc));
                            it = colorLookup.emplace(tmp, id).first;
                        }
                        colorIds[outRow + x] = it->second;
                    }
                }

                // Count each colour's area in this tile and detect adjacent pairs within the core region.
                // Skip anti-aliasing transition pixels by comparing flat neighbours up to 3 px apart.
                const int coreX0 = cx0 - sx0;
                const int coreY0 = cy0 - sy0;
                const int coreX1 = std::min(cw, cx1 - sx0);
                const int coreY1 = std::min(ch, cy1 - sy0);

                // Mark flat pixels (matching at least 1 horizontal and 1 vertical neighbor) to ignore 1-px AA fringes.
                BitMask isFlat(cw, ch, false);
                for (int y = 0; y < ch; ++y) {
                    const size_t row = static_cast<size_t>(y) * cw;
                    for (int x = 0; x < cw; ++x) {
                        const uint16_t id = colorIds[row + x];
                        if (id == kNonFlatId) continue;
                        const bool hMatch = (x > 0 && colorIds[row + x - 1] == id) ||
                                            (x + 1 < cw && colorIds[row + x + 1] == id);
                        const bool vMatch = (y > 0 && colorIds[static_cast<size_t>(y - 1) * cw + x] == id) ||
                                            (y + 1 < ch && colorIds[static_cast<size_t>(y + 1) * cw + x] == id);
                        if (hMatch && vMatch) isFlat.set(x, y, true);
                    }
                }

                std::map<std::pair<uint16_t, uint16_t>, uint64_t> localPairs;
                for (int y = coreY0; y < coreY1; ++y) {
                    const size_t row = static_cast<size_t>(y) * cw;
                    for (int x = coreX0; x < coreX1; ++x) {
                        if (!isFlat.get(x, y)) continue;
                        const uint16_t a = colorIds[row + x];
                        // Scan right up to 4 px across any AA transition to find the next flat colour or non-flat region.
                        for (int step = 1; step <= 4 && x + step < cw; ++step) {
                            const uint16_t b = colorIds[row + x + step];
                            if (b == kNonFlatId) {
                                ++plan->skippedNonFlatCount;
                                addRectUnion(plan->skippedNonFlatRects,
                                             {(sx0 + x) / scale, (sy0 + y) / scale,
                                              (sx0 + x + step + 1) / scale, (sy0 + y + 2) / scale});
                                break;
                            }
                            if (!isFlat.get(x + step, y)) continue;
                            if (b != a) {
                                const uint16_t lo = std::min(a, b), hi = std::max(a, b);
                                ++localPairs[{lo, hi}];
                            }
                            break;
                        }
                        // Scan down up to 4 px across any AA transition to find the next flat colour or non-flat region.
                        for (int step = 1; step <= 4 && y + step < ch; ++step) {
                            const uint16_t b = colorIds[static_cast<size_t>(y + step) * cw + x];
                            if (b == kNonFlatId) {
                                ++plan->skippedNonFlatCount;
                                addRectUnion(plan->skippedNonFlatRects,
                                             {(sx0 + x) / scale, (sy0 + y) / scale,
                                              (sx0 + x + 2) / scale, (sy0 + y + step + 1) / scale});
                                break;
                            }
                            if (!isFlat.get(x, y + step)) continue;
                            if (b != a) {
                                const uint16_t lo = std::min(a, b), hi = std::max(a, b);
                                ++localPairs[{lo, hi}];
                            }
                            break;
                        }
                    }
                }

                // Evaluate candidate pairs in this tile.
                std::set<uint16_t> neededColors;
                struct PairDecision {
                    uint16_t idA, idB;
                    TrapPair meta;
                    bool buildStrip = false;
                    uint16_t spreadId = 0, recvId = 0;
                };
                std::vector<PairDecision> decisions;

                for (const auto& [ab, edgeCount] : localPairs) {
                    const TrapColor& cA = colors[ab.first];
                    const TrapColor& cB = colors[ab.second];
                    // Rule 4.1.1: opposing ink change >= 10%.
                    if (!passesOpposingInkRule(cA.tints, cB.tints, plan->inkExcluded)) continue;
                    // Rule 4.1.2: shared inks must not hide the gap.
                    if (!passesSharedInkRule(cA.tints, cB.tints, cA.density, cB.density, plan->inks, plan->inkExcluded))
                        continue;

                    // Canonical order: colorA < colorB.
                    const bool swapOrder = !(cA.tints < cB.tints);
                    const uint16_t idA = swapOrder ? ab.second : ab.first;
                    const uint16_t idB = swapOrder ? ab.first : ab.second;
                    const TrapColor& ca = colors[idA];
                    const TrapColor& cb = colors[idB];

                    PairDecision dec;
                    dec.idA = idA; dec.idB = idB;
                    dec.meta.key = makePairKey(ca.tints, cb.tints);
                    dec.meta.colorA = ca;
                    dec.meta.colorB = cb;
                    dec.meta.edgePixels = edgeCount;

                    const double dDiff = std::abs(ca.density - cb.density);
                    dec.meta.equalDensity = (dDiff < kDensityMin);
                    auto ovIt = o.pairOverrides.find(dec.meta.key);
                    TrapDirection dir = (ovIt != o.pairOverrides.end()) ? ovIt->second : TrapDirection::Auto;
                    dec.meta.direction = dir;

                    if (dir == TrapDirection::Off) {
                        dec.meta.active = false;
                        dec.meta.note = "Switched off";
                    } else if (dir == TrapDirection::Auto && dec.meta.equalDensity) {
                        dec.meta.active = false;
                        dec.meta.note = "Equal density: choose a direction";
                    } else {
                        bool aToB = (dir == TrapDirection::AToB) || (dir == TrapDirection::Auto && ca.density <= cb.density);
                        dec.meta.direction = aToB ? TrapDirection::AToB : TrapDirection::BToA;
                        dec.meta.active = true;
                        dec.spreadId = aToB ? idA : idB;
                        dec.recvId = aToB ? idB : idA;
                        dec.buildStrip = true;
                        neededColors.insert(idA);
                        neededColors.insert(idB);
                    }
                    decisions.push_back(std::move(dec));
                }

                // Build per-colour masks ONLY for colours involved in an active pair in this tile.
                std::map<uint16_t, BitMask> wideMasks;
                std::map<uint16_t, BitMask> rawMasks;
                for (const uint16_t cid : neededColors) {
                    BitMask m(cw, ch, false);
                    for (int y = 0; y < ch; ++y) {
                        const size_t row = static_cast<size_t>(y) * cw;
                        for (int x = 0; x < cw; ++x) {
                            if (colorIds[row + x] == cid) m.set(x, y, true);
                        }
                    }
                    // Rule 4.1.3: erode by 1.5 * trapWidthPx; thin areas disappear completely.
                    // Dilate back by sqrt(2) * 1.5 * trapWidthPx (+1 px) so 90-degree corners of wide shapes
                    // are preserved without false corner skips or corner notches.
                    const BitMask core = shrinkMask(m, minAreaHalfPx);
                    if (core.anySet()) {
                        const double cornerGrowPx = minAreaHalfPx * 1.45 + 1.0;
                        BitMask wide(cw, ch, false);
                        for (int y0 = 0; y0 < ch; y0 += 512) {
                            const int y1 = std::min(ch, y0 + 512);
                            const BitMask d = dilateMaskStrip(core, cornerGrowPx, y0, y1);
                            for (int y = 0; y < y1 - y0; ++y) {
                                std::copy_n(d.bits.data() + static_cast<size_t>(y) * d.rowBytes, d.rowBytes,
                                            wide.bits.data() + static_cast<size_t>(y0 + y) * wide.rowBytes);
                            }
                        }
                        // Intersect with raw mask so wide only marks pixels belonging to this colour.
                        for (size_t i = 0; i < wide.bits.size(); ++i) wide.bits[i] &= m.bits[i];
                        wideMasks.emplace(cid, std::move(wide));
                    }
                    rawMasks.emplace(cid, std::move(m));
                }

                for (auto& dec : decisions) {
                    auto& accum = pairMap[dec.meta.key];
                    if (accum.meta.key.empty()) accum.meta = dec.meta;
                    else accum.meta.edgePixels += dec.meta.edgePixels;
                    if (!dec.buildStrip) continue;

                    const auto& rawS = rawMasks[dec.spreadId];
                    const auto& rawR = rawMasks[dec.recvId];
                    auto sIt = wideMasks.find(dec.spreadId);
                    auto rIt = wideMasks.find(dec.recvId);

                    // Per-place thin-edge check: count and mark every shared boundary place where either side
                    // is narrower than 3 trap widths, even when both colours also have wide blocks in this tile.
                    int localThinPlaces = 0;
                    for (int y = coreY0; y < coreY1; ++y) {
                        for (int x = coreX0; x < coreX1; ++x) {
                            if (!rawS.get(x, y)) continue;
                            bool nearR = false;
                            for (int d = 1; d <= 3 && !nearR; ++d) {
                                if (rawR.get(x + d, y) || rawR.get(x - d, y) || rawR.get(x, y + d) || rawR.get(x, y - d))
                                    nearR = true;
                            }
                            if (!nearR) continue;
                            const bool sWide = (sIt != wideMasks.end()) && sIt->second.get(x, y);
                            bool rWide = (rIt != wideMasks.end());
                            if (rWide) {
                                rWide = false;
                                for (int d = 1; d <= 3 && !rWide; ++d) {
                                    if (rIt->second.get(x + d, y) || rIt->second.get(x - d, y) ||
                                        rIt->second.get(x, y + d) || rIt->second.get(x, y - d))
                                        rWide = true;
                                }
                            }
                            if (!sWide || !rWide) {
                                ++localThinPlaces;
                                addRectUnion(plan->skippedThinRects,
                                             {(sx0 + x) / scale, (sy0 + y) / scale,
                                              (sx0 + x + 2) / scale, (sy0 + y + 2) / scale});
                            }
                        }
                    }
                    if (localThinPlaces > 0) {
                        ++plan->skippedThinCount;
                        accum.sawAnyThin = true;
                    }

                    if (sIt == wideMasks.end() || rIt == wideMasks.end()) continue;

                    // Build trap strip inside the receiving colour, meeting/slightly overlapping ONLY towards
                    // the receiving colour (never onto white paper) so there is zero gap and no paper ink.
                    BitMask strip(coreX1 - coreX0, coreY1 - coreY0, false);
                    const BitMask grownS = dilateMaskStrip(sIt->second, trapWidthPx + 0.5, coreY0, coreY1);
                    const BitMask edgeOverlap = dilateMaskStrip(sIt->second, 1.0, coreY0, coreY1);
                    const BitMask nearRecv = dilateMaskStrip(rawR, 1.5, coreY0, coreY1);
                    const auto& recvWide = rIt->second;
                    for (int y = 0; y < coreY1 - coreY0; ++y) {
                        const uint8_t* gRow = grownS.bits.data() + static_cast<size_t>(y) * grownS.rowBytes;
                        const uint8_t* eRow = edgeOverlap.bits.data() + static_cast<size_t>(y) * edgeOverlap.rowBytes;
                        const uint8_t* nrRow = nearRecv.bits.data() + static_cast<size_t>(y) * nearRecv.rowBytes;
                        const uint8_t* rRow = recvWide.bits.data() + static_cast<size_t>(coreY0 + y) * recvWide.rowBytes;
                        const size_t cRow = static_cast<size_t>(coreY0 + y) * cw;
                        for (int x = coreX0; x < coreX1; ++x) {
                            // Never place trap ink on white paper!
                            if (colorIds[cRow + x] == 0) continue;
                            const bool inGrown = ((gRow[x >> 3] >> (x & 7)) & 1u) != 0;
                            const bool inRecv = ((rRow[x >> 3] >> (x & 7)) & 1u) != 0;
                            const bool inEdge = ((eRow[x >> 3] >> (x & 7)) & 1u) != 0;
                            const bool towardsRecv = ((nrRow[x >> 3] >> (x & 7)) & 1u) != 0;
                            const bool inSpread = rawS.get(x, coreY0 + y);
                            if ((inGrown && inRecv) || (inEdge && !inSpread && inGrown && towardsRecv)) {
                                strip.set(x - coreX0, y, true);
                            }
                        }
                    }
                    if (!strip.anySet()) continue;

                    auto loops = traceMaskContours(strip, kContourTolPx);
                    if (loops.empty()) continue;
                    double rx0 = 1e9, ry0 = 1e9, rx1 = -1e9, ry1 = -1e9;
                    for (auto& loop : loops) {
                        for (auto& pt : loop.points) {
                            pt.x = (sx0 + coreX0 + pt.x) / scale;
                            pt.y = (sy0 + coreY0 + pt.y) / scale;
                            rx0 = std::min(rx0, pt.x); ry0 = std::min(ry0, pt.y);
                            rx1 = std::max(rx1, pt.x); ry1 = std::max(ry1, pt.y);
                        }
                    }

                    // Spec 4.3: emit one TrapStrip per ink where spread > receive.
                    const TrapColor& sp = colors[dec.spreadId];
                    const TrapColor& rv = colors[dec.recvId];
                    bool addedForPair = false;
                    for (size_t k = 0; k < nInks; ++k) {
                        if (plan->inkExcluded[k]) continue;
                        if (sp.tints[k] > rv.tints[k] && sp.tints[k] >= 2) {
                            TrapStrip ts;
                            ts.pairKey = dec.meta.key;
                            ts.inkIndex = static_cast<int>(k);
                            ts.tint = sp.tints[k];
                            ts.contours = loops;
                            ts.rectPt[0] = rx0; ts.rectPt[1] = ry0; ts.rectPt[2] = rx1; ts.rectPt[3] = ry1;
                            accum.strips.push_back(std::move(ts));
                            addedForPair = true;
                        }
                    }
                    if (addedForPair) accum.hasAnyStrip = true;
                }

                ++doneTiles;
                if (progress) progress(0.9 * doneTiles / totalTiles);
            }
        }

        for (auto& [key, accum] : pairMap) {
            // Fault 7: a pair trapped in one place stays active even if another place was thin.
            if (accum.hasAnyStrip) {
                accum.meta.active = true;
                accum.meta.note = accum.sawAnyThin ? "Trapped (some thin edges skipped)" : "";
            } else if (accum.sawAnyThin) {
                accum.meta.active = false;
                accum.meta.note = "Too thin or small text (< 3 trap widths)";
            }
            plan->pairs.push_back(std::move(accum.meta));
            for (auto& st : accum.strips) plan->strips.push_back(std::move(st));
        }

        if (plan->skippedThinCount > 0)
            plan->warnings.push_back(std::to_string(plan->skippedThinCount) +
                                     " thin or small-text edge(s) were skipped (narrower than 3 trap widths).");
        if (plan->skippedNonFlatCount > 0)
            plan->warnings.push_back("Some edges touch a gradient or image and were skipped.");

        if (progress) progress(1.0);
        if (error) error->clear();
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

namespace {

std::string uniqueResourceName(fz_context* ctx, pdf_obj* dict, const char* prefix) {
    for (int i = 0; i < 10000; ++i) {
        const std::string c = std::string(prefix) + std::to_string(i);
        if (!dict || !pdf_dict_gets(ctx, dict, c.c_str())) return c;
    }
    throw Failure("Could not allocate a unique PDF resource name.");
}

pdf_obj* makePrivateSubdict(fz_context* ctx, pdf_document* doc, pdf_obj* parent, pdf_obj* key) {
    pdf_obj* existing = pdf_dict_get(ctx, parent, key);
    pdf_obj* copy = pdf_is_dict(ctx, existing) ? pdf_copy_dict(ctx, existing) : pdf_new_dict(ctx, doc, 2);
    pdf_obj* ref = pdf_add_object(ctx, doc, copy);
    pdf_drop_obj(ctx, copy);
    pdf_dict_put_drop(ctx, parent, key, ref);
    return pdf_dict_get(ctx, parent, key);
}

/** Finds an existing resource name for Separation ink `spotName` in ColorSpace, or creates one. */
std::string ensureSpotColorSpace(fz_context* ctx, pdf_document* doc, pdf_obj* csDict,
                                 const std::string& spotName, const RgbF& fallbackRgb) {
    if (pdf_is_dict(ctx, csDict)) {
        const int n = pdf_dict_len(ctx, csDict);
        for (int i = 0; i < n; ++i) {
            pdf_obj* key = pdf_dict_get_key(ctx, csDict, i);
            pdf_obj* val = pdf_dict_get_val(ctx, csDict, i);
            if (pdf_is_array(ctx, val) && pdf_array_len(ctx, val) >= 2 &&
                pdf_name_eq(ctx, pdf_array_get(ctx, val, 0), PDF_NAME(Separation))) {
                const char* nm = pdf_to_name(ctx, pdf_array_get(ctx, val, 1));
                if (nm && toLowerAscii(nm) == toLowerAscii(spotName)) {
                    return pdf_to_name(ctx, key);
                }
            }
        }
    }
    const std::string resName = uniqueResourceName(ctx, csDict, "LXTCS");
    const float c = static_cast<float>(std::clamp(1.0 - fallbackRgb.r, 0.0, 1.0));
    const float m = static_cast<float>(std::clamp(1.0 - fallbackRgb.g, 0.0, 1.0));
    const float y = static_cast<float>(std::clamp(1.0 - fallbackRgb.b, 0.0, 1.0));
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
    pdf_array_push_real(ctx, c1, c);
    pdf_array_push_real(ctx, c1, m);
    pdf_array_push_real(ctx, c1, y);
    pdf_array_push_real(ctx, c1, 0.f);
    pdf_dict_put_drop(ctx, fn, PDF_NAME(C1), c1);
    pdf_dict_put_real(ctx, fn, PDF_NAME(N), 1.f);
    pdf_obj* fnRef = pdf_add_object(ctx, doc, fn);
    pdf_drop_obj(ctx, fn);

    pdf_obj* sep = pdf_new_array(ctx, doc, 4);
    pdf_array_push(ctx, sep, PDF_NAME(Separation));
    pdf_array_push_drop(ctx, sep, pdf_new_name(ctx, spotName.c_str()));
    pdf_array_push(ctx, sep, PDF_NAME(DeviceCMYK));
    pdf_array_push_drop(ctx, sep, fnRef);
    pdf_obj* sepRef = pdf_add_object(ctx, doc, sep);
    pdf_drop_obj(ctx, sep);
    pdf_dict_puts_drop(ctx, csDict, resName.c_str(), sepRef);
    return resName;
}

void addTrapOcg(fz_context* ctx, pdf_document* doc, pdf_obj* propDict, const std::string& ocName) {
    pdf_obj* ocg = pdf_new_dict(ctx, doc, 2);
    pdf_dict_put(ctx, ocg, PDF_NAME(Type), PDF_NAME(OCG));
    pdf_dict_put_drop(ctx, ocg, PDF_NAME(Name), pdf_new_text_string(ctx, "Trap"));
    pdf_obj* ocgRef = pdf_add_object(ctx, doc, ocg);
    pdf_drop_obj(ctx, ocg);
    pdf_dict_puts(ctx, propDict, ocName.c_str(), ocgRef);

    // Register in Catalog /OCProperties so viewers/RIPs expose the "Trap" layer.
    pdf_obj* root = pdf_dict_get(ctx, pdf_trailer(ctx, doc), PDF_NAME(Root));
    pdf_obj* ocp = pdf_dict_get(ctx, root, PDF_NAME(OCProperties));
    if (!pdf_is_dict(ctx, ocp)) {
        ocp = pdf_new_dict(ctx, doc, 2);
        pdf_dict_put_drop(ctx, root, PDF_NAME(OCProperties), ocp);
    }
    pdf_obj* ocgs = pdf_dict_get(ctx, ocp, PDF_NAME(OCGs));
    if (!pdf_is_array(ctx, ocgs)) {
        ocgs = pdf_new_array(ctx, doc, 2);
        pdf_dict_put_drop(ctx, ocp, PDF_NAME(OCGs), ocgs);
    }
    pdf_array_push(ctx, ocgs, ocgRef);
    pdf_obj* defCfg = pdf_dict_get(ctx, ocp, PDF_NAME(D));
    if (!pdf_is_dict(ctx, defCfg)) {
        defCfg = pdf_new_dict(ctx, doc, 2);
        pdf_dict_put_drop(ctx, ocp, PDF_NAME(D), defCfg);
    }
    pdf_obj* onArr = pdf_dict_get(ctx, defCfg, PDF_NAME(ON));
    if (!pdf_is_array(ctx, onArr)) {
        onArr = pdf_new_array(ctx, doc, 2);
        pdf_dict_put_drop(ctx, defCfg, PDF_NAME(ON), onArr);
    }
    pdf_array_push(ctx, onArr, ocgRef);
    pdf_drop_obj(ctx, ocgRef);
}

void writeTrapMark(fz_context* ctx, pdf_document* doc, pdf_obj* pageObj,
                   const TrappingOptions& o, const TrappingPlan& plan) {
    char now[32] = {};
    const std::time_t seconds = std::time(nullptr);
    if (const std::tm* utc = std::gmtime(&seconds)) std::strftime(now, sizeof(now), "D:%Y%m%d%H%M%SZ", utc);
    guarded(ctx, [&] {
        pdf_obj* pi = pdf_dict_get(ctx, pageObj, PDF_NAME(PieceInfo));
        if (!pdf_is_dict(ctx, pi)) {
            pi = pdf_new_dict(ctx, doc, 2);
            pdf_dict_put_drop(ctx, pageObj, PDF_NAME(PieceInfo), pi);
        }
        pdf_obj* lx = pdf_dict_gets(ctx, pi, "LibreXpress");
        if (!pdf_is_dict(ctx, lx)) {
            lx = pdf_new_dict(ctx, doc, 2);
            pdf_dict_puts_drop(ctx, pi, "LibreXpress", lx);
        }
        if (now[0]) pdf_dict_puts_drop(ctx, lx, "LastModified", pdf_new_text_string(ctx, now));
        pdf_obj* priv = pdf_dict_get(ctx, lx, PDF_NAME(Private));
        if (!pdf_is_dict(ctx, priv)) {
            priv = pdf_new_dict(ctx, doc, 4);
            pdf_dict_put_drop(ctx, lx, PDF_NAME(Private), priv);
        }
        pdf_obj* tr = pdf_new_dict(ctx, doc, 4);
        pdf_dict_puts_drop(ctx, tr, "WidthMm", pdf_new_real(ctx, static_cast<float>(o.widthMm)));
        pdf_dict_puts_drop(ctx, tr, "Pairs", pdf_new_int(ctx, static_cast<int>(plan.pairs.size())));
        pdf_dict_puts_drop(ctx, tr, "Strips", pdf_new_int(ctx, static_cast<int>(plan.strips.size())));
        pdf_dict_puts_drop(ctx, priv, "Trapping", tr);
    });
}

void wrapAndAppendTrapOps(fz_context* ctx, pdf_document* doc, pdf_obj* pageObj, const std::string& trapOps) {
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
            const std::string tail = "\nQ\n" + trapOps;
            addBytes(tail.data(), tail.size());
            pdf_dict_put(ctx, pageObj, PDF_NAME(Contents), array);
        }
        fz_always(ctx) pdf_drop_obj(ctx, array);
        fz_catch(ctx) fz_rethrow(ctx);
    });
}

void writeTrappingPdf(const std::string& input, const std::string& output,
                      const TrappingOptions& o, const TrappingPlan& plan) {
    OpenPdf pdf(input, o.pageIndex);
    std::string gsName, ocName;
    std::map<int, std::string> spotCsNames;

    guarded(pdf.ctx, [&] {
        pdf_obj* inherited = pdf_dict_get_inheritable(pdf.ctx, pdf.page->obj, PDF_NAME(Resources));
        pdf_obj* resCopy = pdf_is_dict(pdf.ctx, inherited) ? pdf_copy_dict(pdf.ctx, inherited) : pdf_new_dict(pdf.ctx, pdf.doc, 2);
        pdf_obj* resRef = pdf_add_object(pdf.ctx, pdf.doc, resCopy);
        pdf_drop_obj(pdf.ctx, resCopy);
        pdf_dict_put_drop(pdf.ctx, pdf.page->obj, PDF_NAME(Resources), resRef);
        pdf_obj* res = pdf_dict_get(pdf.ctx, pdf.page->obj, PDF_NAME(Resources));

        pdf_obj* gsDict = makePrivateSubdict(pdf.ctx, pdf.doc, res, PDF_NAME(ExtGState));
        gsName = uniqueResourceName(pdf.ctx, gsDict, "LXTGS");
        pdf_obj* gs = pdf_new_dict(pdf.ctx, pdf.doc, 5);
        pdf_dict_put(pdf.ctx, gs, PDF_NAME(Type), PDF_NAME(ExtGState));
        pdf_dict_put_bool(pdf.ctx, gs, PDF_NAME(OP), 1);
        pdf_dict_put_bool(pdf.ctx, gs, PDF_NAME(op), 1);
        pdf_dict_put_int(pdf.ctx, gs, PDF_NAME(OPM), 1);
        pdf_dict_put(pdf.ctx, gs, PDF_NAME(BM), PDF_NAME(Normal));
        pdf_obj* gsRef = pdf_add_object(pdf.ctx, pdf.doc, gs);
        pdf_drop_obj(pdf.ctx, gs);
        pdf_dict_puts_drop(pdf.ctx, gsDict, gsName.c_str(), gsRef);

        pdf_obj* propDict = makePrivateSubdict(pdf.ctx, pdf.doc, res, PDF_NAME(Properties));
        ocName = uniqueResourceName(pdf.ctx, propDict, "LXTrap");
        addTrapOcg(pdf.ctx, pdf.doc, propDict, ocName);

        pdf_obj* csDict = makePrivateSubdict(pdf.ctx, pdf.doc, res, PDF_NAME(ColorSpace));
        for (const auto& strip : plan.strips) {
            if (strip.inkIndex < 0 || strip.inkIndex >= static_cast<int>(plan.inks.size())) continue;
            const auto& ink = plan.inks[strip.inkIndex];
            if (ink.kind == kInkSpot && spotCsNames.find(strip.inkIndex) == spotCsNames.end()) {
                spotCsNames[strip.inkIndex] = ensureSpotColorSpace(pdf.ctx, pdf.doc, csDict, ink.name, ink.rgb);
            }
        }
    });

    const Matrix toPdf = pdf.toView.inverse();
    std::ostringstream ops;
    ops.imbue(std::locale::classic());
    ops << "q\n/OC /" << ocName << " BDC\n/" << gsName << " gs\n";
    for (const auto& strip : plan.strips) {
        if (strip.inkIndex < 0 || strip.inkIndex >= static_cast<int>(plan.inks.size())) continue;
        if (strip.contours.empty() || strip.tint == 0) continue;
        const auto& ink = plan.inks[strip.inkIndex];
        const double t = strip.tint / 255.0;
        switch (ink.kind) {
            case kInkCyan:    ops << formatReal(t) << " 0 0 0 k\n"; break;
            case kInkMagenta: ops << "0 " << formatReal(t) << " 0 0 k\n"; break;
            case kInkYellow:  ops << "0 0 " << formatReal(t) << " 0 k\n"; break;
            case kInkBlack:   ops << "0 0 0 " << formatReal(t) << " k\n"; break;
            case kInkSpot:
                ops << "/" << spotCsNames[strip.inkIndex] << " cs " << formatReal(t) << " scn\n";
                break;
        }
        for (const auto& loop : strip.contours) {
            if (loop.points.size() < 3) continue;
            for (size_t i = 0; i < loop.points.size(); ++i) {
                const auto [px, py] = toPdf.apply(loop.points[i].x, loop.points[i].y);
                ops << formatReal(px) << ' ' << formatReal(py) << (i == 0 ? " m\n" : " l\n");
            }
            ops << "h\n";
        }
        ops << "f*\n";
    }
    ops << "EMC\nQ\n";

    wrapAndAppendTrapOps(pdf.ctx, pdf.doc, pdf.page->obj, ops.str());
    writeTrapMark(pdf.ctx, pdf.doc, pdf.page->obj, o, plan);

    guarded(pdf.ctx, [&] {
        pdf_write_options wo = pdf_default_write_options;
        wo.do_garbage = 2;
        wo.do_compress = 1;
        pdf_save_document(pdf.ctx, pdf.doc, output.c_str(), &wo);
    });
}

int findPlaneIndex(const PageSeparation& page, const LayoutInk& want) {
    const std::string wt = toLowerAscii(layoutInkTitle(want));
    for (size_t i = 0; i < page.planes.size(); ++i) {
        if (page.planes[i].kind == want.kind &&
            (want.kind != kInkSpot || toLowerAscii(page.planes[i].name) == toLowerAscii(want.name)))
            return static_cast<int>(i);
        if (toLowerAscii(layoutInkTitle({page.planes[i].kind, page.planes[i].name, page.planes[i].rgb})) == wt)
            return static_cast<int>(i);
    }
    return -1;
}

void rasterizeLoopEvenOdd(BitMask* mask, const ShapeLoop& loop, double originX, double originY, double scale) {
    if (loop.points.size() < 3) return;
    double minY = 1e9, maxY = -1e9;
    for (const auto& p : loop.points) {
        minY = std::min(minY, (p.y - originY) * scale);
        maxY = std::max(maxY, (p.y - originY) * scale);
    }
    const int y0 = std::max(0, static_cast<int>(std::floor(minY)));
    const int y1 = std::min(mask->height - 1, static_cast<int>(std::ceil(maxY)));
    std::vector<double> xs;
    for (int y = y0; y <= y1; ++y) {
        const double sy = y + 0.5;
        xs.clear();
        const size_t n = loop.points.size();
        for (size_t i = 0; i < n; ++i) {
            const auto& a = loop.points[i];
            const auto& b = loop.points[(i + 1) % n];
            const double ay = (a.y - originY) * scale, by = (b.y - originY) * scale;
            if ((ay <= sy && by > sy) || (by <= sy && ay > sy)) {
                const double ax = (a.x - originX) * scale, bx = (b.x - originX) * scale;
                xs.push_back(ax + (sy - ay) * (bx - ax) / (by - ay));
            }
        }
        std::sort(xs.begin(), xs.end());
        for (size_t i = 0; i + 1 < xs.size(); i += 2) {
            const int x0 = std::max(0, static_cast<int>(std::ceil(xs[i] - 0.5)));
            const int x1 = std::min(mask->width, static_cast<int>(std::ceil(xs[i + 1] - 0.5)));
            for (int x = x0; x < x1; ++x) mask->set(x, y, !mask->get(x, y));
        }
    }
}

}  // namespace

bool checkTrapping(const std::string& input, const std::string& output, const TrappingOptions& o,
                   const TrappingPlan& plan, const CancellationToken& cancel,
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

        const double scale = 1200.0 / 72.0;
        const double trapWidthPx = o.widthMm * kPtPerMm * scale;
        const double minAreaHalfPx = 1.5 * trapWidthPx;
        const double tolPx = 0.03 * kPtPerMm * scale;  // spec section 6: 0.03 mm tolerance
        const int padPx = static_cast<int>(std::ceil(2.0 * trapWidthPx)) + 4;
        const int coreStep = kMaxTilePx - 2 * padPx;
        const double wPt = origPdf.widthPt, hPt = origPdf.heightPt;
        const int widthPx = std::max(1, static_cast<int>(std::ceil(wPt * scale)));
        const int heightPx = std::max(1, static_cast<int>(std::ceil(hPt * scale)));

        // Index active pairs from the plan by their canonical key (we use ONLY colour identity & direction,
        // NOT the plan's own strip contours, to measure trap width independently from the original page).
        std::map<std::string, const TrapPair*> activePairs;
        for (const auto& pair : plan.pairs) {
            if (pair.active) activePairs[pair.key] = &pair;
        }

        const int tilesX = (widthPx + coreStep - 1) / coreStep;
        const int tilesY = (heightPx + coreStep - 1) / coreStep;
        const int totalTiles = tilesX * tilesY;
        int done = 0;

        for (int ty = 0; ty < tilesY; ++ty) {
            for (int tx = 0; tx < tilesX; ++tx) {
                if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
                const int cx0 = tx * coreStep;
                const int cy0 = ty * coreStep;
                const int cx1 = std::min(widthPx, cx0 + coreStep);
                const int cy1 = std::min(heightPx, cy0 + coreStep);
                const int sx0 = std::max(0, cx0 - padPx);
                const int sy0 = std::max(0, cy0 - padPx);
                const int sx1 = std::min(widthPx, cx1 + padPx);
                const int sy1 = std::min(heightPx, cy1 + padPx);
                const int coreX0 = cx0 - sx0;
                const int coreY0 = cy0 - sy0;
                const int coreX1 = cx1 - sx0;
                const int coreY1 = cy1 - sy0;
                const double x0 = sx0 / scale, y0 = sy0 / scale;
                const double x1 = sx1 / scale, y1 = sy1 / scale;

                PageSeparation origTile, outTile;
                int c1 = 0, c2 = 0;
                if (!origEng.extractRegionKeepingPage(o.pageIndex, static_cast<float>(x0), static_cast<float>(y0),
                                                      static_cast<float>(x1), static_cast<float>(y1),
                                                      static_cast<float>(scale), &origTile, &err, RenderUsage::Print, &c1))
                    throw Failure(err);
                if (!outEng.extractRegionKeepingPage(o.pageIndex, static_cast<float>(x0), static_cast<float>(y0),
                                                     static_cast<float>(x1), static_cast<float>(y1),
                                                     static_cast<float>(scale), &outTile, &err, RenderUsage::Print, &c2))
                    throw Failure(err);
                if (c1 > 0 || c2 > 0) throw Failure("Part of the page content is damaged and could not be checked.");

                // Check 4: no ink added or removed.
                if (origTile.planes.size() != outTile.planes.size())
                    throw Failure("The finished file has a different number of ink plates than the original.");

                const int cw = std::min(origTile.widthPx, outTile.widthPx);
                const int ch = std::min(origTile.heightPx, outTile.heightPx);
                const size_t nInks = origTile.planes.size();

                // Map original tile pixels to compact colour IDs using the plan's ink exclusions.
                std::vector<bool> excl(nInks, false);
                for (size_t p = 0; p < nInks && p < plan.inkExcluded.size(); ++p) excl[p] = plan.inkExcluded[p];

                // Build per-ink allowed-gain & must-have-trap masks directly from the ORIGINAL page edges.
                std::vector<BitMask> mayGainByInk(nInks);
                std::vector<bool> hasPairForInk(nInks, false);

                struct PairMaskInfo {
                    int inkIndex = -1;
                    uint8_t tint = 0;
                    BitMask mustHave;
                };
                std::vector<PairMaskInfo> pairChecks;

                if (!activePairs.empty()) {
                    // Identify pixels belonging to any active pair's colorA or colorB.
                    std::map<std::vector<uint8_t>, BitMask> rawByTint;
                    std::map<std::vector<uint8_t>, BitMask> wideByTint;
                    for (const auto& [key, pair] : activePairs) {
                        rawByTint.try_emplace(pair->colorA.tints, BitMask(cw, ch, false));
                        rawByTint.try_emplace(pair->colorB.tints, BitMask(cw, ch, false));
                    }
                    std::vector<uint8_t> tmp(nInks, 0);
                    for (int y = 0; y < ch; ++y) {
                        const size_t row = static_cast<size_t>(y) * origTile.widthPx;
                        for (int x = 0; x < cw; ++x) {
                            const size_t idx = row + x;
                            for (size_t p = 0; p < nInks; ++p)
                                tmp[p] = excl[p] ? 0 : quantizeInk(origTile.planes[p].pixels[idx]);
                            auto it = rawByTint.find(tmp);
                            if (it != rawByTint.end()) it->second.set(x, y, true);
                        }
                    }
                    for (auto& [tints, raw] : rawByTint) {
                        if (!raw.anySet()) continue;
                        const BitMask core = shrinkMask(raw, minAreaHalfPx);
                        if (!core.anySet()) continue;
                        const double cornerGrowPx = minAreaHalfPx * 1.45 + 1.0;
                        BitMask wide(cw, ch, false);
                        for (int y0s = 0; y0s < ch; y0s += 512) {
                            const int y1s = std::min(ch, y0s + 512);
                            const BitMask d = dilateMaskStrip(core, cornerGrowPx, y0s, y1s);
                            for (int y = 0; y < y1s - y0s; ++y) {
                                std::copy_n(d.bits.data() + static_cast<size_t>(y) * d.rowBytes, d.rowBytes,
                                            wide.bits.data() + static_cast<size_t>(y0s + y) * wide.rowBytes);
                            }
                        }
                        for (size_t i = 0; i < wide.bits.size(); ++i) wide.bits[i] &= raw.bits[i];
                        wideByTint.emplace(tints, std::move(wide));
                    }
                    for (const auto& [key, pair] : activePairs) {
                        const bool aToB = (pair->direction == TrapDirection::AToB) ||
                                          (pair->direction == TrapDirection::Auto && pair->colorA.density <= pair->colorB.density);
                        const TrapColor& sp = aToB ? pair->colorA : pair->colorB;
                        const TrapColor& rv = aToB ? pair->colorB : pair->colorA;
                        auto sIt = wideByTint.find(sp.tints);
                        auto rIt = wideByTint.find(rv.tints);
                        if (sIt == wideByTint.end() || rIt == wideByTint.end()) continue;
                        const auto& rawS = rawByTint[sp.tints];
                        const auto& rawR = rawByTint[rv.tints];
                        const BitMask grown = dilateMaskStrip(sIt->second, trapWidthPx + 0.5, coreY0, coreY1);
                        const BitMask edgeOverlap = dilateMaskStrip(sIt->second, 1.0, coreY0, coreY1);
                        const BitMask nearRecv = dilateMaskStrip(rawR, 1.5, coreY0, coreY1);
                        const int cH = coreY1 - coreY0;
                        const int cW = coreX1 - coreX0;
                        BitMask expected(cW, cH, false);
                        for (int y = 0; y < cH; ++y) {
                            const uint8_t* gRow = grown.bits.data() + static_cast<size_t>(y) * grown.rowBytes;
                            const uint8_t* eRow = edgeOverlap.bits.data() + static_cast<size_t>(y) * edgeOverlap.rowBytes;
                            const uint8_t* nrRow = nearRecv.bits.data() + static_cast<size_t>(y) * nearRecv.rowBytes;
                            const uint8_t* rRow = rIt->second.bits.data() + static_cast<size_t>(coreY0 + y) * rIt->second.rowBytes;
                            for (int x = coreX0; x < coreX1; ++x) {
                                const bool inGrown = ((gRow[x >> 3] >> (x & 7)) & 1u) != 0;
                                const bool inRecv = ((rRow[x >> 3] >> (x & 7)) & 1u) != 0;
                                const bool inEdge = ((eRow[x >> 3] >> (x & 7)) & 1u) != 0;
                                const bool towardsRecv = ((nrRow[x >> 3] >> (x & 7)) & 1u) != 0;
                                if ((inGrown && inRecv) || (inEdge && !rawS.get(x, coreY0 + y) && inGrown && towardsRecv))
                                    expected.set(x - coreX0, y, true);
                            }
                        }
                        if (!expected.anySet()) continue;
                        const BitMask allowed = dilateMaskStrip(expected, tolPx + 0.5, 0, cH);
                        const BitMask required = shrinkMask(expected, tolPx + 0.5);
                        for (size_t k = 0; k < nInks; ++k) {
                            if (excl[k]) continue;
                            if (sp.tints[k] > rv.tints[k] && sp.tints[k] >= 2) {
                                if (!hasPairForInk[k]) {
                                    mayGainByInk[k] = BitMask(cW, cH, false);
                                    hasPairForInk[k] = true;
                                }
                                orMask(&mayGainByInk[k], allowed);
                                if (required.anySet()) {
                                    pairChecks.push_back({static_cast<int>(k), sp.tints[k], required});
                                }
                            }
                        }
                    }
                }

                // Check 1 (no plate loses ink), Check 2 (gain <= width + 0.03 mm), Check 4 (excluded unchanged).
                for (size_t p = 0; p < nInks; ++p) {
                    const LayoutInk ink{origTile.planes[p].kind, origTile.planes[p].name, origTile.planes[p].rgb};
                    const int outIdx = findPlaneIndex(outTile, ink);
                    if (outIdx < 0)
                        throw Failure("Ink plate \"" + layoutInkTitle(ink) + "\" is missing in the finished file.");
                    const auto& origPix = origTile.planes[p].pixels;
                    const auto& outPix = outTile.planes[outIdx].pixels;
                    for (int y = coreY0; y < coreY1 && y < ch; ++y) {
                        const size_t row = static_cast<size_t>(y) * origTile.widthPx;
                        const size_t outRow = static_cast<size_t>(y) * outTile.widthPx;
                        for (int x = coreX0; x < coreX1 && x < cw; ++x) {
                            const int ov = origPix[row + x];
                            const int nv = outPix[outRow + x];
                            if (nv + 2 < ov)
                                throw Failure("Ink plate \"" + layoutInkTitle(ink) + "\" lost ink after trapping.");
                            const bool isAaEdge = (ov > 8 && ov < 247);
                            const int gainTol = isAaEdge ? 8 : 4;
                            if (nv > ov + gainTol) {
                                if (excl[p])
                                    throw Failure("Excluded ink \"" + layoutInkTitle(ink) + "\" changed after trapping.");
                                // Check 2 (paper safety): refuse ANY ink gain on white paper beyond the original edge pixel,
                                // and refuse any gain on paper outside allowed trap strips.
                                bool allOrigZero = true;
                                for (size_t q = 0; q < nInks; ++q) {
                                    if (origTile.planes[q].pixels[row + x] > 0) {
                                        allOrigZero = false;
                                        break;
                                    }
                                }
                                if (allOrigZero) {
                                    bool touchesInked = false;
                                    for (int dy = -1; dy <= 1 && !touchesInked; ++dy) {
                                        const int ny = y + dy;
                                        if (ny < 0 || ny >= ch) continue;
                                        const size_t nRow = static_cast<size_t>(ny) * origTile.widthPx;
                                        for (int dx = -1; dx <= 1; ++dx) {
                                            const int nx = x + dx;
                                            if (nx < 0 || nx >= cw || (dx == 0 && dy == 0)) continue;
                                            for (size_t q = 0; q < nInks; ++q) {
                                                if (origTile.planes[q].pixels[nRow + nx] > 0) {
                                                    touchesInked = true;
                                                    break;
                                                }
                                            }
                                            if (touchesInked) break;
                                        }
                                    }
                                    if (!touchesInked) {
                                        throw Failure("Ink plate \"" + layoutInkTitle(ink) +
                                                      "\" gained ink on white paper.");
                                    }
                                }
                                if (!hasPairForInk[p] || !mayGainByInk[p].get(x - coreX0, y - coreY0))
                                    throw Failure("Ink plate \"" + layoutInkTitle(ink) +
                                                  "\" gained ink outside the allowed trap width (" +
                                                  formatReal(o.widthMm + 0.03) + " mm).");
                            }
                        }
                    }
                }

                // Check 3: every required trap pixel (within widthMm - 0.03 mm of the ORIGINAL colour edge) MUST be present!
                for (const auto& pc : pairChecks) {
                    const LayoutInk& ink = plan.inks[pc.inkIndex];
                    const int outIdx = findPlaneIndex(outTile, ink);
                    if (outIdx < 0) throw Failure("Trap ink \"" + layoutInkTitle(ink) + "\" is missing.");
                    const auto& outPix = outTile.planes[outIdx].pixels;
                    const int minExpected = std::max(1, static_cast<int>(pc.tint) - 16);
                    for (int y = 0; y < pc.mustHave.height && (coreY0 + y) < ch; ++y) {
                        const size_t outRow = static_cast<size_t>(coreY0 + y) * outTile.widthPx;
                        for (int x = 0; x < pc.mustHave.width && (coreX0 + x) < cw; ++x) {
                            if (pc.mustHave.get(x, y) && outPix[outRow + coreX0 + x] < minExpected) {
                                throw Failure("A trap is missing or narrower than " +
                                              formatReal(std::max(0.0, o.widthMm - 0.03)) + " mm.");
                            }
                        }
                    }
                }

                ++done;
                if (progress) progress(1.0 * done / totalTiles);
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

bool writeTrapping(const std::string& input, const std::string& output, const TrappingOptions& o,
                   const TrappingPlan& plan, const pexport::FileStat* expectedSource,
                   const CancellationToken& cancel, const std::function<void(double)>& progress,
                   PdfPublishResult* result, std::string* error,
                   const std::shared_ptr<pexport::IFileOps>& fileOps) {
    if (result) *result = {};
    try {
        if (plan.strips.empty()) throw Failure("There are no active traps to write.");
        const auto ops = fileOps ? fileOps : pexport::makeWinFileOps();
        const auto writer = [&](const std::string& staged, std::string* wErr) {
            try {
                writeTrappingPdf(input, staged, o, plan);
                return true;
            } catch (const std::exception& e) {
                if (wErr) *wErr = e.what();
                return false;
            }
        };
        const auto verifier = [&](const std::string& staged, std::string* vErr) {
            return checkTrapping(input, staged, o, plan, cancel, progress, vErr);
        };
        PdfPublishResult pub;
        if (!publishVerifiedPdf(input, output, "trapping", expectedSource, cancel, ops, writer, verifier, &pub, error))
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
