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
std::mutex gDrawHookMu;
std::function<void()> gDrawHook;
std::atomic<bool> gLastAbortedMidDraw{false};
}  // namespace

void setRasterDrawHookForTest(std::function<void()> hook) {
    std::lock_guard<std::mutex> lk(gDrawHookMu);
    gDrawHook = std::move(hook);
}

bool lastRasterAbortedMidDrawForTest() {
    return gLastAbortedMidDraw.load(std::memory_order_acquire);
}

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

constexpr int kMaxSepNames = 256;      // reporting bound (MuPDF itself stops at FZ_MAX_SEPARATIONS = 64 per page)
constexpr int kSepNameLen = 512;       // an ink name that does not fit cannot be preserved exactly and is reported, never truncated silently
constexpr int kMaxScanColorants = 512; // Phase 8.3 definition scan: colorants per page
constexpr int kKeyLen = 64;            // hex SHA-256 of a structural colour-space key

struct DiagnosticState {
    std::atomic<unsigned> warnings{0};
    std::atomic<unsigned> contentErrors{0};
    bool allowOutputIntentCmsError = false;
    std::mutex mu;
    std::string firstError;
};

/** Copies a separation name into a fixed buffer. Returns 0 (and clears the buffer) when it does not fit. */
int copySepName(const char* n, char* buf, size_t cap) {
    buf[0] = 0;
    if (!n) return 1;
    const size_t len = std::strlen(n);
    if (len >= cap) return 0;
    std::memcpy(buf, n, len + 1);
    return 1;
}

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
    int sepCount;                 // separations MuPDF lists for the page (at most FZ_MAX_SEPARATIONS)
    int usesOverprint;
    int nameTruncated;            // a separation name did not fit: the inventory would not be exact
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
                for (int i = 0; i < out->sepCount && i < kMaxSepNames; ++i)
                    if (!copySepName(fz_separation_name(ctx, seps, i), out->sepNames[i], kSepNameLen)) out->nameTruncated = 1;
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

// ---------------------------------------------------------------------------------------------------------------------------
// Phase 8.3 (Plates): colour-space definition scan and ink coverage measurement
//
// MuPDF lists a page's spots from the page /Resources tree only (pdf_page_separations: ColorSpace, Shading, Pattern
// shadings and XObject entries). A Separation or DeviceN colour declared elsewhere (a tiling pattern's own resources, a
// Type 3 glyph procedure, a soft-mask group, an annotation appearance stream) is NOT in that list, and the draw device
// then converts it through its alternate colour space: the ink silently lands on the process plates. The scan walks
// every resource dictionary the page can render from and reports such colorants, so plate export refuses instead of
// folding. Nothing here changes how MuPDF renders.
// ---------------------------------------------------------------------------------------------------------------------------
struct InkScan {
    int ok = 0;                     // the page could be walked
    int complete = 0;               // 0 = a limit was hit: the colorant list may be incomplete
    int count = 0;
    char name[kMaxScanColorants][kSepNameLen];
    char key[kMaxScanColorants][kKeyLen + 1];
    int origin[kMaxScanColorants];  // 1 = Separation, 2 = DeviceN
};

constexpr int kScanBudget = 200000;  // object visits per page before the scan is declared incomplete

bool isSpecialColorant(const char* n) {
    return !std::strcmp(n, "Cyan") || !std::strcmp(n, "Magenta") || !std::strcmp(n, "Yellow") || !std::strcmp(n, "Black") ||
           !std::strcmp(n, "All") || !std::strcmp(n, "None");  // the names pdf_page_separations skips as well
}

/** Appends a structural description of a PDF object to `out`. Only POD locals live across MuPDF calls. */
void appendKey(fz_context* ctx, fz_buffer* out, pdf_obj* obj, int depth, int* budget) {
    if (--*budget < 0 || depth > 16) { fz_append_data(ctx, out, "...", 3); return; }
    pdf_obj* ref = obj;                       // the document-bound reference, needed by pdf_is_stream / pdf_load_stream
    const int refNum = pdf_to_num(ctx, obj);  // object number when `obj` is an indirect reference (0 once resolved)
    // pdf_is_stream is a DOCUMENT-BOUND test: it inspects pdf_to_num(ref) through pdf_get_bound_document, so it must
    // be asked BEFORE resolving. A resolved stream object has no bound document and always answers false here; the
    // stream would then be hashed as its dictionary (same /Length for different tint transforms) and an alternate
    // definition conflict could go undetected.
    const int isStream = pdf_is_stream(ctx, ref);
    obj = pdf_resolve_indirect_chain(ctx, obj);
    if (!obj) { fz_append_data(ctx, out, "null;", 5); return; }
    if (pdf_is_name(ctx, obj)) {
        const char* s = pdf_to_name(ctx, obj);
        fz_append_data(ctx, out, "/", 1);
        fz_append_data(ctx, out, s, std::strlen(s));
        return;
    }
    if (pdf_is_number(ctx, obj)) {
        if (pdf_is_int(ctx, obj)) fz_append_printf(ctx, out, "%d;", (int)pdf_to_int64(ctx, obj));
        else fz_append_printf(ctx, out, "%g;", (double)pdf_to_real(ctx, obj));
        return;
    }
    if (pdf_is_array(ctx, obj)) {
        fz_append_data(ctx, out, "[", 1);
        const int n = pdf_array_len(ctx, obj);
        for (int i = 0; i < n; ++i) appendKey(ctx, out, pdf_array_get(ctx, obj, i), depth + 1, budget);
        fz_append_data(ctx, out, "]", 1);
        return;
    }
    if (isStream) {
        // Small streams (tint transforms) are identified by their decoded bytes; large ones (ICC profiles) by object
        // identity and length so that megabyte profiles are never decoded just to compare definitions.
        fz_buffer* b = nullptr;
        fz_var(b);
        const int len = pdf_to_int(ctx, pdf_dict_get(ctx, obj, PDF_NAME(Length)));
        if (len > 65536) { fz_append_printf(ctx, out, "stream(%d:%d);", refNum, len); return; }
        fz_try(ctx) {
            b = pdf_load_stream(ctx, ref);
            unsigned char* p = nullptr;
            const size_t n = fz_buffer_storage(ctx, b, &p);
            std::uint8_t dg[32];
            Sha256::hash(p, n, dg);
            char hex[65];
            for (int i = 0; i < 32; ++i) { hex[2 * i] = "0123456789abcdef"[dg[i] >> 4]; hex[2 * i + 1] = "0123456789abcdef"[dg[i] & 15]; }
            hex[64] = 0;
            fz_append_printf(ctx, out, "stream(%zu:%s);", n, hex);
        }
        fz_always(ctx) { fz_drop_buffer(ctx, b); }
        fz_catch(ctx) { fz_report_error(ctx); fz_append_data(ctx, out, "stream(?);", 10); }
        return;
    }
    if (pdf_is_dict(ctx, obj)) {
        fz_append_data(ctx, out, "<<", 2);
        const int n = pdf_dict_len(ctx, obj);
        const char* last = nullptr;  // entries in ascending key order, so dictionary order does not matter
        for (int pass = 0; pass < n; ++pass) {
            const char* best = nullptr;
            pdf_obj* bestVal = nullptr;
            for (int i = 0; i < n; ++i) {
                const char* k = pdf_to_name(ctx, pdf_dict_get_key(ctx, obj, i));
                if (last && std::strcmp(k, last) <= 0) continue;
                if (!best || std::strcmp(k, best) < 0) { best = k; bestVal = pdf_dict_get_val(ctx, obj, i); }
            }
            if (!best) break;
            fz_append_data(ctx, out, "/", 1);
            fz_append_data(ctx, out, best, std::strlen(best));
            appendKey(ctx, out, bestVal, depth + 1, budget);
            last = best;
        }
        fz_append_data(ctx, out, ">>", 2);
        return;
    }
    fz_append_data(ctx, out, "?;", 2);
}

