#include "export/ExportRasterizer.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "export/ExportInk.h"
#include "export/ExportFileOps.h"
#include "export/Sha256.h"

#if defined(PDFFIX_HAVE_MUPDF) && PDFFIX_HAVE_MUPDF

extern "C" {
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
}
#include "MupdfContext.h"

namespace pdffix::pexport {

bool mupdfAvailable() { return true; }

namespace {

// ---------------------------------------------------------------------------------------------------------------------------
// MuPDF helpers. Every fz_try block lives in a small function whose locals are plain data (setjmp/longjmp rules); results leave
// through out-parameters and an Err buffer. C++ objects (strings, vectors) are never alive across an fz_try in this file.
// ---------------------------------------------------------------------------------------------------------------------------
struct Err {
    char msg[300];
    Err() { msg[0] = 0; }
};
void catchMsg(fz_context* ctx, Err* e) {
    std::snprintf(e->msg, sizeof e->msg, "%s", fz_caught_message(ctx));
}

constexpr int kMaxSepNames = 256;
constexpr int kSepNameLen = 160;

struct DiagnosticState {
    std::atomic<unsigned> warnings{0};
    std::atomic<unsigned> contentErrors{0};
    bool allowOutputIntentCmsError = false;
    std::mutex mu;
    std::string firstError;
};

bool isContentAffectingWarning(const char* msg) {
    if (!msg) return false;
    std::string s(msg);
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    static constexpr const char* kNeedles[] = {
        "premature end", "zlib", "flate", "corrupt", "truncated", "cannot decode",
        "damaged", "jpx", "openjpeg", "dct", "jbig2", "ccitt", "lzw",
        "padding", "out of range", "underflow", "overflow", "bad image"
    };
    for (const char* n : kNeedles) {
        if (s.find(n) != std::string::npos) return true;
    }
    return false;
}

void onMupdfError(void* user, const char* msg) {
    auto* ds = static_cast<DiagnosticState*>(user);
    if (ds->allowOutputIntentCmsError && msg && std::strstr(msg, "cmsOpenProfileFromMem") != nullptr) {
        ds->warnings.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    ds->contentErrors.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard<std::mutex> l(ds->mu);
    if (ds->firstError.empty() && msg) ds->firstError = msg;
}

void onMupdfWarning(void* user, const char* msg) {
    auto* ds = static_cast<DiagnosticState*>(user);
    if (isContentAffectingWarning(msg)) {
        ds->contentErrors.fetch_add(1, std::memory_order_relaxed);
        std::lock_guard<std::mutex> l(ds->mu);
        if (ds->firstError.empty() && msg) ds->firstError = msg;
    } else {
        ds->warnings.fetch_add(1, std::memory_order_relaxed);
    }
}

struct RawPage {
    float media[4], crop[4], trim[4], bleed[4], art[4];
    int hasMedia, hasCrop, hasTrim, hasBleed, hasArt;
    int rotate;
    float userUnit;
    int sepCount;                 // total declared spots (may exceed kMaxSepNames)
    int usesOverprint;
    char sepNames[kMaxSepNames][kSepNameLen];
};

int h_registerHandlers(fz_context* ctx, Err* e) {
    fz_try(ctx) { fz_register_document_handlers(ctx); }
    fz_catch(ctx) { catchMsg(ctx, e); return 0; }
    return 1;
}

int h_openDoc(fz_context* ctx, const char* path, fz_document** out, int* needsPassword, int* isPdf, int* pages, Err* e) {
    fz_document* doc = nullptr;
    fz_var(doc);
    *out = nullptr;
    fz_try(ctx) {
        doc = fz_open_document(ctx, path);
        *needsPassword = fz_needs_password(ctx, doc);
        *isPdf = pdf_specifics(ctx, doc) != nullptr;
        *pages = *needsPassword ? 0 : fz_count_pages(ctx, doc);
    }
    fz_catch(ctx) {
        fz_drop_document(ctx, doc);
        catchMsg(ctx, e);
        return 0;
    }
    *out = doc;
    return 1;
}

bool readRect(fz_context* ctx, pdf_obj* arr, float out[4]) {
    if (!arr || !pdf_is_array(ctx, arr) || pdf_array_len(ctx, arr) < 4) return false;
    for (int i = 0; i < 4; ++i) out[i] = pdf_to_real(ctx, pdf_array_get(ctx, arr, i));
    return true;
}

int h_readRawPage(fz_context* ctx, fz_document* doc, int pageIndex, int wantSeps, RawPage* out, Err* e) {
    fz_page* page = nullptr;
    fz_separations* seps = nullptr;
    fz_var(page);
    fz_var(seps);
    std::memset(out, 0, sizeof *out);
    out->userUnit = 1.0f;
    fz_try(ctx) {
        pdf_document* pdoc = pdf_specifics(ctx, doc);
        if (!pdoc) fz_throw(ctx, FZ_ERROR_ARGUMENT, "not a PDF document");
        pdf_obj* po = pdf_lookup_page_obj(ctx, pdoc, pageIndex);
        if (!po) fz_throw(ctx, FZ_ERROR_ARGUMENT, "page %d has no page object", pageIndex);
        out->hasMedia = readRect(ctx, pdf_dict_get_inheritable(ctx, po, PDF_NAME(MediaBox)), out->media);
        out->hasCrop = readRect(ctx, pdf_dict_get_inheritable(ctx, po, PDF_NAME(CropBox)), out->crop);
        out->hasTrim = readRect(ctx, pdf_dict_get(ctx, po, PDF_NAME(TrimBox)), out->trim);
        out->hasBleed = readRect(ctx, pdf_dict_get(ctx, po, PDF_NAME(BleedBox)), out->bleed);
        out->hasArt = readRect(ctx, pdf_dict_get(ctx, po, PDF_NAME(ArtBox)), out->art);
        out->rotate = pdf_dict_get_inheritable_int(ctx, po, PDF_NAME(Rotate));
        pdf_obj* uu = pdf_dict_get(ctx, po, PDF_NAME(UserUnit));
        if (uu && pdf_is_number(ctx, uu)) out->userUnit = pdf_to_real(ctx, uu);
        if (wantSeps) {
            page = fz_load_page(ctx, doc, pageIndex);
            seps = fz_page_separations(ctx, page);
            out->usesOverprint = fz_page_uses_overprint(ctx, page);
            if (seps) {
                out->sepCount = fz_count_separations(ctx, seps);
                for (int i = 0; i < out->sepCount && i < kMaxSepNames; ++i) {
                    const char* n = fz_separation_name(ctx, seps, i);
                    std::snprintf(out->sepNames[i], kSepNameLen, "%s", n ? n : "");
                }
            }
        }
    }
    fz_always(ctx) {
        fz_drop_separations(ctx, seps);
        fz_drop_page(ctx, page);
    }
    fz_catch(ctx) {
        catchMsg(ctx, e);
        return 0;
    }
    return 1;
}

/** Copies the first usable OutputIntent profile (malloc'd, caller frees) and reports how many OutputIntent dictionaries exist. */
int h_outputIntent(fz_context* ctx, fz_document* doc, unsigned char** data, size_t* size, int* count, Err* e) {
    fz_buffer* buf = nullptr;
    fz_var(buf);
    *data = nullptr; *size = 0; *count = 0;
    fz_try(ctx) {
        pdf_document* pdoc = pdf_specifics(ctx, doc);
        if (pdoc) {
            pdf_obj* root = pdf_dict_get(ctx, pdf_trailer(ctx, pdoc), PDF_NAME(Root));
            pdf_obj* ois = pdf_dict_get(ctx, root, PDF_NAME(OutputIntents));
            if (ois && pdf_is_array(ctx, ois)) {
                const int n = pdf_array_len(ctx, ois);
                *count = n;
                for (int i = 0; i < n && !*data; ++i) {
                    pdf_obj* prof = pdf_dict_get(ctx, pdf_array_get(ctx, ois, i), PDF_NAME(DestOutputProfile));
                    if (prof && pdf_is_stream(ctx, prof)) {
                        buf = pdf_load_stream(ctx, prof);
                        unsigned char* p = nullptr;
                        const size_t len = fz_buffer_storage(ctx, buf, &p);
                        if (len > 0 && p) {
                            *data = static_cast<unsigned char*>(std::malloc(len));
                            if (*data) { std::memcpy(*data, p, len); *size = len; }
                        }
                        fz_drop_buffer(ctx, buf);
                        buf = nullptr;
                    }
                }
            }
        }
    }
    fz_always(ctx) { fz_drop_buffer(ctx, buf); }
    fz_catch(ctx) {
        catchMsg(ctx, e);
        std::free(*data); *data = nullptr; *size = 0;
        return 0;
    }
    return 1;
}

int h_newIccColorspace(fz_context* ctx, int kind, const unsigned char* data, size_t size, fz_colorspace** out, Err* e) {
    fz_buffer* buf = nullptr;
    fz_colorspace* cs = nullptr;
    fz_var(buf);
    fz_var(cs);
    *out = nullptr;
    fz_try(ctx) {
        buf = fz_new_buffer_from_copied_data(ctx, data, size);
        const enum fz_colorspace_type t = kind == 4 ? FZ_COLORSPACE_CMYK : kind == 3 ? FZ_COLORSPACE_RGB : FZ_COLORSPACE_GRAY;
        cs = fz_new_icc_colorspace(ctx, t, 0, nullptr, buf);
        if (fz_colorspace_n(ctx, cs) != kind) fz_throw(ctx, FZ_ERROR_ARGUMENT, "ICC profile has %d components, expected %d", fz_colorspace_n(ctx, cs), kind);
    }
    fz_always(ctx) { fz_drop_buffer(ctx, buf); }
    fz_catch(ctx) {
        fz_drop_colorspace(ctx, cs);
        catchMsg(ctx, e);
        return 0;
    }
    *out = cs;
    return 1;
}

struct PageState {
    fz_page* page = nullptr;
    fz_display_list* list = nullptr;
    fz_separations* seps = nullptr;
    fz_matrix ctm = fz_identity;
    int widthPx = 0, heightPx = 0;
    float boundW = 0, boundH = 0;
    int usesOverprint = 0;
    int interpretErrors = 0;
    bool bandedSafe = true;
    char bandedUnsafeReason[160] = {};
    int pageIndex = -1;
    int box = -1;
    double dpi = 0;
};

struct ClassifyDevice {
    fz_device super;
    bool safe = true;
    char reason[160] = {};
    void markUnsafe(const char* r) {
        if (safe) {
            safe = false;
            std::snprintf(reason, sizeof reason, "%s", r);
        }
    }
};

void clsStrokePath(fz_context*, fz_device* dev, const fz_path*, const fz_stroke_state*, fz_matrix, fz_colorspace*, const float*, float, fz_color_params) {
    reinterpret_cast<ClassifyDevice*>(dev)->markUnsafe("stroked path or hairline");
}
void clsClipStrokePath(fz_context*, fz_device* dev, const fz_path*, const fz_stroke_state*, fz_matrix, fz_rect) {
    reinterpret_cast<ClassifyDevice*>(dev)->markUnsafe("stroked clip path");
}
void clsStrokeText(fz_context*, fz_device* dev, const fz_text*, const fz_stroke_state*, fz_matrix, fz_colorspace*, const float*, float, fz_color_params) {
    reinterpret_cast<ClassifyDevice*>(dev)->markUnsafe("stroked text");
}
void clsClipStrokeText(fz_context*, fz_device* dev, const fz_text*, const fz_stroke_state*, fz_matrix, fz_rect) {
    reinterpret_cast<ClassifyDevice*>(dev)->markUnsafe("stroked text clip");
}
void clsFillText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix, fz_colorspace*, const float*, float, fz_color_params) {
    if (!text) return;
    for (const fz_text_span* span = text->head; span; span = span->next) {
        if (span->font && fz_font_t3_procs(ctx, span->font) != nullptr) {
            reinterpret_cast<ClassifyDevice*>(dev)->markUnsafe("Type 3 font glyph content");
            return;
        }
    }
}
void clsClipText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix, fz_rect) {
    if (!text) return;
    for (const fz_text_span* span = text->head; span; span = span->next) {
        if (span->font && fz_font_t3_procs(ctx, span->font) != nullptr) {
            reinterpret_cast<ClassifyDevice*>(dev)->markUnsafe("Type 3 font clip text");
            return;
        }
    }
}
void clsFillImage(fz_context*, fz_device* dev, fz_image*, fz_matrix, float, fz_color_params) {
    reinterpret_cast<ClassifyDevice*>(dev)->markUnsafe("raster image");
}
void clsFillImageMask(fz_context*, fz_device* dev, fz_image*, fz_matrix, fz_colorspace*, const float*, float, fz_color_params) {
    reinterpret_cast<ClassifyDevice*>(dev)->markUnsafe("raster image mask");
}
void clsClipImageMask(fz_context*, fz_device* dev, fz_image*, fz_matrix, fz_rect) {
    reinterpret_cast<ClassifyDevice*>(dev)->markUnsafe("raster image clip mask");
}
int clsBeginTile(fz_context*, fz_device*, fz_rect, fz_rect, float, float, fz_matrix, int, int) { return 0; }  // 0 = not cached; execute tile body

void h_classifyDisplayList(fz_context* ctx, fz_display_list* list, fz_matrix ctm, PageState* st) {
    ClassifyDevice* cd = nullptr;
    fz_device* dev = nullptr;
    fz_var(dev);
    st->bandedSafe = true;
    st->bandedUnsafeReason[0] = 0;
    fz_try(ctx) {
        cd = fz_new_derived_device(ctx, ClassifyDevice);
        dev = &cd->super;
        cd->safe = true;
        cd->reason[0] = 0;
        dev->stroke_path = clsStrokePath;
        dev->clip_stroke_path = clsClipStrokePath;
        dev->fill_text = clsFillText;
        dev->clip_text = clsClipText;
        dev->stroke_text = clsStrokeText;
        dev->clip_stroke_text = clsClipStrokeText;
        dev->fill_image = clsFillImage;
        dev->fill_image_mask = clsFillImageMask;
        dev->clip_image_mask = clsClipImageMask;
        dev->begin_tile = clsBeginTile;
        fz_cookie cookie;
        std::memset(&cookie, 0, sizeof cookie);
        fz_run_display_list(ctx, list, dev, ctm, fz_infinite_rect, &cookie);
        fz_close_device(ctx, dev);
        if (cookie.errors > 0 || cookie.incomplete) {
            cd->markUnsafe("interrupted or errored display-list classification");
        }
        st->bandedSafe = cd->safe;
        std::snprintf(st->bandedUnsafeReason, sizeof st->bandedUnsafeReason, "%s", cd->reason);
    }
    fz_always(ctx) { fz_drop_device(ctx, dev); }
    fz_catch(ctx) {
        st->bandedSafe = false;
        std::snprintf(st->bandedUnsafeReason, sizeof st->bandedUnsafeReason, "content classification failed");
    }
}

void h_dropPage(fz_context* ctx, PageState* s) {
    if (!s) return;
    fz_drop_display_list(ctx, s->list);
    fz_drop_separations(ctx, s->seps);
    fz_drop_page(ctx, s->page);
    *s = PageState{};
}

fz_box_type boxType(PageBoxKind k) {
    switch (k) {
        case PageBoxKind::Media: return FZ_MEDIA_BOX;
        case PageBoxKind::Crop: return FZ_CROP_BOX;
        case PageBoxKind::Trim: return FZ_TRIM_BOX;
        case PageBoxKind::Bleed: return FZ_BLEED_BOX;
        case PageBoxKind::Art: return FZ_ART_BOX;
    }
    return FZ_CROP_BOX;
}

int h_loadPage(fz_context* ctx, fz_document* doc, int pageIndex, int box, double dpi, PageState* st, Err* e) {
    fz_page* page = nullptr;
    fz_display_list* list = nullptr;
    fz_separations* seps = nullptr;
    fz_var(page);
    fz_var(list);
    fz_var(seps);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, pageIndex);
        const fz_rect b = fz_bound_page_box(ctx, page, static_cast<fz_box_type>(box));
        if (!(b.x1 > b.x0) || !(b.y1 > b.y0)) fz_throw(ctx, FZ_ERROR_ARGUMENT, "the selected page box is empty");
        seps = fz_page_separations(ctx, page);
        st->usesOverprint = fz_page_uses_overprint(ctx, page);
        if (!seps && st->usesOverprint) seps = fz_new_separations(ctx, 0);  // enables overprint simulation (8.0 finding)
        {
            // Equivalent of fz_new_display_list_from_page, but with a cookie so interpretation errors are COUNTED instead of silently dropped.
            fz_cookie cookie;
            std::memset(&cookie, 0, sizeof cookie);
            list = fz_new_display_list(ctx, fz_bound_page(ctx, page));
            fz_device* ldev = fz_new_list_device(ctx, list);
            fz_try(ctx) {
                fz_run_page(ctx, page, ldev, fz_identity, &cookie);
                fz_close_device(ctx, ldev);
            }
            fz_always(ctx) { fz_drop_device(ctx, ldev); }
            fz_catch(ctx) { fz_rethrow(ctx); }
            st->interpretErrors = cookie.errors;
        }
        st->ctm = fz_concat(fz_translate(-b.x0, -b.y0), fz_scale(static_cast<float>(dpi / 72.0), static_cast<float>(dpi / 72.0)));
        st->boundW = b.x1 - b.x0;
        st->boundH = b.y1 - b.y0;
    }
    fz_catch(ctx) {
        fz_drop_display_list(ctx, list);
        fz_drop_separations(ctx, seps);
        fz_drop_page(ctx, page);
        catchMsg(ctx, e);
        return 0;
    }
    st->page = page; st->list = list; st->seps = seps;
    st->pageIndex = pageIndex; st->box = box; st->dpi = dpi;
    h_classifyDisplayList(ctx, st->list, st->ctm, st);
    return 1;
}

