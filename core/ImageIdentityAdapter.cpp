// ImageIdentityAdapter (Phase 7.2): see the header and docs/prepress/PHASE7_PROCESSOR_ADAPTER_DESIGN.md.
//
// MuPDF memory-safety rules of this project (as in ObjectScanner.cpp):
//  * a function that contains fz_try holds only POD locals (setjmp/longjmp skips C++ destructors);
//  * C++ work (strings, vectors, locks) happens in separate noexcept helpers that catch everything;
//  * no C++ exception ever crosses a MuPDF callback boundary;
//  * no fz_context is dropped inside fz_try / fz_always / fz_catch.
#include "ImageIdentityAdapter.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#endif

namespace pdffix::imgid {

// =============================================================================================
// Version qualification
// =============================================================================================

#if PDFFIX_HAVE_MUPDF && FZ_VERSION_MAJOR == 1 && FZ_VERSION_MINOR == 28
#define PDFFIX_IMGID_HOOKS 1
#if FZ_VERSION_PATCH == 7
constexpr Qualification kQualification = Qualification::Verified;
#else
constexpr Qualification kQualification = Qualification::SourceCompatibleUnqualified;
#endif
#else
#define PDFFIX_IMGID_HOOKS 0
constexpr Qualification kQualification = Qualification::Unsupported;
#endif

const char* qualificationName(Qualification q) {
    switch (q) {
        case Qualification::Verified: return "Verified";
        case Qualification::SourceCompatibleUnqualified: return "SourceCompatibleUnqualified";
        case Qualification::Unsupported: return "Unsupported";
    }
    return "?";
}

const char* capabilityStateName(CapabilityState s) {
    switch (s) {
        case CapabilityState::NotChecked: return "NotChecked";
        case CapabilityState::Available: return "Available";
        case CapabilityState::Disabled: return "Disabled";
    }
    return "?";
}

VersionInfo versionInfo() {
    VersionInfo v;
#if PDFFIX_HAVE_MUPDF
    v.compiled = FZ_VERSION;
#else
    v.compiled = "none";
#endif
    v.qualification = kQualification;
    return v;
}

// =============================================================================================
// Per-scan state
// =============================================================================================

namespace {

enum class FrameKind { Page, Form, Unscoped };

struct Frame {
    int depth = 0;  // resource-stack depth at which this container's operators run
    FrameKind kind = FrameKind::Unscoped;
    int xref = 0;   // form xref (Form) or page index (Page)
    int inlineNext = 0;
};

struct Pending {
    fz_image* image = nullptr;  // borrowed for the duration of one operator only
    fz_image* mask = nullptr;
    ImageOrigin origin = ImageOrigin::Unknown;
    std::optional<std::string> key;
    std::optional<int> xref;
    MetaReason reason = MetaReason::NoOperatorContext;
    std::vector<int> formPath;
    bool unscoped = false;
    int callbacks = 0;
};

std::atomic<unsigned> g_registryMissEpoch{0};

}  // namespace

struct AdapterState::Impl {
    int pageIndex = 0;
    bool selfTest = false;
    std::vector<Frame> frames;
    bool announce = false;
    FrameKind announceKind = FrameKind::Unscoped;
    int announceXref = 0;
    std::vector<Pending> pending;
    IdentityDiagnostics diag;
    unsigned missEpochAtStart = 0;