/** Writes the hex SHA-256 of the structural key of `obj` into key (kKeyLen + 1 chars). Returns 0 if it could not be built. */
int objectKey(fz_context* ctx, pdf_obj* obj, char* key, int* budget) {
    fz_buffer* kb = nullptr;
    fz_var(kb);
    key[0] = 0;
    fz_try(ctx) {
        kb = fz_new_buffer(ctx, 128);
        appendKey(ctx, kb, obj, 0, budget);
        if (*budget < 0) fz_throw(ctx, FZ_ERROR_ARGUMENT, "colour space definition is too complex to compare");
        unsigned char* p = nullptr;
        const size_t n = fz_buffer_storage(ctx, kb, &p);
        std::uint8_t dg[32];
        Sha256::hash(p, n, dg);
        for (int i = 0; i < 32; ++i) { key[2 * i] = "0123456789abcdef"[dg[i] >> 4]; key[2 * i + 1] = "0123456789abcdef"[dg[i] & 15]; }
        key[kKeyLen] = 0;
    }
    fz_always(ctx) { fz_drop_buffer(ctx, kb); }
    fz_catch(ctx) { key[0] = 0; fz_report_error(ctx); return 0; }
    return 1;
}

void recordColorant(const char* name, int origin, const char* key, InkScan* s) {
    if (!name || !*name || isSpecialColorant(name)) return;
    if (s->count >= kMaxScanColorants || std::strlen(name) >= kSepNameLen) { s->complete = 0; return; }
    for (int i = 0; i < s->count; ++i)
        if (!std::strcmp(s->name[i], name) && !std::strcmp(s->key[i], key) && s->origin[i] == origin) return;
    if (!*key) { s->complete = 0; return; }
    std::memcpy(s->name[s->count], name, std::strlen(name) + 1);
    std::memcpy(s->key[s->count], key, kKeyLen + 1);
    s->origin[s->count] = origin;
    ++s->count;
}

void scanResources(fz_context* ctx, pdf_obj* res, InkScan* s, int depth, int* budget);

/** Records the colorants of one colour space object (same classification as MuPDF's find_seps / find_devn). */
void scanColorSpace(fz_context* ctx, pdf_obj* cs, InkScan* s, int depth, int* budget) {
    if (--*budget < 0 || depth > 24) { s->complete = 0; return; }
    cs = pdf_resolve_indirect_chain(ctx, cs);
    if (!pdf_is_array(ctx, cs)) return;
    pdf_obj* kind = pdf_resolve_indirect_chain(ctx, pdf_array_get(ctx, cs, 0));  // array items may be unresolved references
    if (pdf_name_eq(ctx, kind, PDF_NAME(Separation))) {
        pdf_obj* nameObj = pdf_resolve_indirect_chain(ctx, pdf_array_get(ctx, cs, 1));
        if (pdf_is_name(ctx, nameObj)) {
            char key[kKeyLen + 1];
            if (objectKey(ctx, cs, key, budget)) recordColorant(pdf_to_name(ctx, nameObj), 1, key, s);
            else s->complete = 0;
        }
        scanColorSpace(ctx, pdf_array_get(ctx, cs, 2), s, depth + 1, budget);  // the alternate may itself hold colorants
    } else if (pdf_name_eq(ctx, kind, PDF_NAME(DeviceN))) {
        char key[kKeyLen + 1];
        const bool keyed = objectKey(ctx, cs, key, budget) != 0;
        if (!keyed) s->complete = 0;
        pdf_obj* names = pdf_array_get(ctx, cs, 1);
        const int n = pdf_array_len(ctx, names);
        for (int i = 0; i < n; ++i) {
            pdf_obj* nameObj = pdf_resolve_indirect_chain(ctx, pdf_array_get(ctx, names, i));
            if (pdf_is_name(ctx, nameObj) && keyed) recordColorant(pdf_to_name(ctx, nameObj), 2, key, s);
        }
        scanColorSpace(ctx, pdf_array_get(ctx, cs, 2), s, depth + 1, budget);
        pdf_obj* cols = pdf_dict_get(ctx, pdf_array_get(ctx, cs, 4), PDF_NAME(Colorants));  // mixing-hints colorants
        const int m = pdf_dict_len(ctx, cols);
        for (int i = 0; i < m; ++i) scanColorSpace(ctx, pdf_dict_get_val(ctx, cols, i), s, depth + 1, budget);
    } else if (pdf_name_eq(ctx, kind, PDF_NAME(Indexed)) || pdf_name_eq(ctx, kind, PDF_NAME(Pattern))) {
        scanColorSpace(ctx, pdf_array_get(ctx, cs, 1), s, depth + 1, budget);
    }
}

/** Annotation appearance streams (/AP: one stream or a dictionary of streams), each with its own resources. */
void scanAppearance(fz_context* ctx, pdf_obj* ap, InkScan* s, int depth, int* budget) {
    if (--*budget < 0 || depth > 8) { s->complete = 0; return; }
    ap = pdf_resolve_indirect_chain(ctx, ap);
    if (!pdf_is_dict(ctx, ap)) return;
    const int n = pdf_dict_len(ctx, ap);
    for (int i = 0; i < n; ++i) {
        // pdf_is_stream must see the DOCUMENT-BOUND reference: a resolved object loses its binding and would
        // always answer false here.
        pdf_obj* v = pdf_dict_get_val(ctx, ap, i);
        if (pdf_is_stream(ctx, v)) {
            pdf_obj* resolved = pdf_resolve_indirect_chain(ctx, v);
            scanResources(ctx, pdf_dict_get(ctx, resolved, PDF_NAME(Resources)), s, 1, budget);
        } else {
            scanAppearance(ctx, v, s, depth + 1, budget);
        }
    }
}

void scanResources(fz_context* ctx, pdf_obj* res, InkScan* s, int depth, int* budget) {
    if (--*budget < 0 || depth > 24) { s->complete = 0; return; }
    res = pdf_resolve_indirect_chain(ctx, res);
    if (!pdf_is_dict(ctx, res)) return;
    pdf_obj* dict = pdf_dict_get(ctx, res, PDF_NAME(ColorSpace));  // every declared colour space
    int n = pdf_dict_len(ctx, dict);
    for (int i = 0; i < n; ++i) scanColorSpace(ctx, pdf_dict_get_val(ctx, dict, i), s, depth + 1, budget);
    dict = pdf_dict_get(ctx, res, PDF_NAME(Shading));  // the shading's colour space
    n = pdf_dict_len(ctx, dict);
    for (int i = 0; i < n; ++i)
        scanColorSpace(ctx, pdf_dict_get(ctx, pdf_dict_get_val(ctx, dict, i), PDF_NAME(ColorSpace)), s, depth + 1, budget);
    dict = pdf_dict_get(ctx, res, PDF_NAME(Pattern));  // shading pattern colour space; tiling pattern content resources
    n = pdf_dict_len(ctx, dict);
    for (int i = 0; i < n; ++i) {
        pdf_obj* p = pdf_dict_get_val(ctx, dict, i);
        scanColorSpace(ctx, pdf_dict_get(ctx, pdf_dict_get(ctx, p, PDF_NAME(Shading)), PDF_NAME(ColorSpace)), s, depth + 1, budget);
        scanResources(ctx, pdf_dict_get(ctx, p, PDF_NAME(Resources)), s, depth + 1, budget);
    }
    dict = pdf_dict_get(ctx, res, PDF_NAME(XObject));  // image colour spaces, image masks, nested form resources
    n = pdf_dict_len(ctx, dict);
    for (int i = 0; i < n; ++i) {
        pdf_obj* x = pdf_dict_get_val(ctx, dict, i);
        scanColorSpace(ctx, pdf_dict_get(ctx, x, PDF_NAME(ColorSpace)), s, depth + 1, budget);
        scanColorSpace(ctx, pdf_dict_get(ctx, pdf_dict_get(ctx, x, PDF_NAME(Mask)), PDF_NAME(ColorSpace)), s, depth + 1, budget);
        scanResources(ctx, pdf_dict_get(ctx, x, PDF_NAME(Resources)), s, depth + 1, budget);
    }
    dict = pdf_dict_get(ctx, res, PDF_NAME(Font));  // Type 3 glyph procedures carry their own resources
    n = pdf_dict_len(ctx, dict);
    for (int i = 0; i < n; ++i) {
        pdf_obj* procs = pdf_dict_get(ctx, pdf_dict_get_val(ctx, dict, i), PDF_NAME(CharProcs));
        const int m = pdf_dict_len(ctx, procs);
        for (int j = 0; j < m; ++j) scanResources(ctx, pdf_dict_get(ctx, pdf_dict_get_val(ctx, procs, j), PDF_NAME(Resources)), s, depth + 1, budget);
    }
    dict = pdf_dict_get(ctx, res, PDF_NAME(ExtGState));  // a soft mask is a form XObject group with its own resources
    n = pdf_dict_len(ctx, dict);
    for (int i = 0; i < n; ++i) {
        pdf_obj* g = pdf_dict_get(ctx, pdf_dict_get(ctx, pdf_dict_get_val(ctx, dict, i), PDF_NAME(SMask)), PDF_NAME(G));
        scanResources(ctx, pdf_dict_get(ctx, g, PDF_NAME(Resources)), s, depth + 1, budget);
    }
}

