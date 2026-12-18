// OE-5A Stage A: Feasibility Gate for Graphics-State-Isolated Colour + Overprint Editing.
// Tests all 14 Stage A scenarios using MuPDF pdf_filter_page_contents (recurse=0) and
// independently authored expected PDFs, comparing composite RGB, C/M/Y/K/Spot plates,
// and ObjectScanner observed overprint/OPM state.

#include "MupdfContext.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"

#include <mupdf/pdf.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;
#define CHECK(expr)                                                                     \
    do {                                                                                \
        if (!(expr)) {                                                                  \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);        \
            ++g_failures;                                                               \
        }                                                                               \
    } while (0)

struct TempDir {
    fs::path path;
    explicit TempDir(const char* name) {
        path = fs::temp_directory_path() / name;
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    std::string file(const std::string& n) const { return (path / n).string(); }
};

std::string buildPdf(const std::vector<std::string>& objects, int rootObj = 1) {
    std::ostringstream out;
    out << "%PDF-1.4\n";
    std::vector<long> offsets(objects.size() + 1, 0);
    for (size_t i = 0; i < objects.size(); ++i) {
        offsets[i + 1] = static_cast<long>(out.tellp());
        out << (i + 1) << " 0 obj\n" << objects[i] << "\nendobj\n";
    }
    const long xrefPos = static_cast<long>(out.tellp());
    out << "xref\n0 " << (objects.size() + 1) << "\n";
    out << "0000000000 65535 f \n";
    for (size_t i = 1; i <= objects.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010ld 00000 n \n", offsets[i]);
        out << buf;
    }
    out << "trailer\n<< /Size " << (objects.size() + 1) << " /Root " << rootObj << " 0 R >>\n";
    out << "startxref\n" << xrefPos << "\n%%EOF\n";
    return out.str();
}

void writeFile(const std::string& path, const std::string& data) {
    std::ofstream f(path, std::ios::binary);
    f.write(data.data(), static_cast<std::streamsize>(data.size()));
}

// ---- Prototype Stage A Graphics-State-Isolated Overprint + Colour Filter ----

enum class OpRequest { Preserve, Enable, Disable };
enum class OpmRequest { Preserve, Zero, One };
enum class ChannelScope { FillOnly, StrokeOnly, FillAndStroke };

struct StageARule {
    float srcCmyk[4] = {0, 0, 0, 1};
    float tol = 0.005f;
    bool changeColor = false;
    float dstCmyk[4] = {0, 0, 0, 1};
    OpRequest fillOp = OpRequest::Preserve;
    OpRequest strokeOp = OpRequest::Preserve;
    OpmRequest opm = OpmRequest::Preserve;
    ChannelScope scope = ChannelScope::FillOnly;
};

struct GState {
    bool cmykFill = false;
    bool cmykStroke = false;
    float fill[4] = {};
    float stroke[4] = {};
    bool fillOp = false;
    bool strokeOp = false;
    int opm = 0;
};

enum PathOpKind { kM = 0, kL, kC, kV, kY, kH, kRe };
struct PathOp {
    PathOpKind kind;
    float a[6];
};
enum ClipKind { kClipNone = 0, kClipNz, kClipEo };

struct StageAFilter {
    pdf_processor super;
    pdf_document* doc;
    const StageARule* rule;
    int* transformed;
    int* refused;
    pdf_obj* resCopy;
    pdf_obj* resStack[64];
    int resDepth;
    pdf_obj* gsRestore[8];
    char nameRestore[8][32];
    pdf_obj* gsCustom[8];
    char nameCustom[8][32];
    GState state;
    GState stack[128];
    int depth;
    PathOp* pathOps;
    size_t pathCount;
    size_t pathCap;
    ClipKind pendingClip;
    bool pathDirty;
};

bool cmykEq(const float a[4], const float b[4], float tol) {
    for (int i = 0; i < 4; ++i)
        if (std::fabs(a[i] - b[i]) > tol) return false;
    return true;
}

void pushPath(fz_context* ctx, StageAFilter* p, PathOpKind k, float a0 = 0, float a1 = 0,
              float a2 = 0, float a3 = 0, float a4 = 0, float a5 = 0) {
    if (p->pathCount >= p->pathCap) {
        size_t next = p->pathCap ? p->pathCap * 2 : 64;
        p->pathOps = fz_realloc_array(ctx, p->pathOps, next, PathOp);
        p->pathCap = next;
    }
    PathOp& op = p->pathOps[p->pathCount++];
    op.kind = k;
    op.a[0] = a0; op.a[1] = a1; op.a[2] = a2;
    op.a[3] = a3; op.a[4] = a4; op.a[5] = a5;
}

void flushPath(fz_context* ctx, StageAFilter* p) {
    pdf_processor* ch = p->super.chain;
    for (size_t i = 0; i < p->pathCount; ++i) {
        const PathOp& op = p->pathOps[i];
        switch (op.kind) {
            case kM: ch->op_m(ctx, ch, op.a[0], op.a[1]); break;
            case kL: ch->op_l(ctx, ch, op.a[0], op.a[1]); break;
            case kC: ch->op_c(ctx, ch, op.a[0], op.a[1], op.a[2], op.a[3], op.a[4], op.a[5]); break;
            case kV: ch->op_v(ctx, ch, op.a[0], op.a[1], op.a[2], op.a[3]); break;
            case kY: ch->op_y(ctx, ch, op.a[0], op.a[1], op.a[2], op.a[3]); break;
            case kH: ch->op_h(ctx, ch); break;
            case kRe: ch->op_re(ctx, ch, op.a[0], op.a[1], op.a[2], op.a[3]); break;
        }
    }
    p->pathCount = 0;
    if (p->pendingClip == kClipNz) ch->op_W(ctx, ch);
    else if (p->pendingClip == kClipEo) ch->op_Wstar(ctx, ch);
    p->pendingClip = kClipNone;
    p->pathDirty = false;
}

void pushRes(fz_context* ctx, pdf_processor* base, pdf_obj* res) {
    auto* p = reinterpret_cast<StageAFilter*>(base);
    p->resCopy = res ? pdf_copy_dict(ctx, res) : pdf_new_dict(ctx, p->doc, 4);
    p->resStack[p->resDepth++] = p->resCopy;
    pdf_obj* orig = pdf_dict_get(ctx, p->resCopy, PDF_NAME(ExtGState));
    pdf_obj* gs = orig ? pdf_copy_dict(ctx, orig) : pdf_new_dict(ctx, p->doc, 16);
    pdf_dict_put_drop(ctx, p->resCopy, PDF_NAME(ExtGState), gs);
    auto uniq = [&](char* out, size_t cap, const char* prefix) {
        for (int i = 0;; ++i) {
            std::snprintf(out, cap, i ? "%s%d" : "%s", prefix, i);
            if (!pdf_dict_gets(ctx, gs, out)) break;
        }
    };
    for (int i = 0; i < 8; ++i) {
        char pref[32];
        std::snprintf(pref, sizeof(pref), "Oe5aGS%d", i);
        uniq(p->nameRestore[i], sizeof(p->nameRestore[i]), pref);
        pdf_dict_puts(ctx, gs, p->nameRestore[i], p->gsRestore[i]);
    }
    pdf_processor_push_resources(ctx, base->chain, p->resCopy);
}

pdf_obj* popRes(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<StageAFilter*>(base);
    pdf_obj* r = pdf_processor_pop_resources(ctx, base->chain);
    if (p->resDepth > 0) {
        pdf_drop_obj(ctx, p->resStack[--p->resDepth]);
        p->resStack[p->resDepth] = nullptr;
    }
    p->resCopy = p->resDepth ? p->resStack[p->resDepth - 1] : nullptr;
    return r;
}

void resetProc(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<StageAFilter*>(base);
    p->state = GState{};
    p->depth = 0;
    p->pathCount = 0;
    p->pendingClip = kClipNone;
    p->pathDirty = false;
    if (base->chain->reset_processor) base->chain->reset_processor(ctx, base->chain);
}

void dropProc(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<StageAFilter*>(base);
    while (p->resDepth > 0) pdf_drop_obj(ctx, p->resStack[--p->resDepth]);
    for (auto& g : p->gsRestore) pdf_drop_obj(ctx, g);
    fz_free(ctx, p->pathOps);
}

void opQ(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<StageAFilter*>(base);
    if (p->pathCount > 0 || p->pendingClip != kClipNone) flushPath(ctx, p);
    p->stack[p->depth++] = p->state;
    base->chain->op_q(ctx, base->chain);
}

void opEndQ(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<StageAFilter*>(base);
    if (p->pathCount > 0 || p->pendingClip != kClipNone) flushPath(ctx, p);
    if (p->depth) p->state = p->stack[--p->depth];
    base->chain->op_Q(ctx, base->chain);
}

void opCm(fz_context* ctx, pdf_processor* base, float a, float b, float c, float d, float e, float f) {
    auto* p = reinterpret_cast<StageAFilter*>(base);
    if (p->pathCount > 0) {
        flushPath(ctx, p);
        p->pathDirty = true;
    }
    base->chain->op_cm(ctx, base->chain, a, b, c, d, e, f);
}

void opKFill(fz_context* ctx, pdf_processor* base, float c, float m, float y, float k) {
    auto* p = reinterpret_cast<StageAFilter*>(base);
    p->state.cmykFill = true;
    p->state.fill[0] = c; p->state.fill[1] = m; p->state.fill[2] = y; p->state.fill[3] = k;
    base->chain->op_k(ctx, base->chain, c, m, y, k);
}

void opKStroke(fz_context* ctx, pdf_processor* base, float c, float m, float y, float k) {
    auto* p = reinterpret_cast<StageAFilter*>(base);
    p->state.cmykStroke = true;
    p->state.stroke[0] = c; p->state.stroke[1] = m; p->state.stroke[2] = y; p->state.stroke[3] = k;
    base->chain->op_K(ctx, base->chain, c, m, y, k);
}

void opGsFillOp(fz_context* ctx, pdf_processor* base, int yes) {
    reinterpret_cast<StageAFilter*>(base)->state.fillOp = yes != 0;
    if (base->chain->op_gs_op) base->chain->op_gs_op(ctx, base->chain, yes);
}

void opGsStrokeOp(fz_context* ctx, pdf_processor* base, int yes) {
    // PDF 1.7 / MuPDF pdf_run_gs_OP: /OP sets both stroke and fill overprint;
    // if /op is also in the same ExtGState, MuPDF invokes op_gs_op immediately after.
    auto* p = reinterpret_cast<StageAFilter*>(base);
    p->state.strokeOp = yes != 0;
    p->state.fillOp = yes != 0;
    if (base->chain->op_gs_OP) base->chain->op_gs_OP(ctx, base->chain, yes);
}

void opGsOpm(fz_context* ctx, pdf_processor* base, int i) {
    reinterpret_cast<StageAFilter*>(base)->state.opm = (i != 0) ? 1 : 0;
    if (base->chain->op_gs_OPM) base->chain->op_gs_OPM(ctx, base->chain, i);
}

void opPathM(fz_context* ctx, pdf_processor* b, float x, float y) { pushPath(ctx, reinterpret_cast<StageAFilter*>(b), kM, x, y); }
void opPathL(fz_context* ctx, pdf_processor* b, float x, float y) { pushPath(ctx, reinterpret_cast<StageAFilter*>(b), kL, x, y); }
void opPathC(fz_context* ctx, pdf_processor* b, float x1, float y1, float x2, float y2, float x3, float y3) { pushPath(ctx, reinterpret_cast<StageAFilter*>(b), kC, x1, y1, x2, y2, x3, y3); }
void opPathV(fz_context* ctx, pdf_processor* b, float x2, float y2, float x3, float y3) { pushPath(ctx, reinterpret_cast<StageAFilter*>(b), kV, x2, y2, x3, y3); }
void opPathY(fz_context* ctx, pdf_processor* b, float x1, float y1, float x3, float y3) { pushPath(ctx, reinterpret_cast<StageAFilter*>(b), kY, x1, y1, x3, y3); }
void opPathH(fz_context* ctx, pdf_processor* b) { pushPath(ctx, reinterpret_cast<StageAFilter*>(b), kH); }
void opPathRe(fz_context* ctx, pdf_processor* b, float x, float y, float w, float h) { pushPath(ctx, reinterpret_cast<StageAFilter*>(b), kRe, x, y, w, h); }
void opPathW(fz_context*, pdf_processor* b) { reinterpret_cast<StageAFilter*>(b)->pendingClip = kClipNz; }
void opPathWstar(fz_context*, pdf_processor* b) { reinterpret_cast<StageAFilter*>(b)->pendingClip = kClipEo; }
void opPathN(fz_context* ctx, pdf_processor* b) {
    flushPath(ctx, reinterpret_cast<StageAFilter*>(b));
    b->chain->op_n(ctx, b->chain);
}

void paintOp(fz_context* ctx, pdf_processor* base, void (*next)(fz_context*, pdf_processor*),
             bool hasFill, bool hasStroke) {
    auto* p = reinterpret_cast<StageAFilter*>(base);
    const StageARule& r = *p->rule;
    const bool allowFill = r.scope == ChannelScope::FillOnly || r.scope == ChannelScope::FillAndStroke;
    const bool allowStroke = r.scope == ChannelScope::StrokeOnly || r.scope == ChannelScope::FillAndStroke;
    const bool fillMatch = hasFill && allowFill && p->state.cmykFill && cmykEq(p->state.fill, r.srcCmyk, r.tol);
    const bool strokeMatch = hasStroke && allowStroke && p->state.cmykStroke && cmykEq(p->state.stroke, r.srcCmyk, r.tol);

    if (!fillMatch && !strokeMatch) {
        flushPath(ctx, p);
        next(ctx, base->chain);
        return;
    }
    if (p->pathDirty) {
        // Mid-path cm: refuse unsafe transformation
        ++(*p->refused);
        flushPath(ctx, p);
        next(ctx, base->chain);
        return;
    }
    // Check shared OPM isolation on combined fill+stroke
    bool targetFillOp = p->state.fillOp;
    bool targetStrokeOp = p->state.strokeOp;
    int targetOpm = p->state.opm;
    if (fillMatch) {
        if (r.fillOp == OpRequest::Enable) targetFillOp = true;
        else if (r.fillOp == OpRequest::Disable) targetFillOp = false;
    }
    if (strokeMatch) {
        if (r.strokeOp == OpRequest::Enable) targetStrokeOp = true;
        else if (r.strokeOp == OpRequest::Disable) targetStrokeOp = false;
    }
    if (r.opm == OpmRequest::Zero) targetOpm = 0;
    else if (r.opm == OpmRequest::One) targetOpm = 1;

    if (targetOpm != p->state.opm) {
        if (hasFill && !fillMatch && p->state.fillOp) {
            ++(*p->refused);
            flushPath(ctx, p);
            next(ctx, base->chain);
            return;
        }
        if (hasStroke && !strokeMatch && p->state.strokeOp) {
            ++(*p->refused);
            flushPath(ctx, p);
            next(ctx, base->chain);
            return;
        }
    }

    const int targetIdx = (targetFillOp ? 4 : 0) | (targetStrokeOp ? 2 : 0) | (targetOpm ? 1 : 0);
    const int restoreIdx = (p->state.fillOp ? 4 : 0) | (p->state.strokeOp ? 2 : 0) | (p->state.opm ? 1 : 0);
    const bool needGs = targetIdx != restoreIdx;
    const bool needFillCol = fillMatch && r.changeColor;
    const bool needStrokeCol = strokeMatch && r.changeColor;

    if (!needGs && !needFillCol && !needStrokeCol) {
        flushPath(ctx, p);
        next(ctx, base->chain);
        return;
    }

    ++(*p->transformed);
    if (p->pendingClip == kClipNone) {
        base->chain->op_q(ctx, base->chain);
        if (needGs) {
            base->chain->op_gs_begin(ctx, base->chain, p->nameRestore[targetIdx], p->gsRestore[targetIdx]);
            base->chain->op_gs_end(ctx, base->chain);
        }
        if (needFillCol) base->chain->op_k(ctx, base->chain, r.dstCmyk[0], r.dstCmyk[1], r.dstCmyk[2], r.dstCmyk[3]);
        if (needStrokeCol) base->chain->op_K(ctx, base->chain, r.dstCmyk[0], r.dstCmyk[1], r.dstCmyk[2], r.dstCmyk[3]);
        flushPath(ctx, p);
        next(ctx, base->chain);
        base->chain->op_Q(ctx, base->chain);
    } else {
        if (needGs) {
            base->chain->op_gs_begin(ctx, base->chain, p->nameRestore[targetIdx], p->gsRestore[targetIdx]);
            base->chain->op_gs_end(ctx, base->chain);
        }
        if (needFillCol) base->chain->op_k(ctx, base->chain, r.dstCmyk[0], r.dstCmyk[1], r.dstCmyk[2], r.dstCmyk[3]);
        if (needStrokeCol) base->chain->op_K(ctx, base->chain, r.dstCmyk[0], r.dstCmyk[1], r.dstCmyk[2], r.dstCmyk[3]);
        flushPath(ctx, p);
        next(ctx, base->chain);
        if (needGs) {
            base->chain->op_gs_begin(ctx, base->chain, p->nameRestore[restoreIdx], p->gsRestore[restoreIdx]);
            base->chain->op_gs_end(ctx, base->chain);
        }
        if (needFillCol) base->chain->op_k(ctx, base->chain, p->state.fill[0], p->state.fill[1], p->state.fill[2], p->state.fill[3]);
        if (needStrokeCol) base->chain->op_K(ctx, base->chain, p->state.stroke[0], p->state.stroke[1], p->state.stroke[2], p->state.stroke[3]);
    }
}

#define PAINT(nm, f, s) void paint_##nm(fz_context* ctx, pdf_processor* pr) { paintOp(ctx, pr, pr->chain->op_##nm, f, s); }
PAINT(S, false, true) PAINT(s, false, true)
PAINT(F, true, false) PAINT(f, true, false) PAINT(fstar, true, false)
PAINT(B, true, true) PAINT(Bstar, true, true) PAINT(b, true, true) PAINT(bstar, true, true)
#undef PAINT

struct FactoryData {
    const StageARule* rule;
    int transformed;
    int refused;
};

pdf_processor* createStageAFilter(fz_context* ctx, pdf_document* doc, pdf_processor* chain,
                                  int, fz_matrix, pdf_filter_options*, void* data) {
    auto* fd = static_cast<FactoryData*>(data);
    auto* p = static_cast<StageAFilter*>(pdf_new_processor(ctx, sizeof(StageAFilter)));
    p->doc = doc;
    p->rule = fd->rule;
    p->transformed = &fd->transformed;
    p->refused = &fd->refused;
    p->super.chain = chain;
    p->super.reset_processor = resetProc;
    p->super.push_resources = pushRes;
    p->super.pop_resources = popRes;
    p->super.drop_processor = dropProc;
    p->super.op_q = opQ; p->super.op_Q = opEndQ; p->super.op_cm = opCm;
    p->super.op_k = opKFill; p->super.op_K = opKStroke;
    p->super.op_gs_op = opGsFillOp; p->super.op_gs_OP = opGsStrokeOp; p->super.op_gs_OPM = opGsOpm;
    p->super.op_m = opPathM; p->super.op_l = opPathL; p->super.op_c = opPathC;
    p->super.op_v = opPathV; p->super.op_y = opPathY; p->super.op_h = opPathH;
    p->super.op_re = opPathRe;
    p->super.op_W = opPathW; p->super.op_Wstar = opPathWstar; p->super.op_n = opPathN;
    p->super.op_S = paint_S; p->super.op_s = paint_s;
    p->super.op_F = paint_F; p->super.op_f = paint_f; p->super.op_fstar = paint_fstar;
    p->super.op_B = paint_B; p->super.op_Bstar = paint_Bstar; p->super.op_b = paint_b; p->super.op_bstar = paint_bstar;
    for (int i = 0; i < 8; ++i) {
        p->gsRestore[i] = pdf_new_dict(ctx, doc, 3);
        pdf_dict_put_bool(ctx, p->gsRestore[i], PDF_NAME(op), (i & 4) ? 1 : 0);
        pdf_dict_put_bool(ctx, p->gsRestore[i], PDF_NAME(OP), (i & 2) ? 1 : 0);
        pdf_dict_put_int(ctx, p->gsRestore[i], PDF_NAME(OPM), (i & 1) ? 1 : 0);
    }
    return &p->super;
}

bool checkResourcesSafe(fz_context* ctx, pdf_obj* res) {
    pdf_obj* xobj = pdf_dict_get(ctx, res, PDF_NAME(XObject));
    for (int i = 0; i < pdf_dict_len(ctx, xobj); ++i) {
        pdf_obj* o = pdf_dict_get_val(ctx, xobj, i);
        if (pdf_name_eq(ctx, pdf_dict_get(ctx, o, PDF_NAME(Subtype)), PDF_NAME(Form)) &&
            !pdf_is_dict(ctx, pdf_dict_get(ctx, o, PDF_NAME(Resources))))
            return false;
    }
    pdf_obj* pat = pdf_dict_get(ctx, res, PDF_NAME(Pattern));
    for (int i = 0; i < pdf_dict_len(ctx, pat); ++i) {
        pdf_obj* o = pdf_dict_get_val(ctx, pat, i);
        if (pdf_dict_get_int(ctx, o, PDF_NAME(PatternType)) == 1 &&
            !pdf_is_dict(ctx, pdf_dict_get(ctx, o, PDF_NAME(Resources))))
            return false;
    }
    pdf_obj* fnt = pdf_dict_get(ctx, res, PDF_NAME(Font));
    for (int i = 0; i < pdf_dict_len(ctx, fnt); ++i) {
        pdf_obj* o = pdf_dict_get_val(ctx, fnt, i);
        if (pdf_name_eq(ctx, pdf_dict_get(ctx, o, PDF_NAME(Subtype)), PDF_NAME(Type3)) &&
            !pdf_is_dict(ctx, pdf_dict_get(ctx, o, PDF_NAME(Resources))))
            return false;
    }
    return true;
}

bool runStageA(const std::string& inPath, const std::string& outPath, const StageARule& rule,
               int* transformedOut, int* refusedOut) {
    fz_context* ctx = pdffix::newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) return false;
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    FactoryData fd{&rule, 0, 0};
    bool ok = false;
    fz_var(doc);
    fz_var(page);
    fz_var(ok);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, inPath.c_str());
        const int n = pdf_count_pages(ctx, doc);
        pdf_filter_options opts{};
        pdf_filter_factory list[2]{};
        list[0].filter = createStageAFilter;
        list[0].options = &fd;
        opts.filters = list;
        opts.recurse = 0;
        for (int i = 0; i < n; ++i) {
            page = pdf_load_page(ctx, doc, i);
            if (!checkResourcesSafe(ctx, pdf_page_resources(ctx, page)))
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "Inheriting Form/Pattern/Type3 resource refused");
            pdf_filter_page_contents(ctx, doc, page, &opts);
            fz_drop_page(ctx, &page->super);
            page = nullptr;
        }
        if (fd.refused > 0)
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Unsafe mid-path cm or shared OPM conflict refused");
        pdf_write_options wopts = pdf_default_write_options;
        wopts.do_garbage = 1;
        pdf_save_document(ctx, doc, outPath.c_str(), &wopts);
        ok = true;
    }
    fz_always(ctx) {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) { ok = false; }
    fz_drop_context(ctx);
    if (transformedOut) *transformedOut = fd.transformed;
    if (refusedOut) *refusedOut = fd.refused;
    return ok;
}