int h_sepName(fz_context* ctx, fz_separations* seps, int i, char* buf, size_t n) {
    const char* s = nullptr;
    fz_try(ctx) { s = fz_separation_name(ctx, seps, i); }
    fz_catch(ctx) { return 0; }
    std::snprintf(buf, n, "%s", s ? s : "");
    return 1;
}
int h_sepCount(fz_context* ctx, fz_separations* seps) {
    int n = 0;
    fz_try(ctx) { n = seps ? fz_count_separations(ctx, seps) : 0; }
    fz_catch(ctx) { n = 0; }
    return n;
}
void h_setBehavior(fz_context* ctx, fz_separations* seps, int i, int composite) {
    fz_try(ctx) { fz_set_separation_behavior(ctx, seps, i, composite ? FZ_SEPARATION_COMPOSITE : FZ_SEPARATION_DISABLED); }
    fz_catch(ctx) {}
}

/** Renders rows [y0, y1) of the page raster. The caller drops the returned pixmap with h_dropPixmap. */
int h_renderBand(fz_context* ctx, PageState* st, fz_colorspace* cs, int whiteBackground, int width, int y0, int y1, int aaBits, fz_cookie* cookie,
                 fz_pixmap** out, Err* e) {
    fz_pixmap* pix = nullptr;
    fz_device* dev = nullptr;
    fz_var(pix);
    fz_var(dev);
    *out = nullptr;
    fz_try(ctx) {
        fz_set_aa_level(ctx, aaBits);
        const fz_irect bbox = {0, y0, width, y1};
        pix = fz_new_pixmap_with_bbox(ctx, cs, bbox, st->seps, 0);
        if (whiteBackground) fz_clear_pixmap_with_value(ctx, pix, 255);  // RGB/Gray: 0 would be black paper
        else fz_clear_pixmap(ctx, pix);                                    // CMYK: 0 = no ink = white paper
        dev = fz_new_draw_device(ctx, fz_identity, pix);
        const fz_rect scissor = {0.0f, static_cast<float>(y0), static_cast<float>(width), static_cast<float>(y1)};
        fz_run_display_list(ctx, st->list, dev, st->ctm, scissor, cookie);
        fz_close_device(ctx, dev);
    }
    fz_always(ctx) { fz_drop_device(ctx, dev); }
    fz_catch(ctx) {
        fz_drop_pixmap(ctx, pix);
        catchMsg(ctx, e);
        return 0;
    }
    *out = pix;
    return 1;
}
void h_dropPixmap(fz_context* ctx, fz_pixmap* p) { fz_drop_pixmap(ctx, p); }
int h_pixmapInfo(fz_context* ctx, fz_pixmap* p, const unsigned char** samples, int* comps, size_t* stride, int* w, int* h) {
    fz_try(ctx) {
        *samples = fz_pixmap_samples(ctx, p);
        *comps = fz_pixmap_components(ctx, p);
        *stride = static_cast<size_t>(fz_pixmap_stride(ctx, p));
        *w = fz_pixmap_width(ctx, p);
        *h = fz_pixmap_height(ctx, p);
    }
    fz_catch(ctx) { return 0; }
    return 1;
}