/** Walks everything page `pageIndex` renders from and records every Separation / DeviceN colorant with its definition key. */
int h_scanPageInks(fz_context* ctx, fz_document* doc, int pageIndex, InkScan* out, Err* e) {
    std::memset(out, 0, sizeof *out);
    out->complete = 1;
    int budget = kScanBudget;
    fz_try(ctx) {
        pdf_document* pdoc = pdf_specifics(ctx, doc);
        if (!pdoc) fz_throw(ctx, FZ_ERROR_ARGUMENT, "not a PDF document");
        // Borrowed pointers throughout (Phase 4 rule): pdf_lookup_page_obj / pdf_dict_get results belong to the
        // document and are NEVER dropped.
        pdf_obj* pageObj = pdf_lookup_page_obj(ctx, pdoc, pageIndex);
        if (!pageObj) fz_throw(ctx, FZ_ERROR_ARGUMENT, "page %d has no page object", pageIndex);
        pageObj = pdf_resolve_indirect_chain(ctx, pageObj);
        scanResources(ctx, pdf_dict_get_inheritable(ctx, pageObj, PDF_NAME(Resources)), out, 0, &budget);
        // Annotations: walked directly in the page dictionary (the pdf_annot list loads lazily and would be
        // empty here; the /AP appearance streams are what the renderer actually draws).
        pdf_obj* annots = pdf_dict_get(ctx, pageObj, PDF_NAME(Annots));
        const int n = pdf_is_array(ctx, annots) ? pdf_array_len(ctx, annots) : 0;
        for (int i = 0; i < n; ++i) {
            pdf_obj* annot = pdf_resolve_indirect_chain(ctx, pdf_array_get(ctx, annots, i));
            if (pdf_is_dict(ctx, annot))
                scanAppearance(ctx, pdf_dict_get(ctx, annot, PDF_NAME(AP)), out, 0, &budget);
        }
        out->ok = 1;
    }
    fz_catch(ctx) { catchMsg(ctx, e); return 0; }
    return 1;
}

constexpr int kMeasureMaxSidePx = 256;  // ink presence is measured at this resolution (longest side)

struct Measure {
    int ok = 0;
    int spots = 0;
    int cookieErrors = 0;
    int nameTruncated = 0;
    unsigned char maxv[4 + FZ_MAX_SEPARATIONS];  // per component: 0..255 ink coverage
    char names[FZ_MAX_SEPARATIONS][kSepNameLen];
};

/**
 * Renders the page once at a reduced resolution with EVERY declared separation as its own spot plane (the viewer
 * engine's policy) and records the maximum coverage of each component. This is what tells "declared but uninked"
 * apart from "inked": MuPDF's separation list only says what a page's resources declare.
 */
void runExportPageWithUsage(fz_context* ctx, fz_page* page, fz_device* dev, fz_matrix ctm,
                              const char* usage, fz_cookie* cookie) {
    if (pdf_page* pdfPage = pdf_page_from_fz_page(ctx, page)) {
        pdf_run_page_with_usage(ctx, pdfPage, dev, ctm, usage ? usage : "Print", cookie);
    } else {
        fz_run_page(ctx, page, dev, ctm, cookie);
    }
}

int h_measurePage(fz_context* ctx, fz_document* doc, int pageIndex, fz_colorspace* cs, const char* usage, Measure* out, Err* e) {
    fz_page* page = nullptr;
    fz_separations* seps = nullptr;
    fz_pixmap* pix = nullptr;
    fz_device* dev = nullptr;
    fz_var(page);
    fz_var(seps);
    fz_var(pix);
    fz_var(dev);
    std::memset(out, 0, sizeof *out);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, pageIndex);
        seps = fz_page_separations(ctx, page);  // NULL when the page declares none; throws on more than FZ_MAX_SEPARATIONS
        if (!seps) seps = fz_new_separations(ctx, 0);
        const int n = seps ? fz_count_separations(ctx, seps) : 0;
        for (int i = 0; i < n; ++i) {
            fz_set_separation_behavior(ctx, seps, i, FZ_SEPARATION_SPOT);
            if (!copySepName(fz_separation_name(ctx, seps, i), out->names[i], kSepNameLen)) out->nameTruncated = 1;
        }
        const fz_rect b = fz_bound_page(ctx, page);
        const float w = b.x1 - b.x0, h = b.y1 - b.y0;
        if (w <= 1.f || h <= 1.f) fz_throw(ctx, FZ_ERROR_ARGUMENT, "the page has no area");
        float scale = static_cast<float>(kMeasureMaxSidePx) / (w > h ? w : h);
        if (scale > 1.f) scale = 1.f;
        const int pw = std::max(1, static_cast<int>(std::lround(w * scale))), ph = std::max(1, static_cast<int>(std::lround(h * scale)));
        fz_set_aa_level(ctx, 8);
        pix = fz_new_pixmap(ctx, cs, pw, ph, seps, 0);
        fz_clear_pixmap(ctx, pix);
        dev = fz_new_draw_device(ctx, fz_identity, pix);
        const fz_matrix ctm = fz_concat(fz_scale(scale, scale), fz_translate(-b.x0, -b.y0));
        fz_cookie cookie;
        std::memset(&cookie, 0, sizeof cookie);
        runExportPageWithUsage(ctx, page, dev, ctm, usage, &cookie);
        fz_close_device(ctx, dev);
        out->cookieErrors = cookie.errors;
        const int nc = fz_pixmap_components(ctx, pix);
        out->spots = fz_pixmap_spots(ctx, pix);
        if (nc != 4 + n || out->spots != n || fz_pixmap_alpha(ctx, pix) != 0)
            fz_throw(ctx, FZ_ERROR_GENERIC, "unexpected measurement pixmap layout (%d components, %d spots, %d declared)", nc, out->spots, n);
        const unsigned char* s = fz_pixmap_samples(ctx, pix);
        const ptrdiff_t stride = fz_pixmap_stride(ctx, pix);
        const int W = fz_pixmap_width(ctx, pix), H = fz_pixmap_height(ctx, pix), n1 = nc;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                for (int c = 0; c < n1; ++c) {
                    const unsigned char v = s[static_cast<size_t>(y) * static_cast<size_t>(stride) + static_cast<size_t>(x) * static_cast<size_t>(n1) + static_cast<size_t>(c)];
                    if (v > out->maxv[c]) out->maxv[c] = v;
                }
        out->ok = 1;
    }
    fz_always(ctx) {
        fz_drop_device(ctx, dev);
        fz_drop_pixmap(ctx, pix);
        fz_drop_separations(ctx, seps);
        fz_drop_page(ctx, page);
    }
    fz_catch(ctx) { catchMsg(ctx, e); return 0; }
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
    bool bandedExact = true;     // Phase 8.3: flat-fill content only, so a banded render equals a full-page render bit for bit
    char bandedInexactReason[160] = {};
    int sepCount = 0;            // declared separations of the page (all rendered as spot planes in Plates mode)
    char sepNames[FZ_MAX_SEPARATIONS][kSepNameLen] = {};
    int pageIndex = -1;
    int box = -1;
    double dpi = 0;
};