    void fail(const char* why) noexcept {
        if (!diag.adapterFailed) {
            diag.adapterFailed = true;
            try {
                diag.failure = why;
            } catch (...) {
            }
        }
    }
};

AdapterState::AdapterState(int pageIndex) : impl_(new Impl()) {
    impl_->pageIndex = pageIndex;
    impl_->missEpochAtStart = g_registryMissEpoch.load();
}
AdapterState::~AdapterState() = default;

const IdentityDiagnostics& AdapterState::diagnostics() const { return impl_->diag; }
bool AdapterState::failed() const { return impl_->diag.adapterFailed; }

void AdapterState::finish() noexcept {
    Impl* s = impl_.get();
    if (!s->pending.empty()) s->fail("unbalanced operator frames after the page run");
    if (s->diag.processorsAttached != s->diag.processorsDetached) s->fail("a processor was not detached");
    if (g_registryMissEpoch.load() != s->missEpochAtStart) {
        ++s->diag.registryMisses;
        s->fail("processor registry miss during the scan");
    }
}

// =============================================================================================
// Device-side attribution (shared by the scanner and the self-test)
// =============================================================================================

Attribution attribute(AdapterState* state, fz_image* image, PaintKind kind) noexcept {
    Attribution a;
    if (!state) return a;
    AdapterState::Impl* s = state->impl();
    try {
        ++s->diag.callbacks;
        if (s->pending.empty()) {
            ++s->diag.unattributed;
            return a;
        }
        Pending& p = s->pending.back();
        if (image && image == p.image) {
            ++s->diag.pointerMatched;
            ++p.callbacks;
            a.attributed = true;
            a.origin = p.origin;
            a.key = p.key;
            a.xref = p.xref;
            a.formPathKnown = true;
            a.formPath = p.formPath;
            a.inUnscopedContainer = p.unscoped;
            a.reason = p.key ? MetaReason::None : p.reason;
            return a;
        }
        if (image && p.mask && image == p.mask && kind == PaintKind::ClipImageMask) {
            ++s->diag.maskClipCallbacks;
            a.maskOfOperator = true;
            a.origin = p.origin;
            a.key = p.key;
            a.xref = p.xref;
            a.reason = p.key ? MetaReason::None : p.reason;
            return a;
        }
        ++s->diag.unattributed;  // never assigned to the nearest operator
        return Attribution();
    } catch (...) {
        s->fail("attribution bookkeeping failed");
        return Attribution();
    }
}

// =============================================================================================
// Test control state
// =============================================================================================

namespace {

std::atomic<int> g_fault{static_cast<int>(testing::Fault::None)};
std::atomic<int> g_faultSkip{0};
std::atomic<bool> g_forceSelfTestFailure{false};

/** True once for an armed fault (outside the self-test). */
bool faultFires(testing::Fault f, const AdapterState::Impl* s) noexcept {
    if (g_fault.load() != static_cast<int>(f)) return false;
    if (s && s->selfTest) return false;
    if (g_faultSkip.fetch_sub(1) > 0) return false;
    int expected = static_cast<int>(f);
    return g_fault.compare_exchange_strong(expected, static_cast<int>(testing::Fault::None));
}

}  // namespace

#if PDFFIX_IMGID_HOOKS

// =============================================================================================
// Registry: processor -> (state, saved originals). Holds no identity data.
// =============================================================================================

namespace {

using DoImageFn = void (*)(fz_context*, pdf_processor*, const char*, fz_image*);
using BIFn = void (*)(fz_context*, pdf_processor*, fz_image*, const char*);
using DoFormFn = void (*)(fz_context*, pdf_processor*, const char*, pdf_obj*);
using PushFn = void (*)(fz_context*, pdf_processor*, pdf_obj*);
using DropFn = void (*)(fz_context*, pdf_processor*);

/** POD: safe to hold in a frame that contains fz_try. */
struct Originals {
    DoImageFn doImage;
    BIFn bi;
    DoFormFn doForm;
    PushFn push;
    DropFn drop;
};

struct Entry {
    pdf_processor* proc;
    AdapterState::Impl* st;
    Originals orig;
};

std::mutex g_registryMutex;
std::vector<Entry> g_registry;
// Fallback for a (defensive) registry miss: the originals of the first processor attached by a page run.
// pdf_new_run_processor() installs op_BI / op_Do_image only when the device has image callbacks (otherwise
// the no-op defaults stay), so the fallback is captured only from page runs (scanner devices always have
// them) and never from the lifecycle probe. pdf_run_BI / pdf_run_Do_image are safe on any device: a device
// without image callbacks simply ignores the paint.
bool g_haveCanonical = false;
Originals g_canonical{};

/** noexcept lookup; on a miss returns the canonical originals and a null state. */
void lookup(pdf_processor* proc, AdapterState::Impl* forTestState, Entry* out) noexcept {
    out->proc = proc;
    out->st = nullptr;
    std::memset(&out->orig, 0, sizeof(out->orig));
    bool found = false;
    try {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        for (const Entry& e : g_registry) {
            if (e.proc == proc) {
                *out = e;
                found = true;
                break;
            }
        }
        if (found && faultFires(testing::Fault::RegistryMiss, out->st)) found = false;
        if (!found) out->orig = g_canonical;
    } catch (...) {
        out->orig = g_canonical;
    }
    (void)forTestState;
    if (!found) {
        out->st = nullptr;
        g_registryMissEpoch.fetch_add(1);
    }
}

bool registerEntry(const Entry& e, bool canonicalSource) noexcept {
    try {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        if (faultFires(testing::Fault::AttachFailure, e.st)) return false;
        g_registry.push_back(e);
        if (canonicalSource && !g_haveCanonical) {
            g_canonical = e.orig;
            g_haveCanonical = true;
        }
        return true;
    } catch (...) {
        return false;
    }
}

/** Removes the entry; returns its originals through *orig. */
bool unregisterEntry(pdf_processor* proc, Entry* removed) noexcept {
    try {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        for (size_t i = 0; i < g_registry.size(); ++i) {
            if (g_registry[i].proc == proc) {
                if (removed) *removed = g_registry[i];
                g_registry.erase(g_registry.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            }
        }
    } catch (...) {
    }
    return false;
}

int rstackDepth(pdf_processor* proc) {
    int d = 0;
    for (pdf_resource_stack* n = proc->rstack; n; n = n->next) ++d;
    return d;
}

void trimFrames(AdapterState::Impl* s, int depth) {
    while (!s->frames.empty() && s->frames.back().depth > depth) s->frames.pop_back();
}

/** MuPDF part: resolve an XObject name exactly as the interpreter does. POD locals only. */
pdf_obj* lookupXObject(fz_context* ctx, pdf_processor* proc, const char* name, int* xref) {
    pdf_obj* x = nullptr;
    *xref = 0;
    if (!name) return nullptr;
    fz_try(ctx) {
        x = pdf_lookup_resource(ctx, proc->rstack, PDF_NAME(XObject), name);
        if (x && pdf_is_indirect(ctx, x)) *xref = pdf_to_num(ctx, x);
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        x = nullptr;
    }
    return x;
}

/** MuPDF part: the xref of a form object (0 when direct). POD locals only. */
int formXref(fz_context* ctx, pdf_obj* form) {
    int xref = 0;
    fz_try(ctx) {
        if (form && pdf_is_indirect(ctx, form)) xref = pdf_to_num(ctx, form);
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        xref = 0;
    }
    return xref;
}

// ---- C++ bookkeeping (noexcept; never inside a fz_try frame) ----------------------------------

/** Pushes a pending image-operator frame; returns its index or -1. */
int beginImageOp(fz_context* ctx, AdapterState::Impl* s, pdf_processor* proc, bool isInline, const char* name,
                 fz_image* image) noexcept {
    if (!s) return -1;
    int xref = 0;
    pdf_obj* x = isInline ? nullptr : lookupXObject(ctx, proc, name, &xref);  // MuPDF part, own fz_try
    try {
        if (faultFires(testing::Fault::BookkeepingFailure, s)) throw std::bad_alloc();
        ++s->diag.imageOperators;
        const int depth = rstackDepth(proc);
        trimFrames(s, depth);
        Pending p;
        p.image = image;
        p.mask = image ? image->mask : nullptr;
        for (const Frame& f : s->frames)
            if (f.kind == FrameKind::Form) p.formPath.push_back(f.xref);
        p.unscoped = s->frames.empty() || s->frames.back().kind == FrameKind::Unscoped;
        if (isInline) {
            p.origin = ImageOrigin::Inline;
            if (!s->frames.empty() && s->frames.back().kind != FrameKind::Unscoped) {
                Frame& fr = s->frames.back();
                const std::string container =
                    fr.kind == FrameKind::Page ? pageContainer(fr.xref) : formContainer(fr.xref);
                p.key = inlineKey(container, fr.inlineNext++);
                p.reason = MetaReason::None;
            } else {
                // Pattern cell, soft-mask group, ...: a key here could collide between different containers.
                if (!s->frames.empty()) ++s->frames.back().inlineNext;
                ++s->diag.unscopedInline;
                p.reason = MetaReason::ResourceUnresolved;
            }
        } else {
            p.origin = ImageOrigin::XObject;
            if (x && xref > 0) {
                p.xref = xref;
                p.key = xobjectKey(xref);
                p.reason = MetaReason::None;
            } else {
                ++s->diag.unresolvedXObjects;
                p.reason = MetaReason::ResourceUnresolved;
            }
        }
        s->pending.push_back(std::move(p));
        return static_cast<int>(s->pending.size()) - 1;
    } catch (...) {
        s->fail("image-operator bookkeeping failed");
        return -1;
    }
}

void endImageOp(AdapterState::Impl* s, int index) noexcept {
    if (!s || index < 0) return;
    if (static_cast<int>(s->pending.size()) != index + 1) {
        s->fail("operator frame stack out of balance");
        if (static_cast<int>(s->pending.size()) > index) s->pending.resize(static_cast<size_t>(index));
        return;
    }
    const int n = s->pending.back().callbacks;
    if (n == 0) ++s->diag.operatorsWithoutCallback;
    if (n > 1) ++s->diag.operatorsWithSeveralCallbacks;
    s->pending.pop_back();
}

int beginFormOp(AdapterState::Impl* s, pdf_processor* proc, int xref) noexcept {
    if (!s) return -1;
    try {
        ++s->diag.formOperators;
        const int depth = rstackDepth(proc);
        trimFrames(s, depth);
        s->announce = true;
        s->announceKind = xref > 0 ? FrameKind::Form : FrameKind::Unscoped;
        s->announceXref = xref;
        return depth;
    } catch (...) {
        s->fail("form-operator bookkeeping failed");
        return -1;
    }
}

void endFormOp(AdapterState::Impl* s, int depth) noexcept {
    if (!s || depth < 0) return;
    s->announce = false;
    trimFrames(s, depth);
}

void notePush(AdapterState::Impl* s, pdf_processor* proc) noexcept {
    if (!s) return;
    try {
        // pdf_processor_push_resources() links the new stack node BEFORE calling this hook, so the current depth
        // is the depth at which the pushed container's operators run.
        const int depth = rstackDepth(proc);
        while (!s->frames.empty() && s->frames.back().depth >= depth) s->frames.pop_back();
        Frame f;
        f.depth = depth;
        if (s->announce) {
            f.kind = s->announceKind;
            f.xref = s->announceXref;
        }
        s->announce = false;
        s->frames.push_back(f);
    } catch (...) {
        s->fail("resource-frame bookkeeping failed");
    }
}

void announcePage(AdapterState::Impl* s) noexcept {
    if (!s) return;
    s->frames.clear();
    s->announce = true;
    s->announceKind = FrameKind::Page;
    s->announceXref = s->pageIndex;
}

// ---- Wrappers (C callbacks; POD locals only; MuPDF errors propagate unchanged) ------------------

void wDoImage(fz_context* ctx, pdf_processor* proc, const char* name, fz_image* image) {
    Entry e;
    lookup(proc, nullptr, &e);
    const int idx = beginImageOp(ctx, e.st, proc, false, name, image);
    fz_try(ctx) {
        if (faultFires(testing::Fault::ThrowInImageWrapper, e.st))
            fz_throw(ctx, FZ_ERROR_FORMAT, "injected image-operator failure (test)");
        e.orig.doImage(ctx, proc, name, image);
    }
    fz_always(ctx) { endImageOp(e.st, idx); }
    fz_catch(ctx) { fz_rethrow(ctx); }
}

void wBI(fz_context* ctx, pdf_processor* proc, fz_image* image, const char* csname) {
    Entry e;
    lookup(proc, nullptr, &e);
    const int idx = beginImageOp(ctx, e.st, proc, true, nullptr, image);
    fz_try(ctx) { e.orig.bi(ctx, proc, image, csname); }
    fz_always(ctx) { endImageOp(e.st, idx); }
    fz_catch(ctx) { fz_rethrow(ctx); }
}

void wDoForm(fz_context* ctx, pdf_processor* proc, const char* name, pdf_obj* form) {
    Entry e;
    lookup(proc, nullptr, &e);
    const int depth = beginFormOp(e.st, proc, formXref(ctx, form));
    fz_try(ctx) { e.orig.doForm(ctx, proc, name, form); }
    fz_always(ctx) { endFormOp(e.st, depth); }
    fz_catch(ctx) { fz_rethrow(ctx); }
}

void wPush(fz_context* ctx, pdf_processor* proc, pdf_obj* res) {
    Entry e;
    lookup(proc, nullptr, &e);
    notePush(e.st, proc);
    if (faultFires(testing::Fault::ThrowInPushResources, e.st))
        fz_throw(ctx, FZ_ERROR_FORMAT, "injected resource-push failure (test)");
    e.orig.push(ctx, proc, res);
}

/** Restores the saved originals on the processor (idempotent). */
void restore(pdf_processor* proc, const Originals& o) noexcept {
    proc->op_Do_image = o.doImage;
    proc->op_BI = o.bi;
    proc->op_Do_form = o.doForm;
    proc->push_resources = o.push;
    proc->drop_processor = o.drop;
}

/** Safety net: MuPDF drops the processor while it is still attached. */
void wDrop(fz_context* ctx, pdf_processor* proc) {
    Entry e;
    std::memset(&e, 0, sizeof(e));
    if (unregisterEntry(proc, &e)) {
        restore(proc, e.orig);
        if (e.st) ++e.st->diag.processorsDetached;
    } else {
        e.orig = g_canonical;
        restore(proc, e.orig);
    }
    if (e.orig.drop) e.orig.drop(ctx, proc);
}

/** Attaches the hooks; returns 1 on success. On failure the processor is untouched and the state failed. */
int attach(pdf_processor* proc, AdapterState::Impl* s, bool canonicalSource = true) noexcept {
    if (!proc || !s) return 0;
    Entry e;
    e.proc = proc;
    e.st = s;
    e.orig.doImage = proc->op_Do_image;  // copied before anything is written
    e.orig.bi = proc->op_BI;
    e.orig.doForm = proc->op_Do_form;
    e.orig.push = proc->push_resources;
    e.orig.drop = proc->drop_processor;
    if (!e.orig.doImage || !e.orig.bi || !e.orig.doForm || !e.orig.push) {
        s->fail("run processor lacks an expected operator");
        return 0;
    }
    if (!registerEntry(e, canonicalSource)) {
        s->fail("could not register the processor");
        return 0;
    }
    proc->op_Do_image = wDoImage;
    proc->op_BI = wBI;
    proc->op_Do_form = wDoForm;
    proc->push_resources = wPush;
    proc->drop_processor = wDrop;
    ++s->diag.processorsAttached;
    return 1;
}

/** Restores the originals and unregisters; idempotent; safe in fz_always. */
void detach(pdf_processor* proc, AdapterState::Impl* s) noexcept {
    if (!proc) return;
    Entry e;
    if (unregisterEntry(proc, &e)) {
        restore(proc, e.orig);
        if (s) ++s->diag.processorsDetached;
    }
}

// ---- Page run (mirror of fz_run_page for a PDF page, MuPDF 1.28.7 source) -----------------------

/** pdf_run_annot_with_usage(), with the processor hooked. */
void runAnnot(fz_context* ctx, pdf_page* page, pdf_annot* annot, fz_device* dev, fz_matrix ctm, AdapterState::Impl* s,
              const char* usage) {
    pdf_processor* proc = nullptr;
    fz_default_colorspaces* dcs = nullptr;
    int pushed = 0;
    int attached = 0;
    fz_var(proc);
    fz_var(dcs);
    fz_var(pushed);
    fz_var(attached);

    pdf_annot_push_local_xref(ctx, annot);
    pdf_obj* aobj = pdf_annot_obj(ctx, annot);
    if (pdf_name_eq(ctx, pdf_dict_get(ctx, aobj, PDF_NAME(Subtype)), PDF_NAME(Widget))) {
        pdf_obj* ft = pdf_dict_get_inheritable(ctx, aobj, PDF_NAME(FT));
        pdf_obj* t = pdf_dict_get_inheritable(ctx, aobj, PDF_NAME(T));
        if (ft == nullptr || t == nullptr) {
            pdf_annot_pop_local_xref(ctx, annot);
            return;
        }
    }
    fz_try(ctx) {
        fz_rect mediabox;
        fz_matrix pageCtm;
        dcs = pdf_load_default_colorspaces(ctx, page->doc, page);
        if (dcs) fz_set_default_colorspaces(ctx, dev, dcs);
        pdf_page_transform(ctx, page, &mediabox, &pageCtm);
        ctm = fz_concat(pageCtm, ctm);
        pdf_obj* sp = pdf_dict_getl(ctx, page->obj, PDF_NAME(StructParent), nullptr);
        const int spNum = pdf_to_int_default(ctx, sp, -1);
        proc = pdf_new_run_processor(ctx, page->doc, dev, ctm, spNum, usage ? usage : "View", nullptr, dcs, nullptr, nullptr, nullptr);
        attached = attach(proc, s);
        announcePage(s);
        pdf_processor_push_resources(ctx, proc, pdf_page_resources(ctx, pdf_annot_page(ctx, annot)));
        pushed = 1;
        pdf_process_annot(ctx, proc, annot, nullptr);
        pdf_close_processor(ctx, proc);
    }
    fz_always(ctx) {
        if (pushed) pdf_drop_obj(ctx, pdf_processor_pop_resources(ctx, proc));
        if (attached) detach(proc, s);
        pdf_drop_processor(ctx, proc);
        fz_drop_default_colorspaces(ctx, dcs);
        pdf_annot_pop_local_xref(ctx, annot);
    }
    fz_catch(ctx) { fz_rethrow(ctx); }
}

/** pdf_run_page_contents_with_usage_imp(), with the processor hooked. */
void runContents(fz_context* ctx, pdf_page* page, fz_device* dev, fz_matrix ctm, AdapterState::Impl* s,
                 const char* usage) {
    pdf_processor* proc = nullptr;
    fz_default_colorspaces* dcs = nullptr;
    fz_colorspace* colorspace = nullptr;
    fz_path* path = nullptr;
    int attached = 0;
    fz_var(proc);
    fz_var(dcs);
    fz_var(colorspace);
    fz_var(path);
    fz_var(attached);

    fz_try(ctx) {
        fz_rect fitzbox;
        fz_matrix pageCtm;
        pdf_document* doc = page->doc;
        dcs = pdf_load_default_colorspaces(ctx, doc, page);
        if (dcs) fz_set_default_colorspaces(ctx, dev, dcs);
        pdf_page_transform(ctx, page, &fitzbox, &pageCtm);
        ctm = fz_concat(pageCtm, ctm);
        fitzbox = fz_transform_rect(fitzbox, ctm);
        pdf_obj* resources = pdf_page_resources(ctx, page);
        pdf_obj* contents = pdf_page_contents(ctx, page);
        const fz_rect mediabox = pdf_dict_get_inheritable_rect(ctx, page->obj, PDF_NAME(MediaBox));
        pdf_obj* cbObj = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(CropBox));
        if (!cbObj) cbObj = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(MediaBox));
        const fz_rect cropbox = pdf_to_rect(ctx, cbObj);

        if (page->transparency) {
            pdf_obj* group = pdf_page_group(ctx, page);
            if (group) {
                pdf_obj* cs = pdf_dict_get(ctx, group, PDF_NAME(CS));
                if (cs) {
                    fz_try(ctx) colorspace = pdf_load_colorspace(ctx, cs);
                    fz_catch(ctx) {
                        fz_rethrow_if(ctx, FZ_ERROR_TRYLATER);
                        fz_rethrow_if(ctx, FZ_ERROR_SYSTEM);
                        fz_report_error(ctx);
                        fz_warn(ctx, "Ignoring Page blending colorspace.");
                    }
                    if (!fz_is_valid_blend_colorspace(ctx, colorspace)) {
                        fz_warn(ctx, "Ignoring invalid Page blending colorspace: %s.", fz_colorspace_name(ctx, colorspace));
                        fz_drop_colorspace(ctx, colorspace);
                        colorspace = nullptr;
                    }
                }
            } else {
                colorspace = fz_keep_colorspace(ctx, fz_default_output_intent(ctx, dcs));
            }
            fz_begin_group(ctx, dev, fitzbox, colorspace, 1, 0, 0, 1);
        }

        pdf_obj* sp = pdf_dict_get(ctx, page->obj, PDF_NAME(StructParents));
        const int spNum = pdf_to_int_default(ctx, sp, -1);
        const int clip = cropbox.x0 > mediabox.x0 || cropbox.x1 < mediabox.x1 || cropbox.y0 > mediabox.y0 ||
                         cropbox.y1 < mediabox.y1;
        if (clip) {
            path = fz_new_path(ctx);
            fz_rectto(ctx, path, cropbox.x0, cropbox.y0, cropbox.x1, cropbox.y1);
            fz_clip_path(ctx, dev, path, 1, ctm, fz_infinite_rect);
        }
        proc = pdf_new_run_processor(ctx, page->doc, dev, ctm, spNum, usage ? usage : "View", nullptr, dcs, nullptr, nullptr, nullptr);
        attached = attach(proc, s);
        announcePage(s);
        pdf_process_contents(ctx, proc, doc, resources, contents, nullptr, nullptr);
        pdf_close_processor(ctx, proc);
        if (clip) fz_pop_clip(ctx, dev);
        if (page->transparency) fz_end_group(ctx, dev);
    }
    fz_always(ctx) {
        if (attached) detach(proc, s);
        fz_drop_path(ctx, path);
        pdf_drop_processor(ctx, proc);
        fz_drop_colorspace(ctx, colorspace);
        fz_drop_default_colorspaces(ctx, dcs);
    }
    fz_catch(ctx) { fz_rethrow(ctx); }
}

/** fz_run_page_contents / _annots / _widgets error policy: abort is swallowed, anything else rethrown. */
void runPart(fz_context* ctx, pdf_page* page, fz_device* dev, fz_matrix ctm, AdapterState::Impl* s, int part,
             const char* usage) {
    fz_try(ctx) {
        if (part == 0) {
            runContents(ctx, page, dev, ctm, s, usage);
        } else {
            pdf_update_page(ctx, page);  // pdf_run_page_annots / _widgets do this first
            for (pdf_annot* a = part == 1 ? pdf_first_annot(ctx, page) : pdf_first_widget(ctx, page); a;
                 a = part == 1 ? pdf_next_annot(ctx, a) : pdf_next_widget(ctx, a))
                runAnnot(ctx, page, a, dev, ctm, s, usage);
        }
    }
    fz_catch(ctx) {
        dev->close_device = nullptr;  // aborted run, don't warn about unclosed device
        fz_rethrow_unless(ctx, FZ_ERROR_ABORT);
        fz_ignore_error(ctx);
    }
}

}  // namespace