ExportIssue warn(const char* code, std::string msg) { return {IssueSeverity::Warning, code, std::move(msg)}; }

bool isTechnical(const std::string& name) {
    const InkCategory c = classifyInk(name);
    return c != InkCategory::Process && c != InkCategory::Spot;
}

Rect toRect(const float r[4]) { return {r[0], r[1], r[2], r[3]}; }

}  // namespace

// =============================================================================================================================
struct MupdfRasterizer::Impl {
    fz_context* ctx = nullptr;
    fz_document* doc = nullptr;
    ExportSettings settings;
    fz_colorspace* cs = nullptr;        // owned only when csOwned
    bool csOwned = false;
    bool white = false;                 // RGB/Gray background must be filled with 255
    int outComponents = 4;
    PageState page;
    RasterColorInfo color;
    RasterStats stats;
    std::vector<ExportIssue> warnings;
    DiagnosticState diag;
    int pageCount = 0;
    std::vector<bool> warnedOverprint;

    void collectDiagnostics() {
        const unsigned n = diag.warnings.exchange(0, std::memory_order_relaxed);
        if (n) warnings.push_back(warn("render.source_diagnostics", "MuPDF reported " + std::to_string(n) +
            " recoverable warning diagnostic(s) while reading or rendering the PDF. Check the exported artwork against the source before production use."));
    }