struct ClassifyDevice {
    fz_device super;
    bool safe = true;    // inside the VerifiedBanded envelope (Phase 8.2A)
    bool exact = true;   // flat fills only: no text, shading, transparency, tiles, strokes or images (Phase 8.3)
    char reason[160] = {};
    char exactReason[160] = {};
    void markUnsafe(const char* r) {
        if (safe) {
            safe = false;
            std::snprintf(reason, sizeof reason, "%s", r);
        }
    }
    void markInexact(const char* r) {
        if (exact) {
            exact = false;
            std::snprintf(exactReason, sizeof exactReason, "%s", r);
        }
    }
};

void clsStrokePath(fz_context*, fz_device* dev, const fz_path*, const fz_stroke_state*, fz_matrix, fz_colorspace*, const float*, float, fz_color_params) {
    auto* c = reinterpret_cast<ClassifyDevice*>(dev);
    c->markUnsafe("stroked path or hairline");
    c->markInexact("stroked path");
}
void clsClipStrokePath(fz_context*, fz_device* dev, const fz_path*, const fz_stroke_state*, fz_matrix, fz_rect) {
    auto* c = reinterpret_cast<ClassifyDevice*>(dev);
    c->markUnsafe("stroked clip path");
    c->markInexact("stroked clip path");
}
void clsStrokeText(fz_context*, fz_device* dev, const fz_text*, const fz_stroke_state*, fz_matrix, fz_colorspace*, const float*, float, fz_color_params) {
    auto* c = reinterpret_cast<ClassifyDevice*>(dev);
    c->markUnsafe("stroked text");
    c->markInexact("stroked text");
}
void clsClipStrokeText(fz_context*, fz_device* dev, const fz_text*, const fz_stroke_state*, fz_matrix, fz_rect) {
    auto* c = reinterpret_cast<ClassifyDevice*>(dev);
    c->markUnsafe("stroked text clip");
    c->markInexact("stroked text clip");
}
void clsFillText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix, fz_colorspace*, const float*, float, fz_color_params) {
    auto* c = reinterpret_cast<ClassifyDevice*>(dev);
    c->markInexact("filled text");
    if (!text) return;
    for (const fz_text_span* span = text->head; span; span = span->next) {
        if (span->font && fz_font_t3_procs(ctx, span->font) != nullptr) {
            c->markUnsafe("Type 3 font glyph content");
            return;
        }
    }
}
void clsClipText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix, fz_rect) {
    auto* c = reinterpret_cast<ClassifyDevice*>(dev);
    c->markInexact("text clip");
    if (!text) return;
    for (const fz_text_span* span = text->head; span; span = span->next) {
        if (span->font && fz_font_t3_procs(ctx, span->font) != nullptr) {
            c->markUnsafe("Type 3 font clip text");
            return;
        }
    }
}
void clsFillImage(fz_context*, fz_device* dev, fz_image*, fz_matrix, float, fz_color_params) {
    auto* c = reinterpret_cast<ClassifyDevice*>(dev);
    c->markUnsafe("raster image");
    c->markInexact("raster image");
}
void clsFillImageMask(fz_context*, fz_device* dev, fz_image*, fz_matrix, fz_colorspace*, const float*, float, fz_color_params) {
    auto* c = reinterpret_cast<ClassifyDevice*>(dev);
    c->markUnsafe("raster image mask");
    c->markInexact("raster image mask");
}
void clsClipImageMask(fz_context*, fz_device* dev, fz_image*, fz_matrix, fz_rect) {
    auto* c = reinterpret_cast<ClassifyDevice*>(dev);
    c->markUnsafe("raster image clip mask");
    c->markInexact("raster image clip mask");
}
int clsBeginTile(fz_context*, fz_device* dev, fz_rect, fz_rect, float, float, fz_matrix, int, int) {
    reinterpret_cast<ClassifyDevice*>(dev)->markInexact("tiling pattern");  // the tile body is executed, so its content is classified too
    return 0;  // 0 = not cached; execute tile body
}
// Signatures are those of the fz_device members in the installed MuPDF 1.28.7 (include/mupdf/fitz/device.h:290-329).
void clsFillShade(fz_context*, fz_device* dev, fz_shade*, fz_matrix, float, fz_color_params) {
    reinterpret_cast<ClassifyDevice*>(dev)->markInexact("shading");
}
void clsBeginMask(fz_context*, fz_device* dev, fz_rect, int, fz_colorspace*, const float*, fz_color_params) {
    reinterpret_cast<ClassifyDevice*>(dev)->markInexact("soft mask");
}
void clsBeginGroup(fz_context*, fz_device* dev, fz_rect, fz_colorspace*, int, int, int, float) {
    reinterpret_cast<ClassifyDevice*>(dev)->markInexact("transparency group");
}
// The remaining callbacks are non-marking state changes. Each gets an explicit no-op so that every member of fz_device
// is accounted for here; only fill_path and clip_path stay NULL, and they are the content every strategy is qualified for.
void clsNoop(fz_context*, fz_device*) {}
void clsNoopText(fz_context*, fz_device*, const fz_text*, fz_matrix) {}
void clsNoopFn(fz_context*, fz_device*, fz_function*) {}
void clsNoopFlags(fz_context*, fz_device*, int, int) {}
void clsNoopDefaults(fz_context*, fz_device*, fz_default_colorspaces*) {}
void clsNoopName(fz_context*, fz_device*, const char*) {}
void clsNoopStructure(fz_context*, fz_device*, fz_structure, const char*, int) {}
void clsNoopMetatext(fz_context*, fz_device*, fz_metatext, const char*) {}