bool platesEqual(const std::string& aPath, const std::string& bPath, int pageIndex) {
    pdffix::PdfSeparationEngine engA, engB;
    std::string err;
    if (!engA.loadDocument(aPath, &err) || !engB.loadDocument(bPath, &err)) {
        std::fprintf(stderr, "platesEqual loadDocument failed: %s\n", err.c_str());
        return false;
    }
    pdffix::PageSeparation sepA, sepB;
    if (!engA.extractPage(pageIndex, 200, &sepA, &err, false, pdffix::RenderUsage::Print) ||
        !engB.extractPage(pageIndex, 200, &sepB, &err, false, pdffix::RenderUsage::Print)) {
        std::fprintf(stderr, "platesEqual extractPage failed: %s\n", err.c_str());
        return false;
    }
    if (sepA.planes.size() != sepB.planes.size()) {
        std::fprintf(stderr, "platesEqual plane count %zu vs %zu\n", sepA.planes.size(), sepB.planes.size());
        return false;
    }
    for (size_t i = 0; i < sepA.planes.size(); ++i) {
        if (sepA.planes[i].name != sepB.planes[i].name ||
            sepA.planes[i].pixels != sepB.planes[i].pixels) {
            size_t diffs = 0;
            for (size_t j = 0; j < std::min(sepA.planes[i].pixels.size(), sepB.planes[i].pixels.size()); ++j)
                if (sepA.planes[i].pixels[j] != sepB.planes[i].pixels[j]) ++diffs;
            std::fprintf(stderr, "platesEqual plane %zu (%s) diffs=%zu\n", i, sepA.planes[i].name.c_str(), diffs);
            return false;
        }
    }
    return true;
}

}  // namespace