    bool takeContentErrors(unsigned* countOut, std::string* firstMsgOut) {
        const unsigned n = diag.contentErrors.exchange(0, std::memory_order_relaxed);
        if (n == 0) return false;
        if (countOut) *countOut = n;
        if (firstMsgOut) {
            std::lock_guard<std::mutex> l(diag.mu);
            *firstMsgOut = diag.firstError;
            diag.firstError.clear();
        }
        return true;
    }

    void release() {
        if (ctx) {
            h_dropPage(ctx, &page);
            if (csOwned) fz_drop_colorspace(ctx, cs);
            fz_drop_document(ctx, doc);
            fz_drop_context(ctx);
        }
        ctx = nullptr; doc = nullptr; cs = nullptr; csOwned = false;
    }
};

MupdfRasterizer::MupdfRasterizer() : d_(new Impl) {}
MupdfRasterizer::~MupdfRasterizer() { close(); }
void MupdfRasterizer::close() { d_->release(); }
const RasterColorInfo& MupdfRasterizer::colorInfo() const { return d_->color; }
const RasterStats& MupdfRasterizer::stats() const { return d_->stats; }
std::vector<ExportIssue> MupdfRasterizer::takeWarnings() { auto w = std::move(d_->warnings); d_->warnings.clear(); return w; }