void h_classifyDisplayList(fz_context* ctx, fz_display_list* list, fz_matrix ctm, PageState* st) {
    ClassifyDevice* cd = nullptr;
    fz_device* dev = nullptr;
    fz_var(dev);
    st->bandedSafe = true;
    st->bandedUnsafeReason[0] = 0;
    st->bandedExact = true;
    st->bandedInexactReason[0] = 0;
    fz_try(ctx) {
        cd = fz_new_derived_device(ctx, ClassifyDevice);
        dev = &cd->super;
        cd->safe = true;
        cd->exact = true;
        cd->reason[0] = 0;
        cd->exactReason[0] = 0;
        dev->close_device = clsNoop;
        dev->drop_device = clsNoop;
        // Filled and clipped paths are left NULL: they are the content every strategy is qualified for.
        dev->stroke_path = clsStrokePath;
        dev->clip_stroke_path = clsClipStrokePath;
        dev->fill_text = clsFillText;
        dev->clip_text = clsClipText;
        dev->stroke_text = clsStrokeText;
        dev->clip_stroke_text = clsClipStrokeText;
        dev->ignore_text = clsNoopText;
        dev->fill_shade = clsFillShade;
        dev->fill_image = clsFillImage;
        dev->fill_image_mask = clsFillImageMask;
        dev->clip_image_mask = clsClipImageMask;
        dev->pop_clip = clsNoop;
        dev->begin_mask = clsBeginMask;
        dev->end_mask = clsNoopFn;
        dev->begin_group = clsBeginGroup;
        dev->end_group = clsNoop;
        dev->begin_tile = clsBeginTile;
        dev->end_tile = clsNoop;
        dev->render_flags = clsNoopFlags;
        dev->set_default_colorspaces = clsNoopDefaults;
        dev->begin_layer = clsNoopName;
        dev->end_layer = clsNoop;
        dev->begin_structure = clsNoopStructure;
        dev->end_structure = clsNoop;
        dev->begin_metatext = clsNoopMetatext;
        dev->end_metatext = clsNoop;
        fz_cookie cookie;
        std::memset(&cookie, 0, sizeof cookie);
        fz_run_display_list(ctx, list, dev, ctm, fz_infinite_rect, &cookie);
        fz_close_device(ctx, dev);
        if (cookie.errors > 0 || cookie.incomplete) {
            cd->markUnsafe("interrupted or errored display-list classification");
            cd->markInexact("interrupted or errored display-list classification");
        }
        st->bandedSafe = cd->safe;
        std::snprintf(st->bandedUnsafeReason, sizeof st->bandedUnsafeReason, "%s", cd->reason);
        st->bandedExact = cd->exact;
        std::snprintf(st->bandedInexactReason, sizeof st->bandedInexactReason, "%s", cd->exactReason);
    }
    fz_always(ctx) { fz_drop_device(ctx, dev); }
    fz_catch(ctx) {
        st->bandedSafe = false;
        std::snprintf(st->bandedUnsafeReason, sizeof st->bandedUnsafeReason, "%s", "content classification failed");
        st->bandedExact = false;
        std::snprintf(st->bandedInexactReason, sizeof st->bandedInexactReason, "%s", "content classification failed");
    }
}

void h_dropPage(fz_context* ctx, PageState* s) {
    if (!s) return;
    fz_drop_display_list(ctx, s->list);
    fz_drop_separations(ctx, s->seps);
    fz_drop_page(ctx, s->page);
    *s = PageState{};
}

// Cooperative MuPDF cancellation wrapper: polls CancellationToken on the worker thread during leaf
// paint operations and sets fz_cookie::abort so fz_run_display_list / pdf_run_page_with_usage
// stop cleanly at the next node/operator boundary without destroying MuPDF state or touching
// fz_cookie from another thread. (A single in-flight image decode or giant path fill inside
// draw-device completes before the next check.)
struct CancelCheckDevice {
    fz_device super;
    fz_cookie* cookie = nullptr;
    const CancellationToken* token = nullptr;
    bool notifyDraw = false;
};

bool ccAborted(fz_device* dev) {
    auto* cd = reinterpret_cast<CancelCheckDevice*>(dev);
    if (cd->notifyDraw) {
        cd->notifyDraw = false;
        std::function<void()> hook;
        {
            std::lock_guard<std::mutex> lk(gDrawHookMu);
            hook = gDrawHook;
        }
        if (hook) hook();
    }
    if (cd->cookie && cd->cookie->abort) return true;
    if (cd->token && cd->token->isCancellationRequested()) {
        if (cd->cookie) cd->cookie->abort = 1;
        gLastAbortedMidDraw.store(true, std::memory_order_release);
        return true;
    }
    return false;
}

void ccFillPath(fz_context* ctx, fz_device* dev, const fz_path* path, int even_odd, fz_matrix ctm, fz_colorspace* cs, const float* color, float alpha, fz_color_params cp) {
    if (ccAborted(dev)) return;
    fz_fill_path(ctx, dev->passthrough, path, even_odd, ctm, cs, color, alpha, cp);
}
void ccStrokePath(fz_context* ctx, fz_device* dev, const fz_path* path, const fz_stroke_state* stroke, fz_matrix ctm, fz_colorspace* cs, const float* color, float alpha, fz_color_params cp) {
    if (ccAborted(dev)) return;
    fz_stroke_path(ctx, dev->passthrough, path, stroke, ctm, cs, color, alpha, cp);
}
void ccFillText(fz_context* ctx, fz_device* dev, const fz_text* text, fz_matrix ctm, fz_colorspace* cs, const float* color, float alpha, fz_color_params cp) {
    if (ccAborted(dev)) return;
    fz_fill_text(ctx, dev->passthrough, text, ctm, cs, color, alpha, cp);
}
void ccStrokeText(fz_context* ctx, fz_device* dev, const fz_text* text, const fz_stroke_state* stroke, fz_matrix ctm, fz_colorspace* cs, const float* color, float alpha, fz_color_params cp) {
    if (ccAborted(dev)) return;
    fz_stroke_text(ctx, dev->passthrough, text, stroke, ctm, cs, color, alpha, cp);
}
void ccFillShade(fz_context* ctx, fz_device* dev, fz_shade* shade, fz_matrix ctm, float alpha, fz_color_params cp) {
    if (ccAborted(dev)) return;
    fz_fill_shade(ctx, dev->passthrough, shade, ctm, alpha, cp);
}
void ccFillImage(fz_context* ctx, fz_device* dev, fz_image* image, fz_matrix ctm, float alpha, fz_color_params cp) {
    if (ccAborted(dev)) return;
    fz_fill_image(ctx, dev->passthrough, image, ctm, alpha, cp);
}
void ccFillImageMask(fz_context* ctx, fz_device* dev, fz_image* image, fz_matrix ctm, fz_colorspace* cs, const float* color, float alpha, fz_color_params cp) {
    if (ccAborted(dev)) return;
    fz_fill_image_mask(ctx, dev->passthrough, image, ctm, cs, color, alpha, cp);
}