int runPageWithIdentity(fz_context* ctx, fz_page* page, fz_device* dev, const float t[6], AdapterState* st,
                        const char* usage) {
    pdf_page* ppage = pdf_page_from_fz_page(ctx, page);
    if (!ppage || !st) return 0;
    const fz_matrix ctm = fz_make_matrix(t[0], t[1], t[2], t[3], t[4], t[5]);
    AdapterState::Impl* s = st->impl();
    runPart(ctx, ppage, dev, ctm, s, 0, usage);
    runPart(ctx, ppage, dev, ctm, s, 1, usage);
    runPart(ctx, ppage, dev, ctm, s, 2, usage);
    return 1;
}

#else  // !PDFFIX_IMGID_HOOKS

int runPageWithIdentity(fz_context*, fz_page*, fz_device*, const float*, AdapterState*, const char*) { return 0; }

#endif  // PDFFIX_IMGID_HOOKS

// =============================================================================================
// Capability self-test
// =============================================================================================

namespace {

/** Paints in the self-test document, in paint order (fill callbacks only). */
const char* const kExpectedPaints[] = {
    "fill x4 []",       // page /Im1
    "fill x4 []",       // page /Im1 again (same resource, second placement)
    "fill x9 [5]",      // form-local /Im1: same name, different resource dictionary -> different xref
    "fill x4 [5]",      // form /X -> the page's image under another name
    "fill i:p0:0 []",   // inline image on the page, after the form (container frame closed correctly)
    "fill x6 []",       // soft-masked image (its mask is not a paint of its own)
};

std::string selfTestPdf() {
    std::vector<std::string> objs(10);
    auto image = [](int w, int h, const char* cs, const std::string& extra, const std::string& data) {
        return "<< /Type /XObject /Subtype /Image /Width " + std::to_string(w) + " /Height " + std::to_string(h) +
               " /ColorSpace " + cs + " /BitsPerComponent 8" + extra + " /Length " + std::to_string(data.size()) +
               " >>\nstream\n" + data + "\nendstream";
    };
    const std::string rgb4("\xC0\x20\x20\x20\xC0\x20\x20\x20\xC0\xC0\xC0\x20", 12);
    const std::string gray4("\x10\x60\xA0\xF0", 4);
    const std::string form = "q 10 0 0 10 0 0 cm /Im1 Do Q q 10 0 0 10 20 0 cm /X Do Q";
    const std::string page =
        "q 20 0 0 20 10 10 cm /Im1 Do Q q 20 0 0 20 40 10 cm /Im1 Do Q q 1 0 0 1 0 50 cm /Fm1 Do Q "
        "q 20 0 0 20 70 10 cm BI /W 2 /H 2 /CS /G /BPC 8 ID " + gray4 + " EI Q q 20 0 0 20 100 10 cm /Im2 Do Q";
    objs[1] = "<< /Type /Catalog /Pages 2 0 R >>";
    objs[2] = "<< /Type /Pages /Kids [3 0 R] /Count 1 >>";
    objs[3] = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 100] "
              "/Resources << /XObject << /Im1 4 0 R /Fm1 5 0 R /Im2 6 0 R >> >> /Contents 8 0 R >>";
    objs[4] = image(2, 2, "/DeviceRGB", "", rgb4);
    objs[5] = "<< /Type /XObject /Subtype /Form /BBox [0 0 100 100] "
              "/Resources << /XObject << /Im1 9 0 R /X 4 0 R >> >> /Length " + std::to_string(form.size()) +
              " >>\nstream\n" + form + "\nendstream";
    objs[6] = image(2, 2, "/DeviceRGB", " /SMask 7 0 R", rgb4);
    objs[7] = image(2, 2, "/DeviceGray", "", gray4);
    objs[8] = "<< /Length " + std::to_string(page.size()) + " >>\nstream\n" + page + "\nendstream";
    objs[9] = image(2, 2, "/DeviceGray", "", gray4);
    std::string pdf = "%PDF-1.7\n";
    std::vector<size_t> offsets(objs.size(), 0);
    for (size_t i = 1; i < objs.size(); ++i) {
        offsets[i] = pdf.size();
        pdf += std::to_string(i) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    const size_t xrefAt = pdf.size();
    pdf += "xref\n0 " + std::to_string(objs.size()) + "\n0000000000 65535 f \n";
    for (size_t i = 1; i < objs.size(); ++i) {
        char line[32];
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", offsets[i]);
        pdf += line;
    }
    pdf += "trailer\n<< /Size " + std::to_string(objs.size()) + " /Root 1 0 R >>\nstartxref\n" +
           std::to_string(xrefAt) + "\n%%EOF\n";
    return pdf;
}

struct RecLog {
    std::vector<std::string> paints;
    bool failed = false;
    float firstA = 0.f;
};

#if PDFFIX_HAVE_MUPDF

struct RecDevice {
    fz_device super;
    AdapterState* st;
    RecLog* log;
};

void recNote(fz_device* dev, fz_image* img, fz_matrix ctm, PaintKind kind) noexcept {
    auto* rd = reinterpret_cast<RecDevice*>(dev);
    const Attribution a = attribute(rd->st, img, kind);
    try {
        if (kind == PaintKind::ClipImageMask && a.maskOfOperator) return;
        std::string line = kind == PaintKind::FillImage ? "fill " : kind == PaintKind::FillImageMask ? "mask " : "clip ";
        line += a.key ? *a.key : "-";
        line += " [";
        for (size_t i = 0; i < a.formPath.size(); ++i) line += (i ? "," : "") + std::to_string(a.formPath[i]);
        line += "]";
        if (rd->log->paints.empty()) rd->log->firstA = ctm.a;
        rd->log->paints.push_back(std::move(line));
    } catch (...) {
        rd->log->failed = true;
    }
}

void recFillImage(fz_context*, fz_device* dev, fz_image* img, fz_matrix ctm, float, fz_color_params) {
    recNote(dev, img, ctm, PaintKind::FillImage);
}
void recFillImageMask(fz_context*, fz_device* dev, fz_image* img, fz_matrix ctm, fz_colorspace*, const float*, float,
                      fz_color_params) {
    recNote(dev, img, ctm, PaintKind::FillImageMask);
}
void recClipImageMask(fz_context*, fz_device* dev, fz_image* img, fz_matrix ctm, fz_rect) {
    recNote(dev, img, ctm, PaintKind::ClipImageMask);
}

/** MuPDF part of the self-test: open the in-memory PDF and run page 0 hooked. POD locals only. */
int selfTestRun(fz_context* ctx, const char* data, size_t len, AdapterState* st, RecLog* log, int* hooked, char* err,
                size_t errCap) {
    fz_stream* stm = nullptr;
    fz_document* doc = nullptr;
    fz_page* page = nullptr;
    fz_device* dev = nullptr;
    int ok = 0;
    fz_var(stm);
    fz_var(doc);
    fz_var(page);
    fz_var(dev);
    fz_try(ctx) {
        stm = fz_open_memory(ctx, reinterpret_cast<const unsigned char*>(data), len);
        doc = &pdf_open_document_with_stream(ctx, stm)->super;
        page = fz_load_page(ctx, doc, 0);
        RecDevice* rd = fz_new_derived_device(ctx, RecDevice);
        dev = &rd->super;
        rd->st = st;
        rd->log = log;
        dev->fill_image = recFillImage;
        dev->fill_image_mask = recFillImageMask;
        dev->clip_image_mask = recClipImageMask;
        const float identity[6] = {1, 0, 0, 1, 0, 0};
        *hooked = runPageWithIdentity(ctx, page, dev, identity, st);
        fz_close_device(ctx, dev);
        ok = 1;
    }
    fz_always(ctx) {
        fz_drop_device(ctx, dev);
        fz_drop_page(ctx, page);
        fz_drop_document(ctx, doc);
        fz_drop_stream(ctx, stm);
    }
    fz_catch(ctx) {
        const char* m = fz_caught_message(ctx);
        std::snprintf(err, errCap, "%s", m ? m : "self-test page run failed");
    }
    return ok;
}

#endif  // PDFFIX_HAVE_MUPDF

std::mutex g_capabilityMutex;  // serializes the one self-test run; never held by a scan
Capability g_capability;
std::atomic<int> g_selfTestRuns{0};

}  // namespace