BackendStatus MupdfRasterizer::open(const std::string& path, const ExportSettings& settings, const CancellationToken& token) {
    Impl& d = *d_;
    d.release();
    d.diag.warnings.store(0, std::memory_order_relaxed);
    d.diag.contentErrors.store(0, std::memory_order_relaxed);
    { std::lock_guard<std::mutex> l(d.diag.mu); d.diag.firstError.clear(); }
    d.settings = settings;
    d.color = RasterColorInfo{};
    d.stats = RasterStats{};
    d.warnings.clear();
    if (token.isCancellationRequested()) return BackendStatus::cancelled();

    const size_t storeBytes = settings.limits.mupdfStoreBytes > 0
        ? static_cast<size_t>(std::min<std::uint64_t>(settings.limits.mupdfStoreBytes, static_cast<std::uint64_t>(SIZE_MAX)))
        : FZ_STORE_DEFAULT;
    d.ctx = pdffix::newMupdfContext(storeBytes);
    if (!d.ctx) return BackendStatus::failed("render.context", "MuPDF could not create a rendering context.");
    fz_set_warning_callback(d.ctx, onMupdfWarning, &d.diag);
    fz_set_error_callback(d.ctx, onMupdfError, &d.diag);
    Err err;
    int needsPw = 0, isPdf = 0, pages = 0;
    if (!h_registerHandlers(d.ctx, &err)) { const std::string m = err.msg; d.release(); return BackendStatus::failed("render.context", "MuPDF document handlers could not be registered: " + m); }
    if (!h_openDoc(d.ctx, path.c_str(), &d.doc, &needsPw, &isPdf, &pages, &err)) {
        const std::string m = err.msg;
        d.release();
        return BackendStatus::failed("render.open", "MuPDF could not open the export snapshot: " + m);
    }
    if (needsPw) { d.release(); return BackendStatus::failed("render.password", "The PDF is password protected; export needs an unlocked document."); }
    if (!isPdf) { d.release(); return BackendStatus::failed("render.not_pdf", "The export snapshot is not a PDF document."); }
    d.pageCount = pages;
    d.warnedOverprint.assign(static_cast<size_t>(std::max(pages, 0)), false);

    // ---- colour set-up: explicit, never silently substituted ----------------------------------------------------------------
    const ColorPolicy& cp = settings.color;
    const TiffColorMode mode = settings.colorMode;
    if (mode == TiffColorMode::Plates) { d.release(); return BackendStatus::failed("render.unsupported", "Plate output is Phase 8.3."); }

    if (mode == TiffColorMode::CompositeCmyk) {
        d.outComponents = 4;
        d.white = false;
        if (cp.conversion == IccConversionPolicy::ExplicitProfile) {
            d.release();
            return BackendStatus::failed("color.explicit_cmyk_unavailable", "An explicit CMYK destination profile is not available in Phase 8.2: the conversion cannot be independently validated yet.");
        }
        d.cs = fz_device_cmyk(d.ctx);
        d.color.pixelSpace = "DeviceCMYK (document DeviceCMYK values are written unchanged)";
        if (cp.conversion == IccConversionPolicy::UseOutputIntentOrDefault) {
            unsigned char* prof = nullptr; size_t plen = 0; int oiCount = 0;
            Err oerr;
            if (!h_outputIntent(d.ctx, d.doc, &prof, &plen, &oiCount, &oerr)) {
                d.warnings.push_back(warn("color.output_intent_unreadable", std::string("The OutputIntent could not be read; DeviceCMYK is used. ") + oerr.msg));
            } else if (oiCount > 1) {
                d.warnings.push_back(warn("color.output_intent_multiple", "The document has " + std::to_string(oiCount) + " OutputIntents; the first one with an embedded profile is used."));
            }
            d.color.outputIntentCount = oiCount;
            if (prof) {
                IccValidation v = validateIccProfile(prof, plen, IccSpace::Cmyk, true);
                for (auto& i : v.issues) if (i.severity == IssueSeverity::Warning) d.warnings.push_back(i);
                fz_colorspace* ocs = nullptr;
                Err cerr;
                if (v.ok && h_newIccColorspace(d.ctx, 4, prof, plen, &ocs, &cerr)) {
                    d.cs = ocs; d.csOwned = true;
                    d.color.pixelSpace = "OutputIntent CMYK profile (DeviceCMYK values unchanged; RGB/Gray/ICC sources converted through the profile)";
                    d.color.profileDescribesPixels = true;
                    d.color.profileSource = RasterColorInfo::ProfileSource::OutputIntent;
                    d.color.profile.assign(prof, prof + plen);
                    d.color.profileSha256 = v.info.sha256;
                    d.color.profileDescription = v.info.description;
                } else {
                    std::string why = v.ok ? std::string("MuPDF rejected it: ") + cerr.msg : "it failed validation";
                    if (!v.ok) for (auto& i : v.issues) if (i.severity == IssueSeverity::Error) { why += " (" + i.code + ")"; break; }
                    d.warnings.push_back(warn("color.output_intent_invalid", "The document's OutputIntent profile cannot be used (" + why + "); DeviceCMYK is used instead."));
                }
                std::free(prof);
            } else if (oiCount == 0) {
                d.warnings.push_back(warn("color.output_intent_missing", "The document has no OutputIntent profile; DeviceCMYK is used."));
            }
        }
    } else {
        const bool rgb = mode == TiffColorMode::CompositeRgb;
        d.outComponents = rgb ? 3 : 1;
        d.white = true;
        if (cp.conversion == IccConversionPolicy::ExplicitProfile) {
            std::vector<std::uint8_t> bytes;
            std::vector<ExportIssue> rissues;
            if (!readIccFile(cp.iccProfilePath, &bytes, &rissues)) {
                d.release();
                return BackendStatus::failed("icc.read", "Cannot read the ICC profile: " + (rissues.empty() ? std::string("unknown error") : rissues.front().message));
            }
            IccValidation v = validateIccProfile(bytes, rgb ? IccSpace::Rgb : IccSpace::Gray, true);
            if (!v.ok) {
                std::string m = "The ICC profile is not usable as an output profile.";
                for (auto& i : v.issues) if (i.severity == IssueSeverity::Error) { m += " " + i.code + ": " + i.message; break; }
                d.release();
                return BackendStatus::failed("icc.invalid", m);
            }
            for (auto& i : v.issues) if (i.severity == IssueSeverity::Warning) d.warnings.push_back(i);
            Err cerr;
            fz_colorspace* pcs = nullptr;
            if (!h_newIccColorspace(d.ctx, rgb ? 3 : 1, bytes.data(), bytes.size(), &pcs, &cerr)) {
                d.release();
                return BackendStatus::failed("icc.rejected", std::string("MuPDF rejected the ICC profile: ") + cerr.msg);
            }
            d.cs = pcs; d.csOwned = true;
            d.color.pixelSpace = std::string(rgb ? "RGB" : "Gray") + " in the explicit profile \"" + v.info.description + "\"";
            d.color.profileDescribesPixels = true;
            d.color.profileSource = RasterColorInfo::ProfileSource::ExplicitFile;
            d.color.profile = std::move(bytes);
            d.color.profileSha256 = v.info.sha256;
            d.color.profileDescription = v.info.description;
        } else {
            d.cs = rgb ? fz_device_rgb(d.ctx) : fz_device_gray(d.ctx);
            d.color.pixelSpace = rgb ? "DeviceRGB (MuPDF device RGB; untagged unless an explicit profile is chosen)" : "DeviceGray (untagged)";
        }
    }
    d.collectDiagnostics();
    return BackendStatus::ok();
}