fz_device* wrapWithCancelCheck(fz_context* ctx, fz_device* inner, fz_cookie* cookie, const CancellationToken* token, bool notifyDraw = false) {
    if (!token || !token->canBeCancelled()) return inner;
    CancelCheckDevice* cd = fz_new_derived_passthrough_device(ctx, inner, CancelCheckDevice);
    cd->cookie = cookie;
    cd->token = token;
    cd->notifyDraw = notifyDraw;
    cd->super.fill_path = ccFillPath;
    cd->super.stroke_path = ccStrokePath;
    cd->super.fill_text = ccFillText;
    cd->super.stroke_text = ccStrokeText;
    cd->super.fill_shade = ccFillShade;
    cd->super.fill_image = ccFillImage;
    cd->super.fill_image_mask = ccFillImageMask;
    return &cd->super;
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

int h_loadPage(fz_context* ctx, fz_document* doc, int pageIndex, int box, double dpi, int enableOverprintSim, const char* usage, const CancellationToken* token, PageState* st, int* outCancelled, Err* e) {
    fz_page* page = nullptr;
    fz_display_list* list = nullptr;
    fz_separations* seps = nullptr;
    fz_var(page);
    fz_var(list);
    fz_var(seps);
    if (outCancelled) *outCancelled = 0;
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, pageIndex);
        const fz_rect b = fz_bound_page_box(ctx, page, static_cast<fz_box_type>(box));
        if (!(b.x1 > b.x0) || !(b.y1 > b.y0)) fz_throw(ctx, FZ_ERROR_ARGUMENT, "the selected page box is empty");
        seps = fz_page_separations(ctx, page);
        st->usesOverprint = fz_page_uses_overprint(ctx, page);
        if (!seps && (st->usesOverprint || enableOverprintSim)) seps = fz_new_separations(ctx, 0);
        {
            // Ink identity comes from the separation metadata. A name that cannot be copied whole would silently change
            // which ink a plate belongs to, so the page is refused instead.
            const int n = seps ? fz_count_separations(ctx, seps) : 0;
            for (int i = 0; i < n && i < FZ_MAX_SEPARATIONS; ++i)
                if (!copySepName(fz_separation_name(ctx, seps, i), st->sepNames[i], kSepNameLen))
                    fz_throw(ctx, FZ_ERROR_ARGUMENT, "a separation name is longer than %d bytes and cannot be preserved exactly", kSepNameLen - 1);
            st->sepCount = n;
        }
        {
            // Equivalent of fz_new_display_list_from_page, but with a cookie so interpretation errors are COUNTED instead of silently dropped.
            fz_cookie cookie;
            std::memset(&cookie, 0, sizeof cookie);
            list = fz_new_display_list(ctx, fz_bound_page(ctx, page));
            fz_device* ldev = wrapWithCancelCheck(ctx, fz_new_list_device(ctx, list), &cookie, token);
            fz_try(ctx) {
                runExportPageWithUsage(ctx, page, ldev, fz_identity, usage, &cookie);
                fz_close_device(ctx, ldev);
            }
            fz_always(ctx) { fz_drop_device(ctx, ldev); }
            fz_catch(ctx) { fz_rethrow(ctx); }
            st->interpretErrors = cookie.errors;
            if (cookie.abort || (token && token->isCancellationRequested())) {
                if (outCancelled) *outCancelled = 1;
                fz_throw(ctx, FZ_ERROR_ABORT, "cancelled");
            }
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

// ---- Phase 8.3: plate rendering ------------------------------------------------------------
// The viewer engine's policy (core/PdfSeparationEngine.cpp): EVERY separation the page declares becomes its own spot
// plane (FZ_SEPARATION_SPOT). Unselected inks are not disabled, because MuPDF grants overprint protection to the
// process plates only for source colorants that are in the SPOT state (draw-device.c set_op_from_spaces): disabling a
// colorant would change the process plates under a multi-ink DeviceN painted with overprint. Selection happens later,
// by channel name, never by changing the render.

/** Renders separation `i` as its own spot plane. Returns 0 if MuPDF refused. */
int h_setSpot(fz_context* ctx, fz_separations* seps, int i) {
    int ok = 0;
    fz_try(ctx) { fz_set_separation_behavior(ctx, seps, i, FZ_SEPARATION_SPOT); ok = 1; }
    fz_catch(ctx) { ok = 0; }
    return ok;
}
int h_isSpot(fz_context* ctx, fz_separations* seps, int i) {
    int ok = 0;
    fz_try(ctx) { ok = fz_separation_current_behavior(ctx, seps, i) == FZ_SEPARATION_SPOT; }
    fz_catch(ctx) { ok = 0; }
    return ok;
}
int h_colorspaceIsCmyk4(fz_context* ctx, fz_colorspace* cs) {
    int ok = 0;
    fz_try(ctx) { ok = cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_CMYK && fz_colorspace_n(ctx, cs) == 4; }
    fz_catch(ctx) { ok = 0; }
    return ok;
}
/** Copies the colorant names of a four-component colour space into `out`; 0 when they are not available. */
int h_colorantNames(fz_context* ctx, fz_colorspace* cs, char out[4][64]) {
    int ok = 0;
    fz_try(ctx) {
        for (int i = 0; i < 4; ++i) copySepName(fz_colorspace_colorant(ctx, cs, i), out[i], 64);
        ok = out[0][0] && out[1][0] && out[2][0] && out[3][0];
    }
    fz_catch(ctx) { ok = 0; }
    return ok;
}
/** Spot and alpha counts of a pixmap (metadata; the sample layout itself is checked by the caller). */
int h_pixmapLayout(fz_context* ctx, fz_pixmap* p, int* spots, int* alpha) {
    int ok = 0;
    fz_try(ctx) {
        *spots = fz_pixmap_spots(ctx, p);
        *alpha = fz_pixmap_alpha(ctx, p);
        ok = 1;
    }
    fz_catch(ctx) { ok = 0; }
    return ok;
}

/** Renders rows [y0, y1) of the page raster. The caller drops the returned pixmap with h_dropPixmap. */
int h_renderBand(fz_context* ctx, PageState* st, fz_colorspace* cs, int whiteBackground, int width, int y0, int y1, int aaBits, fz_cookie* cookie,
                 const CancellationToken* token, fz_pixmap** out, Err* e) {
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
        dev = wrapWithCancelCheck(ctx, fz_new_draw_device(ctx, fz_identity, pix), cookie, token, true);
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
    std::vector<std::string> spotNameList;  // alive while `page` is loaded; handed to BandView::spotNames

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
std::vector<std::string> MupdfRasterizer::currentPageSeparationNames() const {
    std::vector<std::string> out;
    if (!d_->ctx || !d_->page.seps) return out;
    const int n = h_sepCount(d_->ctx, d_->page.seps);
    out.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        char nm[kSepNameLen];
        if (h_sepName(d_->ctx, d_->page.seps, i, nm, sizeof nm)) out.emplace_back(nm);
        else out.emplace_back();
    }
    return out;
}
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

    if (mode == TiffColorMode::CompositeCmyk || mode == TiffColorMode::Plates) {
        d.outComponents = 4;
        d.white = false;
        if (cp.conversion == IccConversionPolicy::ExplicitProfile) {
            d.release();
            return BackendStatus::failed("color.explicit_cmyk_unavailable", "An explicit CMYK destination profile is not available: the conversion cannot be independently validated yet.");
        }
        d.cs = fz_device_cmyk(d.ctx);
        d.color.pixelSpace = mode == TiffColorMode::Plates
            ? "Separation coverage (DeviceCMYK + spot planes; 0 = no ink, 255 = solid ink)"
            : "DeviceCMYK (document DeviceCMYK values are written unchanged)";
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
        if (mode == TiffColorMode::Plates) {
            // Plate identity is read from the colour space's colorant names. MuPDF's DeviceCMYK always reports
            // Cyan/Magenta/Yellow/Black; an arbitrary OutputIntent profile is not guaranteed to, and a colour space
            // whose component names cannot be read cannot be mapped to plates exactly. Refuse instead of guessing.
            char names[4][64];
            if (!h_colorspaceIsCmyk4(d.ctx, d.cs) || !h_colorantNames(d.ctx, d.cs, names) || std::strcmp(names[0], "Cyan") != 0 ||
                std::strcmp(names[1], "Magenta") != 0 || std::strcmp(names[2], "Yellow") != 0 || std::strcmp(names[3], "Black") != 0) {
                d.release();
                return BackendStatus::failed("color.plates_colorspace",
                     "Plate export needs a four-component CMYK colour space whose components are named Cyan, Magenta, Yellow and Black; "
                     "the document's OutputIntent profile does not provide that. Composite CMYK export is available.");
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
        const bool plates = d.settings.colorMode == TiffColorMode::Plates;
        if (!plates) {
            // Composite output: scan all page resources (including patterns, Type 3, soft masks and annotations)
            // so technical spot inks are never missed, and measure Print-visible coverage when spots are present.
            InkScan scan;
            Err serr, merr;
            const bool scanOk = h_scanPageInks(d.ctx, d.doc, i, &scan, &serr) != 0;
            if (!scanOk) {
                rep.identityAvailable = false;
                d.warnings.push_back(warn("ink.scan_failed", "Page " + std::to_string(i + 1) + " could not be scanned for colourants: " + serr.msg));
            } else {
                if (!scan.complete) rep.identityAvailable = false;
                if (raw->sepCount > 0 || scan.count > 0) {
                    Measure m;
                    fz_colorspace* measureCs = (d.settings.colorMode == TiffColorMode::CompositeCmyk && d.cs)
                        ? d.cs : fz_device_cmyk(d.ctx);
                    if (h_measurePage(d.ctx, d.doc, i, measureCs, renderUsageName(d.settings.renderUsage), &m, &merr) != 0) {
                        for (int c = 0; c < 4; ++c) {
                            PageInk pi;
                            pi.ink = makeProcessInk(static_cast<ProcessChannel>(c + 1));
                            pi.maxCoverage = m.maxv[c] / 2.55;
                            pi.origin = ColorantOrigin::Process;
                            pi.separationIndex = -1;
                            rep.inks.push_back(pi);
                        }
                        for (int s = 0; s < m.spots; ++s) {
                            std::string name = m.names[s];
                            if (name.empty() || name == "All" || name == "None") continue;
                            PageInk pi;
                            pi.ink = makeSpotInk(name);
                            pi.maxCoverage = m.maxv[4 + s] / 2.55;
                            pi.origin = ColorantOrigin::Separation;
                            pi.separationIndex = s;
                            rep.inks.push_back(pi);
                        }
                        for (int k = 0; k < scan.count; ++k) {
                            std::string name = scan.name[k];
                            if (name.empty() || name == "All" || name == "None") continue;
                            bool already = false;
                            for (const auto& existing : rep.inks) {
                                if (existing.ink.name == name) { already = true; break; }
                            }
                            if (!already) {
                                PageInk pi;
                                pi.ink = makeSpotInk(name);
                                pi.maxCoverage = -1.0;  // declared in unseparable resource (pattern/Type 3/SMask/annot)
                                pi.origin = ColorantOrigin::Separation;
                                pi.separationIndex = -1;
                                rep.inks.push_back(pi);
                            }
                        }
                    } else {
                        rep.identityAvailable = false;
                        const ProcessChannel chans[4] = {ProcessChannel::Cyan, ProcessChannel::Magenta, ProcessChannel::Yellow, ProcessChannel::Black};
                        for (ProcessChannel c : chans) rep.inks.push_back({makeProcessInk(c), -1.0});
                        const int n = std::min(raw->sepCount, kMaxSepNames);
                        for (int s = 0; s < n; ++s) {
                            std::string name = raw->sepNames[s];
                            if (name.empty() || name == "All" || name == "None") continue;
                            rep.inks.push_back({makeSpotInk(name), -1.0});
                        }
                    }
                } else {
                    const ProcessChannel chans[4] = {ProcessChannel::Cyan, ProcessChannel::Magenta, ProcessChannel::Yellow, ProcessChannel::Black};
                    for (ProcessChannel c : chans) rep.inks.push_back({makeProcessInk(c), -1.0});
                }
            }
            if (raw->sepCount > kMaxSepNames) truncatedSeps = true;
        } else {
            // Plate output needs exact ink identity AND measured presence:
            //  * the definition scan walks every resource the page can render from (including pattern and annotation
            //    resources MuPDF's separation list does not cover) and records each colorant with its definition key;
            //  * the measurement renders the page once at reduced resolution with every separation as a spot plane and
            //    records the maximum coverage of each component, which separates "declared but uninked" from "inked".
            InkScan scan;
            Err serr, merr;
            Measure m;
            const bool scanOk = h_scanPageInks(d.ctx, d.doc, i, &scan, &serr) != 0;
            const bool measured = scanOk && h_measurePage(d.ctx, d.doc, i, d.cs, renderUsageName(d.settings.renderUsage), &m, &merr) != 0;
            if (!scanOk) {
                rep.identityAvailable = false;
                d.warnings.push_back(warn("ink.scan_failed", "Page " + std::to_string(i + 1) + " could not be scanned for colourants: " + serr.msg));
            } else if (!measured) {
                rep.identityAvailable = false;
                d.warnings.push_back(warn("ink.measure_failed", "Page " + std::to_string(i + 1) + " could not be measured for ink coverage: " + merr.msg));
            } else {
                for (int c = 0; c < 4; ++c) {
                    PageInk pi;
                    pi.ink = makeProcessInk(static_cast<ProcessChannel>(c + 1));  // enum: 1=Cyan .. 4=Black
                    pi.maxCoverage = m.maxv[c] / 2.55;
                    pi.origin = ColorantOrigin::Process;
                    pi.separationIndex = -1;
                    rep.inks.push_back(pi);
                }
                for (int s = 0; s < m.spots; ++s) {
                    std::string name = m.names[s];
                    if (name.empty() || name == "All" || name == "None") continue;
                    PageInk pi;
                    pi.ink = makeSpotInk(name);
                    pi.maxCoverage = m.maxv[4 + s] / 2.55;
                    pi.origin = ColorantOrigin::Separation;
                    pi.separationIndex = s;
                    for (int k = 0; k < scan.count; ++k)
                        if (scan.origin[k] == 1 && name == scan.name[k]) { pi.definitionKey = scan.key[k]; break; }
                    rep.inks.push_back(pi);
                }
                // Colorants the scan found but MuPDF does not render as spot planes: they fold into the process plates.
                // Both Separation and DeviceN colorants must be checked; DeviceN names declared only in an annotation,
                // pattern or soft-mask resource are just as invisible to fz_page_separations.
                for (int k = 0; k < scan.count; ++k) {
                    bool declared = false;
                    for (int s = 0; s < m.spots; ++s) if (std::strcmp(m.names[s], scan.name[k]) == 0) { declared = true; break; }
                    if (declared) continue;
                    rep.issues.push_back(warn("ink.folded_by_renderer",
                        "Colorant '" + std::string(scan.name[k]) + "' on page " + std::to_string(i + 1) +
                        " is declared outside the page's separable resources, so MuPDF converts it through its alternate colour space into the process plates. "
                        "No plate can represent it; refusing beats silently wrong output."));
                }
                if (!scan.complete)
                    rep.issues.push_back(warn("ink.scan_incomplete", "The colour space scan of page " + std::to_string(i + 1) +
                        " hit its structural limit; the colorant list may be incomplete."));
                if (m.nameTruncated)
                    rep.issues.push_back(warn("ink.name_too_long", "A separation name on page " + std::to_string(i + 1) +
                        " is too long to preserve; its plate cannot be written under the exact ink name."));
                if (m.cookieErrors > 0)
                    rep.measurementErrors = static_cast<int>(m.cookieErrors);
            }
        }
        out->pageInks.push_back(std::move(rep));
    }
    if (truncatedSeps) {
        d.warnings.push_back(warn("ink.too_many_spots", "A page declares more than " + std::to_string(kMaxSepNames) + " spot colours; the inventory is incomplete (composite output is unaffected)."));
    }
    if (d.settings.colorMode == TiffColorMode::Plates)
        for (const auto& issue : inkIdentityIssues(out->pageInks)) d.warnings.push_back(issue);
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
        d.spotNameList.clear();  // no BandView may outlive the page state it points into
        h_dropPage(d.ctx, &d.page);
        Err err;
        d.diag.allowOutputIntentCmsError = (d.color.outputIntentCount > 0 && d.color.profileSource == RasterColorInfo::ProfileSource::None);
        const int enableOverprintSim =
            (rq.colorMode == TiffColorMode::CompositeCmyk || rq.colorMode == TiffColorMode::Plates) ? 1 : 0;
        int loadCancelled = 0;
        const int loaded = h_loadPage(d.ctx, d.doc, rq.pageIndex, box, rq.dpi, enableOverprintSim, renderUsageName(d.settings.renderUsage), &token, &d.page, &loadCancelled, &err);
        d.diag.allowOutputIntentCmsError = false;
        if (loadCancelled || token.isCancellationRequested())
            return BackendStatus::cancelled();
        if (!loaded)
            return BackendStatus::failed("render.page", "Page " + std::to_string(rq.pageIndex + 1) + " could not be prepared: " + err.msg);
        ++d.stats.pagesPrepared;
        if (d.page.interpretErrors > 0) {
            const int n = d.page.interpretErrors;
            h_dropPage(d.ctx, &d.page);
            return BackendStatus::failed("render.content_errors", "MuPDF reported " + std::to_string(n) + " error(s) while interpreting page " + std::to_string(rq.pageIndex + 1) + "; the page content is damaged and is not exported silently.");
        }
        if (d.settings.renderUsage == RenderUsage::Print) {
            std::vector<std::string> visWarnings;
            std::string visErr;
            if (!PdfSeparationEngine::detectPrintVisibilityLimitations(d.ctx, d.doc, rq.pageIndex, &visWarnings, &visErr)) {
                h_dropPage(d.ctx, &d.page);
                return BackendStatus::failed("render.unsupported_visibility",
                    "Page " + std::to_string(rq.pageIndex + 1) + " visibility inspection failed: " + visErr);
            }
            if (!visWarnings.empty()) {
                h_dropPage(d.ctx, &d.page);
                return BackendStatus::failed("render.unsupported_visibility",
                    "Page " + std::to_string(rq.pageIndex + 1) + " cannot be exported with verified Print visibility: " + visWarnings.front());
            }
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
        d.spotNameList.assign(d.page.sepNames, d.page.sepNames + d.page.sepCount);

        // ---- separation behaviour:
        //   * Composite modes: spots/technical inks fold into the composite or are omitted, by policy.
        //   * Plates mode: EVERY declared separation becomes a spot plane (the viewer engine's policy), so the process
        //     plates keep MuPDF's exact overprint behaviour for all colorants; selection happens by channel, later.
        if (d.settings.colorMode == TiffColorMode::Plates) {
            const int n = h_sepCount(d.ctx, d.page.seps);
            if (n != d.page.sepCount)
                return BackendStatus::failed("render.spot_state", "The page's separation list changed between inspection and rendering.");
            bool all = true;
            for (int s = 0; s < n; ++s)
                if (!h_setSpot(d.ctx, d.page.seps, s) || !h_isSpot(d.ctx, d.page.seps, s)) all = false;
            if (!all)
                return BackendStatus::failed("render.spot_state", "MuPDF refused to render a declared separation as its own spot plane; plate identity cannot be guaranteed.");
        } else if (d.page.seps) {
            const int n = h_sepCount(d.ctx, d.page.seps);
            for (int s = 0; s < n; ++s) {
                char nm[kSepNameLen];
                if (!h_sepName(d.ctx, d.page.seps, s, nm, sizeof nm)) continue;
                const bool technical = isTechnical(nm);
                const SpotFoldPolicy pol = technical ? d.settings.compositeInks.technicalInks : d.settings.compositeInks.ordinarySpots;
                h_setBehavior(d.ctx, d.page.seps, s, pol == SpotFoldPolicy::FoldIntoComposite);
            }
        }
        // Plates (subtractive CMYK + spot planes) simulate overprint; only RGB and gray do not.
        if (d.page.usesOverprint && (d.settings.colorMode == TiffColorMode::CompositeRgb || d.settings.colorMode == TiffColorMode::Gray) &&
            !d.warnedOverprint[static_cast<size_t>(rq.pageIndex)]) {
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
    if (rq.requireExactBanded) {
        // Phase 8.3 (1-bit output): a thresholded banded render equals a thresholded full-page render only for content
        // whose 8-bit bands are already identical, i.e. flat fills. Anything else is refused, never thresholded with a
        // tolerance that does not exist for binary output.
        if (rq.overlapRows < 16)
            return BackendStatus::failed("render.banding_inexact_content", "Banded 1-bit output requires at least 16 overlap rows.");
        if (!d.page.bandedExact)
            return BackendStatus::failed("render.banding_inexact_content", "Page " + std::to_string(rq.pageIndex + 1) +
                                                                               " contains " + d.page.bandedInexactReason +
                                                                               "; banded 1-bit output is only exact for flat fills. Full-page rendering is required.");
    }

    const int W = d.page.widthPx, H = d.page.heightPx;
    const int overlap = std::max(0, rq.overlapRows);
    const int y0 = std::max(0, rq.firstRow - overlap);
    const int y1 = std::min(H, rq.firstRow + rq.rowCount + overlap);

    fz_cookie cookie;
    std::memset(&cookie, 0, sizeof cookie);
    gLastAbortedMidDraw.store(false, std::memory_order_release);
    const auto t0 = std::chrono::steady_clock::now();
    fz_pixmap* pix = nullptr;
    Err err;
    if (!h_renderBand(d.ctx, &d.page, d.cs, d.white ? 1 : 0, W, y0, y1, rq.antialias == Antialias::On ? 8 : 0, &cookie, &token, &pix, &err))
        return BackendStatus::failed("render.failed", "Rendering failed on page " + std::to_string(rq.pageIndex + 1) + ": " + err.msg);
    if (cookie.abort || token.isCancellationRequested()) {
        if (pix) h_dropPixmap(d.ctx, pix);
        return BackendStatus::cancelled();
    }
    unsigned renderCe = 0; std::string renderCeMsg;
    const bool hasRenderCe = d.takeContentErrors(&renderCe, &renderCeMsg);
    d.collectDiagnostics();
    d.stats.renderMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    ++d.stats.bands;

    const unsigned char* samples = nullptr;
    int comps = 0, pw = 0, ph = 0;
    size_t stride = 0;
    int plateSpots = 0, plateAlpha = 0;
    BackendStatus st = BackendStatus::ok();
    const int expectedComps = d.settings.colorMode == TiffColorMode::Plates ? 4 + d.page.sepCount : d.outComponents;
    if (!h_pixmapInfo(d.ctx, pix, &samples, &comps, &stride, &pw, &ph)) {
        st = BackendStatus::failed("render.pixmap", "The rendered band could not be inspected.");
    } else if (comps != expectedComps || pw != W || ph != y1 - y0 || stride != static_cast<size_t>(W) * static_cast<size_t>(comps)) {
        st = BackendStatus::failed("render.layout", "Unexpected pixmap layout (" + std::to_string(comps) + " components, expected " + std::to_string(expectedComps) + ", " +
                                                    std::to_string(pw) + "x" + std::to_string(ph) + ", stride " + std::to_string(stride) + ").");
    } else if (d.settings.colorMode == TiffColorMode::Plates) {
        // Sample layout verified against the separation METADATA, not assumed from the component count: the pixmap must
        // carry exactly the declared spot planes and no alpha channel (a stray alpha plane would shift every plate).
        if (!h_pixmapLayout(d.ctx, pix, &plateSpots, &plateAlpha) || plateSpots != d.page.sepCount || plateAlpha != 0) {
            st = BackendStatus::failed("render.layout", "The rendered band has " + std::to_string(plateSpots) + " spot plane(s) and alpha=" +
                                                            std::to_string(plateAlpha) + "; expected " + std::to_string(d.page.sepCount) + " spot planes and no alpha.");
        }
    }
    if (st.isOk() && (cookie.errors > 0 || hasRenderCe)) {
        const unsigned totalErr = static_cast<unsigned>(cookie.errors) + renderCe;
        st = BackendStatus::failed("render.content_errors", "MuPDF reported " + std::to_string(totalErr) + " content-affecting error(s) while rendering page " + std::to_string(rq.pageIndex + 1) +
                                                            (renderCeMsg.empty() ? std::string() : ": " + renderCeMsg) + "; the page content is damaged and is not exported silently.");
    }
    if (st.isOk()) {
        d.stats.peakPixmapBytes = std::max<std::uint64_t>(d.stats.peakPixmapBytes, static_cast<std::uint64_t>(stride) * static_cast<std::uint64_t>(ph));
        BandView v;
        v.samples = samples + static_cast<size_t>(rq.firstRow - y0) * stride;
        v.widthPx = static_cast<std::uint32_t>(W);
        v.rows = rq.rowCount;
        v.components = comps;
        v.rowBytes = stride;
        v.firstRow = rq.firstRow;
        if (d.settings.colorMode == TiffColorMode::Plates)
            v.spotNames = &d.spotNameList;  // identity from the separation metadata, never from channel position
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
std::vector<std::string> MupdfRasterizer::currentPageSeparationNames() const { return {}; }
std::vector<ExportIssue> MupdfRasterizer::takeWarnings() { return {}; }
BackendStatus makeBoxAdjustedPdf(const std::string&, const std::string&, const std::vector<AdjustedPageBox>&, const CancellationToken&) {
    return BackendStatus::failed("render.unavailable", "This build has no MuPDF.");
}
}  // namespace pdffix::pexport

#endif