namespace testing {

void injectFault(Fault f, int skip) {
    g_faultSkip.store(skip);
    g_fault.store(static_cast<int>(f));
}
bool faultPending() { return g_fault.load() != static_cast<int>(Fault::None); }
int selfTestRunCount() { return g_selfTestRuns.load(); }
void setSelfTestForcedFailure(bool force) { g_forceSelfTestFailure.store(force); }
void resetCapability() {
    std::lock_guard<std::mutex> lock(g_capabilityMutex);
    g_capability = Capability();
}

size_t registrySize() {
#if PDFFIX_IMGID_HOOKS
    std::lock_guard<std::mutex> lock(g_registryMutex);
    return g_registry.size();
#else
    return 0;
#endif
}

SelfTestReport runSelfTest(fz_context* ctx) {
    SelfTestReport r;
    const auto t0 = std::chrono::steady_clock::now();
    auto done = [&](const std::string& why) {
        r.passed = why.empty();
        r.firstFailure = why;
        r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return r;
    };
#if !PDFFIX_IMGID_HOOKS
    (void)ctx;
    return done(std::string("MuPDF ") + versionInfo().compiled + " is not supported by the identity adapter");
#else
    if (!ctx) return done("no MuPDF context");
    if (g_forceSelfTestFailure.load()) return done("forced failure (test control)");
    const size_t registryBefore = registrySize();
    const std::string pdf = selfTestPdf();
    AdapterState st(0);
    st.impl()->selfTest = true;
    RecLog log;
    int hooked = 0;
    char err[256] = {0};
    const int ok = selfTestRun(ctx, pdf.data(), pdf.size(), &st, &log, &hooked, err, sizeof err);
    st.finish();
    r.paints = log.paints;
    r.diagnostics = st.diagnostics();
    if (!ok) return done(std::string("self-test page run failed: ") + err);
    if (!hooked) return done("self-test page is not a PDF page");
    if (log.failed) return done("self-test recording failed");
    if (st.failed()) return done("adapter failure: " + st.diagnostics().failure);
    const size_t n = sizeof(kExpectedPaints) / sizeof(kExpectedPaints[0]);
    if (log.paints.size() != n)
        return done("expected " + std::to_string(n) + " image paints, observed " + std::to_string(log.paints.size()) +
                    " (original operators not effective?)");
    for (size_t i = 0; i < n; ++i)
        if (log.paints[i] != kExpectedPaints[i])
            return done("paint " + std::to_string(i) + ": expected '" + kExpectedPaints[i] + "', got '" + log.paints[i] + "'");
    const IdentityDiagnostics& d = st.diagnostics();
    if (d.unattributed != 0) return done("unattributed callbacks: " + std::to_string(d.unattributed));
    if (d.pointerMatched != static_cast<int>(n)) return done("pointer-matched callbacks != paints");
    if (d.imageOperators != 6 || d.formOperators != 1) return done("unexpected operator counts");
    if (d.operatorsWithoutCallback != 0) return done("an image operator produced no callback");
    if (d.processorsAttached < 1 || d.processorsAttached != d.processorsDetached) return done("processor not detached");
    if (registrySize() != registryBefore) return done("registry not cleaned up");
    if (log.firstA != 20.f) return done("unexpected placement matrix in the first paint");
    const LifecycleReport lc = lifecycleProbe(ctx);
    if (!lc.fallbackMatchesOriginals || !lc.hooksInstalledOnAttach || !lc.originalsRestoredOnDetach || !lc.detachIdempotent ||
        !lc.dropWhileAttachedCleansRegistry || !lc.registryBackToStart)
        return done("hook lifecycle check failed" + (lc.error.empty() ? std::string() : ": " + lc.error));
    return done("");
#endif
}

#if PDFFIX_IMGID_HOOKS

namespace {

struct Snapshot {
    void* p[5];
};

Snapshot snap(pdf_processor* proc) {
    Snapshot s;
    s.p[0] = reinterpret_cast<void*>(proc->op_Do_image);
    s.p[1] = reinterpret_cast<void*>(proc->op_BI);
    s.p[2] = reinterpret_cast<void*>(proc->op_Do_form);
    s.p[3] = reinterpret_cast<void*>(proc->push_resources);
    s.p[4] = reinterpret_cast<void*>(proc->drop_processor);
    return s;
}

bool sameSnap(const Snapshot& a, const Snapshot& b) { return std::memcmp(a.p, b.p, sizeof a.p) == 0; }

void probeFillImage(fz_context*, fz_device*, fz_image*, fz_matrix, float, fz_color_params) {}
void probeFillImageMask(fz_context*, fz_device*, fz_image*, fz_matrix, fz_colorspace*, const float*, float,
                        fz_color_params) {}
void probeClipImageMask(fz_context*, fz_device*, fz_image*, fz_matrix, fz_rect) {}

/** MuPDF part: create (or drop) a run processor on a device with image callbacks. POD locals only. */
pdf_processor* newProbeProcessor(fz_context* ctx, fz_device** devOut, pdf_document** docOut, const char* data, size_t len) {
    fz_stream* stm = nullptr;
    pdf_document* doc = nullptr;
    fz_device* dev = nullptr;
    pdf_processor* proc = nullptr;
    fz_var(stm);
    fz_var(doc);
    fz_var(dev);
    fz_var(proc);
    fz_try(ctx) {
        stm = fz_open_memory(ctx, reinterpret_cast<const unsigned char*>(data), len);
        doc = pdf_open_document_with_stream(ctx, stm);
        dev = fz_new_device_of_size(ctx, sizeof(fz_device));
        dev->fill_image = probeFillImage;  // same operator table as a scanning device
        dev->fill_image_mask = probeFillImageMask;
        dev->clip_image_mask = probeClipImageMask;
        proc = pdf_new_run_processor(ctx, doc, dev, fz_identity, -1, "View", nullptr, nullptr, nullptr, nullptr, nullptr);
    }
    fz_always(ctx) { fz_drop_stream(ctx, stm); }
    fz_catch(ctx) {
        fz_report_error(ctx);
        fz_drop_device(ctx, dev);
        pdf_drop_document(ctx, doc);
        dev = nullptr;
        doc = nullptr;
        proc = nullptr;
    }
    *devOut = dev;
    *docOut = doc;
    return proc;
}

void dropProbe(fz_context* ctx, pdf_processor* proc, fz_device* dev, pdf_document* doc) {
    fz_try(ctx) {
        pdf_close_processor(ctx, proc);
        pdf_drop_processor(ctx, proc);
        fz_close_device(ctx, dev);
        fz_drop_device(ctx, dev);
        pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) { fz_report_error(ctx); }
}

}  // namespace

#endif

LifecycleReport lifecycleProbe(fz_context* ctx) {
    LifecycleReport r;
#if PDFFIX_IMGID_HOOKS
    if (!ctx) {
        r.error = "no context";
        return r;
    }
    const size_t before = registrySize();
    const std::string pdf = selfTestPdf();
    fz_device* dev = nullptr;
    pdf_document* doc = nullptr;
    pdf_processor* proc = newProbeProcessor(ctx, &dev, &doc, pdf.data(), pdf.size());
    if (!proc) {
        r.error = "could not create a run processor";
        return r;
    }
    r.created = true;
    AdapterState st(0);
    st.impl()->selfTest = true;
    const Snapshot original = snap(proc);
    attach(proc, st.impl(), false);
    {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        const Snapshot canonical = {{reinterpret_cast<void*>(g_canonical.doImage), reinterpret_cast<void*>(g_canonical.bi),
                                     reinterpret_cast<void*>(g_canonical.doForm), reinterpret_cast<void*>(g_canonical.push),
                                     reinterpret_cast<void*>(g_canonical.drop)}};
        r.fallbackMatchesOriginals = g_haveCanonical && sameSnap(canonical, original);
        if (g_haveCanonical && !r.fallbackMatchesOriginals) r.error = "registry-miss fallback differs from a run processor's originals";
    }
    const Snapshot hooked = snap(proc);
    r.hooksInstalledOnAttach = registrySize() == before + 1 && hooked.p[0] == reinterpret_cast<void*>(wDoImage) &&
                               hooked.p[1] == reinterpret_cast<void*>(wBI) && hooked.p[2] == reinterpret_cast<void*>(wDoForm) &&
                               hooked.p[3] == reinterpret_cast<void*>(wPush) && hooked.p[4] == reinterpret_cast<void*>(wDrop);
    detach(proc, st.impl());
    r.originalsRestoredOnDetach = sameSnap(snap(proc), original) && registrySize() == before;
    detach(proc, st.impl());
    r.detachIdempotent = sameSnap(snap(proc), original) && registrySize() == before;
    attach(proc, st.impl(), false);  // then MuPDF drops it while attached: the drop safety net must clean up
    dropProbe(ctx, proc, dev, doc);
    r.dropWhileAttachedCleansRegistry = registrySize() == before;
    r.registryBackToStart = registrySize() == before;
#else
    (void)ctx;
    r.error = "adapter not compiled for this MuPDF version";
#endif
    return r;
}

}  // namespace testing