BackendStatus MupdfRasterizer::facts(DocumentFacts* out, const CancellationToken& token) {
    Impl& d = *d_;
    if (!d.ctx || !d.doc) return BackendStatus::failed("render.state", "The rasterizer is not open.");
    out->pageCount = d.pageCount;
    out->pages.clear();
    out->pageInks.clear();
    out->iccProfileBytes = 0;
    if (d.color.profileDescribesPixels && d.settings.color.embedding == IccEmbeddingPolicy::EmbedIfValidated) out->iccProfileBytes = d.color.profile.size();

    auto raw = std::make_unique<RawPage>();
    bool truncatedSeps = false;
    for (int i = 0; i < d.pageCount; ++i) {
        if (token.isCancellationRequested()) return BackendStatus::cancelled();
        Err err;
        if (!h_readRawPage(d.ctx, d.doc, i, 1, raw.get(), &err)) return BackendStatus::failed("render.page", "Page " + std::to_string(i + 1) + " could not be read: " + err.msg);
        PageBoxData p;
        if (!raw->hasMedia) { raw->media[0] = 0; raw->media[1] = 0; raw->media[2] = 612; raw->media[3] = 792; }  // PDF default when absent (inheritable)
        p.media = toRect(raw->media);
        p.hasCrop = raw->hasCrop != 0;  if (p.hasCrop) p.crop = toRect(raw->crop);
        p.hasTrim = raw->hasTrim != 0;  if (p.hasTrim) p.trim = toRect(raw->trim);
        p.hasBleed = raw->hasBleed != 0; if (p.hasBleed) p.bleed = toRect(raw->bleed);
        p.hasArt = raw->hasArt != 0;    if (p.hasArt) p.art = toRect(raw->art);
        p.rotate = raw->rotate;
        p.userUnit = raw->userUnit > 0 ? raw->userUnit : 1.0;
        out->pages.push_back(p);

        PageInkReport rep;
        rep.pageIndex = i;
        rep.identityAvailable = true;
        // Process inks are listed as declared on every page: whether DeviceCMYK paint actually hits a plane needs a measurement pass
        // (Phase 8.3 plate scanner). Composite export does not depend on it.
        const ProcessChannel chans[4] = {ProcessChannel::Cyan, ProcessChannel::Magenta, ProcessChannel::Yellow, ProcessChannel::Black};
        for (ProcessChannel c : chans) rep.inks.push_back({makeProcessInk(c), -1.0});
        const int n = std::min(raw->sepCount, kMaxSepNames);
        for (int s = 0; s < n; ++s) {
            std::string name = raw->sepNames[s];
            if (name.empty() || name == "All" || name == "None") continue;
            rep.inks.push_back({makeSpotInk(name), -1.0});
        }
        if (raw->sepCount > kMaxSepNames) truncatedSeps = true;
        out->pageInks.push_back(std::move(rep));
    }
    if (truncatedSeps) {
        d.warnings.push_back(warn("ink.too_many_spots", "A page declares more than " + std::to_string(kMaxSepNames) + " spot colours; the inventory is incomplete (composite output is unaffected)."));
    }
    d.collectDiagnostics();
    return BackendStatus::ok();
}

BackendStatus MupdfRasterizer::renderBand(const BandRequest& rq, const BandSink& sink, const CancellationToken& token) {
    Impl& d = *d_;
    if (!d.ctx || !d.doc || !d.cs) return BackendStatus::failed("render.state", "The rasterizer is not open.");
    if (token.isCancellationRequested()) return BackendStatus::cancelled();
    if (rq.pageIndex < 0 || rq.pageIndex >= d.pageCount) return BackendStatus::failed("render.page_range", "Page index out of range.");
    if (rq.rowCount <= 0 || rq.firstRow < 0 || rq.expectedWidthPx == 0 || rq.expectedHeightPx == 0 ||
        static_cast<std::uint64_t>(rq.firstRow) + static_cast<std::uint64_t>(rq.rowCount) > rq.expectedHeightPx)
        return BackendStatus::failed("render.band_range", "The band lies outside the page raster.");
    if (rq.colorMode != d.settings.colorMode) return BackendStatus::failed("render.mode_mismatch", "The band request does not match the opened colour mode.");

    // ---- (re)prepare the page when the page, box or resolution changed ------------------------------------------------------
    const int box = static_cast<int>(boxType(rq.box));
    if (d.page.pageIndex != rq.pageIndex || d.page.box != box || d.page.dpi != rq.dpi || !d.page.list) {
        h_dropPage(d.ctx, &d.page);
        Err err;
        d.diag.allowOutputIntentCmsError = (d.color.outputIntentCount > 0 && d.color.profileSource == RasterColorInfo::ProfileSource::None);
        const int loaded = h_loadPage(d.ctx, d.doc, rq.pageIndex, box, rq.dpi, &d.page, &err);
        d.diag.allowOutputIntentCmsError = false;
        if (!loaded)
            return BackendStatus::failed("render.page", "Page " + std::to_string(rq.pageIndex + 1) + " could not be prepared: " + err.msg);
        ++d.stats.pagesPrepared;
        if (d.page.interpretErrors > 0) {
            const int n = d.page.interpretErrors;
            h_dropPage(d.ctx, &d.page);
            return BackendStatus::failed("render.content_errors", "MuPDF reported " + std::to_string(n) + " error(s) while interpreting page " + std::to_string(rq.pageIndex + 1) + "; the page content is damaged and is not exported silently.");
        }
        unsigned ce = 0; std::string ceMsg;
        if (d.takeContentErrors(&ce, &ceMsg)) {
            h_dropPage(d.ctx, &d.page);
            return BackendStatus::failed("render.content_errors", "MuPDF reported " + std::to_string(ce) + " content-affecting error(s) while loading page " + std::to_string(rq.pageIndex + 1) + (ceMsg.empty() ? std::string() : ": " + ceMsg) + "; the page is not exported silently.");
        }

        // The planner's size and MuPDF's must agree exactly: the raster size is derived from the same box with the same rounding rule.
        RasterSize rs;
        std::vector<ExportIssue> ign;
        if (!computeRasterSize(d.page.boundW, d.page.boundH, rq.dpi, d.settings.limits, &rs, &ign) ||
            rs.widthPx != rq.expectedWidthPx || rs.heightPx != rq.expectedHeightPx) {
            // computeRasterSize uses double points; tolerate float rounding of MuPDF's bound by also testing the planner's own point size.
            const double wpx = d.page.boundW * rq.dpi / 72.0, hpx = d.page.boundH * rq.dpi / 72.0;
            const bool close = std::fabs(wpx - rq.expectedWidthPx) <= 1.0 + 1e-3 && std::fabs(hpx - rq.expectedHeightPx) <= 1.0 + 1e-3;
            if (!close) {
                h_dropPage(d.ctx, &d.page);
                return BackendStatus::failed("render.box_mismatch", "MuPDF's page size (" + std::to_string(wpx) + " x " + std::to_string(hpx) + " px) does not match the planned raster (" +
                                                                   std::to_string(rq.expectedWidthPx) + " x " + std::to_string(rq.expectedHeightPx) + " px).");
            }
        }
        d.page.widthPx = static_cast<int>(rq.expectedWidthPx);
        d.page.heightPx = static_cast<int>(rq.expectedHeightPx);

        // ---- separation behaviour: spots/technical inks fold into the composite or are omitted, by policy. Never via RGB swatches.
        if (d.page.seps) {
            const int n = h_sepCount(d.ctx, d.page.seps);
            for (int s = 0; s < n; ++s) {
                char nm[kSepNameLen];
                if (!h_sepName(d.ctx, d.page.seps, s, nm, sizeof nm)) continue;
                const bool technical = isTechnical(nm);
                const SpotFoldPolicy pol = technical ? d.settings.compositeInks.technicalInks : d.settings.compositeInks.ordinarySpots;
                h_setBehavior(d.ctx, d.page.seps, s, pol == SpotFoldPolicy::FoldIntoComposite);
            }
        }
        if (d.page.usesOverprint && d.settings.colorMode != TiffColorMode::CompositeCmyk && !d.warnedOverprint[static_cast<size_t>(rq.pageIndex)]) {
            d.warnedOverprint[static_cast<size_t>(rq.pageIndex)] = true;
            d.warnings.push_back(warn("render.overprint_not_simulated", "Page " + std::to_string(rq.pageIndex + 1) + " uses overprint; RGB and gray output do not simulate overprint (use composite CMYK)."));
        }
    }

    if (rq.requireVerifiedBanded) {
        if (rq.overlapRows < 16)
            return BackendStatus::failed("render.banding_unsupported_content", "Verified banded rendering requires at least 16 overlap rows.");
        if (!d.page.bandedSafe)
            return BackendStatus::failed("render.banding_unsupported_content", "Page " + std::to_string(rq.pageIndex + 1) + " is outside the verified banded safe operating envelope (" +
                                                                               d.page.bandedUnsafeReason + "); full-page rendering is required.");
    }

    const int W = d.page.widthPx, H = d.page.heightPx;
    const int overlap = std::max(0, rq.overlapRows);
    const int y0 = std::max(0, rq.firstRow - overlap);
    const int y1 = std::min(H, rq.firstRow + rq.rowCount + overlap);

    fz_cookie cookie;
    std::memset(&cookie, 0, sizeof cookie);  // written only by MuPDF on this thread; cancellation is polled between bands
    const auto t0 = std::chrono::steady_clock::now();
    fz_pixmap* pix = nullptr;
    Err err;
    if (!h_renderBand(d.ctx, &d.page, d.cs, d.white ? 1 : 0, W, y0, y1, rq.antialias == Antialias::On ? 8 : 0, &cookie, &pix, &err))
        return BackendStatus::failed("render.failed", "Rendering failed on page " + std::to_string(rq.pageIndex + 1) + ": " + err.msg);
    unsigned renderCe = 0; std::string renderCeMsg;
    const bool hasRenderCe = d.takeContentErrors(&renderCe, &renderCeMsg);
    d.collectDiagnostics();
    d.stats.renderMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    ++d.stats.bands;

    const unsigned char* samples = nullptr;
    int comps = 0, pw = 0, ph = 0;
    size_t stride = 0;
    BackendStatus st = BackendStatus::ok();
    if (!h_pixmapInfo(d.ctx, pix, &samples, &comps, &stride, &pw, &ph)) {
        st = BackendStatus::failed("render.pixmap", "The rendered band could not be inspected.");
    } else if (comps != d.outComponents || pw != W || ph != y1 - y0 || stride != static_cast<size_t>(W) * static_cast<size_t>(comps)) {
        st = BackendStatus::failed("render.layout", "Unexpected pixmap layout (" + std::to_string(comps) + " components, " + std::to_string(pw) + "x" + std::to_string(ph) +
                                                    ", stride " + std::to_string(stride) + "); a separation plane may have leaked into the composite.");
    } else if (cookie.errors > 0 || hasRenderCe) {
        const unsigned totalErr = static_cast<unsigned>(cookie.errors) + renderCe;
        st = BackendStatus::failed("render.content_errors", "MuPDF reported " + std::to_string(totalErr) + " content-affecting error(s) while rendering page " + std::to_string(rq.pageIndex + 1) +
                                                            (renderCeMsg.empty() ? std::string() : ": " + renderCeMsg) + "; the page content is damaged and is not exported silently.");
    } else {
        d.stats.peakPixmapBytes = std::max<std::uint64_t>(d.stats.peakPixmapBytes, static_cast<std::uint64_t>(stride) * static_cast<std::uint64_t>(ph));
        BandView v;
        v.samples = samples + static_cast<size_t>(rq.firstRow - y0) * stride;
        v.widthPx = static_cast<std::uint32_t>(W);
        v.rows = rq.rowCount;
        v.components = comps;
        v.rowBytes = stride;
        v.firstRow = rq.firstRow;
        st = sink(v);
    }
    h_dropPixmap(d.ctx, pix);
    return st;
}