int main() {
    TempDir tmp("pdffix_oe5a_stage_a");

    // 1. Fill-only + 2. Stroke-only + 4. Consecutive matching/non-matching + 6. q/Q + 7. /OP without /op + 8. Shared ExtGState
    {
        const std::string stream =
            "1 0 0 0 k 0 0 100 100 re f\n"             // Cyan background
            "0 0 0 1 k 10 10 40 40 re f\n"              // Target black fill (knocks out -> should overprint)
            "q /GSopOnly gs 0 0 0 1 k 60 10 20 20 re f Q\n" // /OP true without /op -> both fill&stroke OP=true in PDF
            "/GSshared gs 0 1 0 0 k 10 60 30 30 re f\n" // Non-matching Magenta using shared /GSshared
            "0 0 0 1 K 4 w 50 50 30 30 re S\n";         // Target black stroke (for stroke test)
        const std::string srcPdf = buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ExtGState << /GSopOnly << /Type /ExtGState /OP true >> /GSshared << /Type /ExtGState /op false /OP false /OPM 0 >> >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(stream.size()) + " >>\nstream\n" + stream + "\nendstream"
        });
        const std::string expFillStream =
            "1 0 0 0 k 0 0 100 100 re f\n"
            "q /GSop1 gs 0 0 0 1 k 10 10 40 40 re f Q\n"
            "q /GSop1 gs 0 0 0 1 k 60 10 20 20 re f Q\n"
            "/GSshared gs 0 1 0 0 k 10 60 30 30 re f\n"
            "0 0 0 1 K 4 w 50 50 30 30 re S\n";
        const std::string expFillPdf = buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ExtGState << /GSopOnly << /Type /ExtGState /OP true >> /GSshared << /Type /ExtGState /op false /OP false /OPM 0 >> /GSop1 << /Type /ExtGState /op true /OP false /OPM 1 >> >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(expFillStream.size()) + " >>\nstream\n" + expFillStream + "\nendstream"
        });
        const std::string in = tmp.file("s1_in.pdf"), out = tmp.file("s1_out.pdf"), exp = tmp.file("s1_exp.pdf");
        writeFile(in, srcPdf);
        writeFile(exp, expFillPdf);

        StageARule rule;
        rule.fillOp = OpRequest::Enable;
        rule.opm = OpmRequest::One;
        rule.scope = ChannelScope::FillOnly;
        int xform = 0, refused = 0;
        CHECK(runStageA(in, out, rule, &xform, &refused));
        std::printf("S1 xform=%d refused=%d\n", xform, refused);
        CHECK(xform == 2 && refused == 0); // 10,10 (op=false,OPM=0) and 60,10 (op=true,OPM=0 -> OPM=1)
        CHECK(platesEqual(out, exp, 0));

        // Verify stroke-only leaves fill untouched and sets stroke OP=true
        StageARule sRule;
        sRule.strokeOp = OpRequest::Enable;
        sRule.scope = ChannelScope::StrokeOnly;
        const std::string outStroke = tmp.file("s1_stroke_out.pdf");
        int sx = 0, sr = 0;
        CHECK(runStageA(in, outStroke, sRule, &sx, &sr));
        CHECK(sx == 1 && sr == 0);
        pdffix::PdfSeparationEngine sc;
        pdffix::PageObjects po;
        std::string err;
        CHECK(sc.loadDocument(outStroke, &err));
        CHECK(sc.scanObjects(0, &po, &err));
        CHECK(po.objects.size() >= 5);
        CHECK(!po.objects[1].fillOverprint);   // fill at 10,10 untouched
        CHECK(po.objects[4].strokeOverprint);  // stroke at 50,50 enabled
    }

    // 3. Combined fill+stroke (B): isolated vs shared-OPM conflict
    {
        const std::string stream =
            "1 0 0 0 k 0 0 100 100 re f\n"
            "/GSstrokeOn gs 0 0 0 1 k 0 1 0 0 K 4 w 20 20 60 60 re B\n";
        const std::string inPdf = buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ExtGState << /GSstrokeOn << /Type /ExtGState /op false /OP true /OPM 0 >> >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(stream.size()) + " >>\nstream\n" + stream + "\nendstream"
        });
        const std::string in = tmp.file("s3_in.pdf");
        writeFile(in, inPdf);

        // Requesting OPM=1 on FillOnly when Stroke has OP=true and OPM=0 MUST refuse!
        StageARule conflict;
        conflict.fillOp = OpRequest::Enable;
        conflict.opm = OpmRequest::One;
        conflict.scope = ChannelScope::FillOnly;
        int xform = 0, refused = 0;
        CHECK(!runStageA(in, tmp.file("s3_bad.pdf"), conflict, &xform, &refused));
        CHECK(refused == 1);

        // Requesting FillOnly OP=Enable with OPM=Preserve (stays 0) IS isolated and succeeds!
        StageARule safe;
        safe.fillOp = OpRequest::Enable;
        safe.opm = OpmRequest::Preserve;
        safe.scope = ChannelScope::FillOnly;
        const std::string outOk = tmp.file("s3_ok.pdf");
        CHECK(runStageA(in, outOk, safe, &xform, &refused));
        CHECK(xform == 1 && refused == 0);
    }

    // 9. Multi-page + 10. Multi-stream + 11. Clipping (W) + combined colour+overprint
    {
        const std::string s1 = "1 0 0 0 k 0 0 100 100 re f\n0 0 0 1 k ";
        const std::string s2 = "10 10 80 80 re W f\n0 1 0 0 k 0 0 100 100 re f\n"; // Magenta must remain clipped to 10..90!
        const std::string expS1 = "1 0 0 0 k 0 0 100 100 re f\n/GSop1 gs 0 0 0 0.8 k 10 10 80 80 re W f /GSres0 gs 0 0 0 1 k\n0 1 0 0 k 0 0 100 100 re f\n";
        const std::string in = tmp.file("s11_in.pdf"), out = tmp.file("s11_out.pdf"), exp = tmp.file("s11_exp.pdf");
        writeFile(in, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << >> /Contents [4 0 R 5 0 R] >>",
            "<< /Length " + std::to_string(s1.size()) + " >>\nstream\n" + s1 + "\nendstream",
            "<< /Length " + std::to_string(s2.size()) + " >>\nstream\n" + s2 + "\nendstream"
        }));
        writeFile(exp, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ExtGState << /GSop1 << /Type /ExtGState /op true /OP false /OPM 1 >> /GSres0 << /Type /ExtGState /op false /OP false /OPM 0 >> >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(expS1.size()) + " >>\nstream\n" + expS1 + "\nendstream"
        }));
        StageARule r;
        r.changeColor = true;
        r.dstCmyk[3] = 0.8f;
        r.fillOp = OpRequest::Enable;
        r.opm = OpmRequest::One;
        int xform = 0, refused = 0;
        CHECK(runStageA(in, out, r, &xform, &refused));
        CHECK(xform == 1 && refused == 0);
        CHECK(platesEqual(out, exp, 0));
    }

    // 12. Mid-path cm -> refused
    {
        const std::string s = "0 0 0 1 k 0 0 m 50 0 l 1 0 0 1 10 0 cm 50 50 l f\n";
        const std::string in = tmp.file("s12_in.pdf");
        writeFile(in, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream"
        }));
        StageARule r;
        r.fillOp = OpRequest::Enable;
        int xform = 0, refused = 0;
        CHECK(!runStageA(in, tmp.file("s12_out.pdf"), r, &xform, &refused));
        CHECK(refused == 1);
    }

    // 13. Inheriting Form (no /Resources) -> refused; Form with own /Resources -> untouched & caller state preserved
    {
        const std::string formBody = "0 0 10 10 re f\n";
        const std::string pageBody = "0 0 0 1 k 20 20 10 10 re f /Fm1 Do\n";
        const std::string inBad = tmp.file("s13_bad.pdf");
        writeFile(inBad, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /XObject << /Fm1 5 0 R >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(pageBody.size()) + " >>\nstream\n" + pageBody + "\nendstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 10 10] /Length " + std::to_string(formBody.size()) + " >>\nstream\n" + formBody + "\nendstream"
        }));
        StageARule r;
        r.fillOp = OpRequest::Enable;
        CHECK(!runStageA(inBad, tmp.file("s13_bad_out.pdf"), r, nullptr, nullptr));

        const std::string inOk = tmp.file("s13_ok.pdf");
        writeFile(inOk, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /XObject << /Fm1 5 0 R >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(pageBody.size()) + " >>\nstream\n" + pageBody + "\nendstream",
            "<< /Type /XObject /Subtype /Form /BBox [0 0 10 10] /Resources << >> /Length " + std::to_string(formBody.size()) + " >>\nstream\n" + formBody + "\nendstream"
        }));
        const std::string outOk = tmp.file("s13_ok_out.pdf");
        int xform = 0, refused = 0;
        CHECK(runStageA(inOk, outOk, r, &xform, &refused));
        CHECK(xform == 1 && refused == 0);
        pdffix::PdfSeparationEngine sc;
        pdffix::PageObjects po;
        std::string err;
        CHECK(sc.loadDocument(outOk, &err));
        CHECK(sc.scanObjects(0, &po, &err));
        CHECK(po.objects.size() == 2);
        CHECK(po.objects[0].fillOverprint);   // page object overprint enabled
        CHECK(!po.objects[1].fillOverprint);  // Form inherited original fillOverprint=false!
    }

    // 14. Inheriting Pattern -> refused
    {
        const std::string patBody = "0 0 5 5 re f\n";
        const std::string pageBody = "/Pattern cs /P1 scn 0 0 20 20 re f\n";
        const std::string inPat = tmp.file("s14_pat.pdf");
        writeFile(inPat, buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /Pattern << /P1 5 0 R >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(pageBody.size()) + " >>\nstream\n" + pageBody + "\nendstream",
            "<< /Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 10 10] /XStep 10 /YStep 10 /Length " + std::to_string(patBody.size()) + " >>\nstream\n" + patBody + "\nendstream"
        }));
        StageARule r;
        r.fillOp = OpRequest::Enable;
        CHECK(!runStageA(inPat, tmp.file("s14_pat_out.pdf"), r, nullptr, nullptr));
    }

    std::printf("OE-5A Stage A feasibility: failures=%d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