Capability currentCapability() noexcept {
    try {
        std::lock_guard<std::mutex> lock(g_capabilityMutex);
        return g_capability;
    } catch (...) {
        return Capability();
    }
}

Capability ensureCapability(fz_context* ctx) noexcept {
    try {
        std::lock_guard<std::mutex> lock(g_capabilityMutex);
        if (g_capability.state != CapabilityState::NotChecked) return g_capability;
        Capability c;
        c.version = versionInfo().compiled;
        c.qualification = kQualification;
        const testing::SelfTestReport r = testing::runSelfTest(ctx);
        ++g_selfTestRuns;
        c.selfTestMs = r.ms;
        c.state = r.passed ? CapabilityState::Available : CapabilityState::Disabled;
        c.reason = r.firstFailure;
        g_capability = c;
        if (!r.passed) {  // logged once per process, not per page or image
            std::fprintf(stderr, "LibreXpress: image identity disabled (geometry only): %s\n", c.reason.c_str());
        } else if (kQualification != Qualification::Verified) {
            std::fprintf(stderr, "LibreXpress: image identity on unqualified MuPDF %s (self-test passed)\n",
                         c.version.c_str());
        }
        return g_capability;
    } catch (...) {
        Capability c;
        c.state = CapabilityState::Disabled;
        c.reason = "capability check failed";
        return c;
    }
}

}  // namespace pdffix::imgid