// =============================================================================================================================
// Box-adjusted copy (Phase 8.0 finding F2)
// =============================================================================================================================
namespace {

int h_writeAdjusted(fz_context* ctx, const char* src, const char* dst, const int* pageIdx, const float (*rects)[4], int n, Err* e) {
    pdf_document* doc = nullptr;
    fz_var(doc);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, src);
        if (pdf_needs_password(ctx, doc)) fz_throw(ctx, FZ_ERROR_ARGUMENT, "password protected");
        for (int i = 0; i < n; ++i) {
            pdf_obj* po = pdf_lookup_page_obj(ctx, doc, pageIdx[i]);
            if (!po) fz_throw(ctx, FZ_ERROR_ARGUMENT, "page %d missing", pageIdx[i]);
            const fz_rect r = {rects[i][0], rects[i][1], rects[i][2], rects[i][3]};
            pdf_dict_put_rect(ctx, po, PDF_NAME(CropBox), r);
        }
        pdf_write_options opts = pdf_default_write_options;
        opts.do_incremental = 0;
        pdf_save_document(ctx, doc, dst, &opts);
    }
    fz_always(ctx) { pdf_drop_document(ctx, doc); }
    fz_catch(ctx) { catchMsg(ctx, e); return 0; }
    return 1;
}

int h_boundSize(fz_context* ctx, fz_document* doc, int pageIndex, float* w, float* h, Err* e) {
    fz_page* page = nullptr;
    fz_var(page);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, pageIndex);
        const fz_rect b = fz_bound_page_box(ctx, page, FZ_CROP_BOX);
        *w = b.x1 - b.x0; *h = b.y1 - b.y0;
    }
    fz_always(ctx) { fz_drop_page(ctx, page); }
    fz_catch(ctx) { catchMsg(ctx, e); return 0; }
    return 1;
}

}  // namespace

BackendStatus makeBoxAdjustedPdf(const std::string& srcPath, const std::string& dstPath, const std::vector<AdjustedPageBox>& pages, const CancellationToken& token) {
    if (pages.empty()) return BackendStatus::failed("adjust.empty", "No pages to adjust.");
    if (token.isCancellationRequested()) return BackendStatus::cancelled();
    if (pathExists(dstPath)) return BackendStatus::failed("adjust.exists", "The adjusted copy already exists.");
    fz_context* ctx = pdffix::newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) return BackendStatus::failed("adjust.open", "MuPDF could not create a context.");
    BackendStatus result = BackendStatus::ok();
    std::vector<int> idx;
    std::vector<float> rect4;  // flattened
    for (const auto& p : pages) {
        idx.push_back(p.pageIndex);
        rect4.push_back(static_cast<float>(p.rect.x0)); rect4.push_back(static_cast<float>(p.rect.y0));
        rect4.push_back(static_cast<float>(p.rect.x1)); rect4.push_back(static_cast<float>(p.rect.y1));
    }
    Err err;
    if (!h_registerHandlers(ctx, &err)) { fz_drop_context(ctx); return BackendStatus::failed("adjust.open", std::string("MuPDF document handlers could not be registered: ") + err.msg); }
    // The source is opened by pdf_open_document read-only; pdf_save_document writes only to dst.
    if (!h_writeAdjusted(ctx, srcPath.c_str(), dstPath.c_str(), idx.data(), reinterpret_cast<const float(*)[4]>(rect4.data()), static_cast<int>(idx.size()), &err)) {
        result = BackendStatus::failed("adjust.save", std::string("Writing the box-adjusted copy failed: ") + err.msg);
    }
    if (result.isOk()) {
        // ---- verification: page count equal, adjusted pages have the adjusted size, other pages unchanged ----
        fz_document *a = nullptr, *b = nullptr;
        int pwA = 0, pwB = 0, pdfA = 0, pdfB = 0, nA = 0, nB = 0;
        Err e1, e2;
        const bool okA = h_openDoc(ctx, srcPath.c_str(), &a, &pwA, &pdfA, &nA, &e1);
        const bool okB = h_openDoc(ctx, dstPath.c_str(), &b, &pwB, &pdfB, &nB, &e2);
        if (!okA || !okB) result = BackendStatus::failed("adjust.verify", std::string("The adjusted copy could not be reopened: ") + (okA ? e2.msg : e1.msg));
        else if (nA != nB) result = BackendStatus::failed("adjust.verify", "The adjusted copy has a different page count.");
        else {
            std::vector<char> adjusted(static_cast<size_t>(nA), 0);
            for (const auto& p : pages) if (p.pageIndex >= 0 && p.pageIndex < nA) adjusted[static_cast<size_t>(p.pageIndex)] = 1;
            for (int i = 0; i < nA && result.isOk(); ++i) {
                if (token.isCancellationRequested()) { result = BackendStatus::cancelled(); break; }
                float wa = 0, ha = 0, wb = 0, hb = 0;
                Err e3;
                if (!adjusted[static_cast<size_t>(i)]) {
                    if (!h_boundSize(ctx, a, i, &wa, &ha, &e3) || !h_boundSize(ctx, b, i, &wb, &hb, &e3)) result = BackendStatus::failed("adjust.verify", std::string("Page size check failed: ") + e3.msg);
                    else if (std::fabs(wa - wb) > 0.01f || std::fabs(ha - hb) > 0.01f) result = BackendStatus::failed("adjust.verify", "Page " + std::to_string(i + 1) + " changed size although it was not adjusted.");
                }
            }
            if (result.isOk()) {
                // Adjusted pages: the bound size must equal |rect| with rotation and UserUnit applied (compared against the unadjusted page's
                // own rotation/UserUnit via a second read of the raw page facts).
                for (const auto& p : pages) {
                    RawPage* raw = new RawPage;
                    Err e4;
                    float wb = 0, hb = 0;
                    if (!h_readRawPage(ctx, a, p.pageIndex, 0, raw, &e4) || !h_boundSize(ctx, b, p.pageIndex, &wb, &hb, &e4)) {
                        result = BackendStatus::failed("adjust.verify", std::string("Adjusted page check failed: ") + e4.msg);
                    } else {
                        int rot = ((raw->rotate % 360) + 360) % 360;
                        const double uu = raw->userUnit > 0 ? raw->userUnit : 1.0;
                        double w = p.rect.width() * uu, h = p.rect.height() * uu;
                        if (rot == 90 || rot == 270) std::swap(w, h);
                        if (std::fabs(w - wb) > 0.02 || std::fabs(h - hb) > 0.02)
                            result = BackendStatus::failed("adjust.verify", "Adjusted page " + std::to_string(p.pageIndex + 1) + " has size " + std::to_string(wb) + " x " + std::to_string(hb) + " pt, expected " + std::to_string(w) + " x " + std::to_string(h) + " pt.");
                    }
                    delete raw;
                    if (!result.isOk()) break;
                }
            }
        }
        if (a) fz_drop_document(ctx, a);
        if (b) fz_drop_document(ctx, b);
    }
    fz_drop_context(ctx);
    if (!result.isOk()) deleteFileBestEffort(dstPath);
    return result;
}

}  // namespace pdffix::pexport

#else  // ---- built without MuPDF ----------------------------------------------------------------------------------------------

namespace pdffix::pexport {
bool mupdfAvailable() { return false; }
struct MupdfRasterizer::Impl {};
MupdfRasterizer::MupdfRasterizer() : d_(new Impl) {}
MupdfRasterizer::~MupdfRasterizer() = default;
BackendStatus MupdfRasterizer::open(const std::string&, const ExportSettings&, const CancellationToken&) { return BackendStatus::failed("render.unavailable", "This build has no MuPDF."); }
BackendStatus MupdfRasterizer::facts(DocumentFacts*, const CancellationToken&) { return BackendStatus::failed("render.unavailable", "This build has no MuPDF."); }
BackendStatus MupdfRasterizer::renderBand(const BandRequest&, const BandSink&, const CancellationToken&) { return BackendStatus::failed("render.unavailable", "This build has no MuPDF."); }
void MupdfRasterizer::close() {}
const RasterColorInfo& MupdfRasterizer::colorInfo() const { static RasterColorInfo r; return r; }
const RasterStats& MupdfRasterizer::stats() const { static RasterStats r; return r; }
std::vector<ExportIssue> MupdfRasterizer::takeWarnings() { return {}; }
BackendStatus makeBoxAdjustedPdf(const std::string&, const std::string&, const std::vector<AdjustedPageBox>&, const CancellationToken&) {
    return BackendStatus::failed("render.unavailable", "This build has no MuPDF.");
}
}  // namespace pdffix::pexport

#endif
