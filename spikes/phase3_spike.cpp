// Temporary Phase 3 feasibility test: operator-level overprint on one K-only text fixture.
#include "PdfSeparationEngine.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "SpotPlateCompare.h"
#include "TextOutline.h"
#include <mupdf/pdf.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>

struct Probe {
    pdf_processor super;
    pdf_obj* resourceCopy;
    pdf_obj* overprint;
    bool black;
    bool inText;
    int* changed;
};
struct SpotProbe { int changed; const char* source; const char* destination; };
static void renameSpot(fz_context* ctx, void* data, pdf_obj** cs, int*, float[FZ_MAX_COLORS]) {
    if (!cs || !*cs || !pdf_is_array(ctx, *cs) ||
        !pdf_name_eq(ctx, pdf_array_get(ctx, *cs, 0), PDF_NAME(Separation))) return;
    const char* name = pdf_array_get_name(ctx, *cs, 1);
    auto* probe = static_cast<SpotProbe*>(data);
    if (!name || std::strcmp(name, probe->source) != 0) return;
    pdf_obj* copy = pdf_copy_array(ctx, *cs);
    pdf_array_put_drop(ctx, copy, 1, pdf_new_name(ctx, probe->destination));
    pdf_drop_obj(ctx, *cs);
    *cs = copy;
    ++probe->changed;
}

static void push(fz_context* ctx, pdf_processor* base, pdf_obj* res) {
    auto* p = reinterpret_cast<Probe*>(base);
    p->resourceCopy = pdf_copy_dict(ctx, res);
    pdf_obj* old = pdf_dict_get(ctx, res, PDF_NAME(ExtGState));
    pdf_obj* gs = old ? pdf_copy_dict(ctx, old) : pdf_new_dict(ctx, pdf_get_bound_document(ctx, res), 2);
    pdf_dict_put_drop(ctx, p->resourceCopy, PDF_NAME(ExtGState), gs);
    pdf_dict_puts(ctx, gs, "PdffixSpikeOP", p->overprint);
    pdf_processor_push_resources(ctx, base->chain, p->resourceCopy);
}
static pdf_obj* pop(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Probe*>(base);
    pdf_obj* result = pdf_processor_pop_resources(ctx, base->chain);
    pdf_drop_obj(ctx, p->resourceCopy);
    p->resourceCopy = nullptr;
    return result;
}
static void drop(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Probe*>(base);
    pdf_drop_obj(ctx, p->resourceCopy);
    pdf_drop_obj(ctx, p->overprint);
}
static void k(fz_context* ctx, pdf_processor* base, float c, float m, float y, float black) {
    auto* p = reinterpret_cast<Probe*>(base);
    p->black = c == 0 && m == 0 && y == 0 && black == 1;
    base->chain->op_k(ctx, base->chain, c, m, y, black);
}
static void bt(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Probe*>(base);
    p->inText = true;
    base->chain->op_q(ctx, base->chain);
    base->chain->op_BT(ctx, base->chain);
}
static void tj(fz_context* ctx, pdf_processor* base, char* text, size_t n) {
    auto* p = reinterpret_cast<Probe*>(base);
    if (p->black && p->inText) {
        base->chain->op_gs_begin(ctx, base->chain, "PdffixSpikeOP", p->overprint);
        base->chain->op_gs_end(ctx, base->chain);
        ++*p->changed;
    }
    base->chain->op_Tj(ctx, base->chain, text, n);
}
static void et(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Probe*>(base);
    base->chain->op_ET(ctx, base->chain);
    base->chain->op_Q(ctx, base->chain);
    p->inText = false;
}
static pdf_processor* factory(fz_context* ctx, pdf_document* doc, pdf_processor* chain,
                              int, fz_matrix, pdf_filter_options*, void* arg) {
    auto* p = static_cast<Probe*>(pdf_new_processor(ctx, sizeof(Probe)));
    p->super.chain = chain;
    p->super.push_resources = push;
    p->super.pop_resources = pop;
    p->super.drop_processor = drop;
    p->super.op_k = k;
    p->super.op_BT = bt;
    p->super.op_Tj = tj;
    p->super.op_ET = et;
    p->overprint = pdf_new_dict(ctx, doc, 2);
    pdf_dict_put_bool(ctx, p->overprint, PDF_NAME(OP), 1);
    pdf_dict_put_bool(ctx, p->overprint, PDF_NAME(op), 1);
    p->changed = static_cast<int*>(arg);
    return &p->super;
}
static bool rewrite(const char* input, const char* output, int* changed, char* err) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    bool ok = false;
    fz_var(doc);
    fz_var(page);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, input);
        page = pdf_load_page(ctx, doc, 0);
        pdf_filter_factory filters[2] = {{factory, changed}, {nullptr, nullptr}};
        pdf_filter_options options = {};
        options.filters = filters;
        options.recurse = 1;
        pdf_filter_page_contents(ctx, doc, page, &options);
        pdf_write_options write = pdf_default_write_options;
        pdf_save_document(ctx, doc, output, &write);
        ok = true;
    }
    fz_always(ctx) {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        std::snprintf(err, 512, "%s", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    return ok;
}
static bool rewriteSpot(const char* input, const char* output, int* changed,
                        const char* destination, char* err) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    SpotProbe probe = {0, "Pantone 185C", destination};
    bool ok = false;
    fz_var(doc);
    fz_var(page);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, input);
        page = pdf_load_page(ctx, doc, 0);
        pdf_color_filter_options color = {};
        color.opaque = &probe;
        color.color_rewrite = renameSpot;
        pdf_filter_factory filters[2] = {{pdf_new_color_filter, &color}, {nullptr, nullptr}};
        pdf_filter_options options = {};
        options.filters = filters;
        options.recurse = 1;
        pdf_filter_page_contents(ctx, doc, page, &options);
        pdf_write_options write = pdf_default_write_options;
        pdf_save_document(ctx, doc, output, &write);
        ok = true;
    }
    fz_always(ctx) {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        std::snprintf(err, 512, "%s", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    *changed = probe.changed;
    return ok;
}
int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) return 2;
    const bool spot = argc == 4 && std::strcmp(argv[3], "spot") == 0;
    const bool rename = argc == 4 && std::strcmp(argv[3], "rename") == 0;
    if (argc == 4 && !spot && !rename) return 2;
    if (std::filesystem::exists(argv[2]) ||
        std::filesystem::weakly_canonical(argv[1]) == std::filesystem::weakly_canonical(argv[2])) {
        std::fprintf(stderr, "Refusing to overwrite a file.\n");
        return 2;
    }
    int changed = 0;
    char error[512] = {};
    std::fprintf(stderr, "stage: rewrite\n");
    const char* target = rename ? "PDFFIX 185" : "PANTONE 185 C";
    if (!((spot || rename) ? rewriteSpot(argv[1], argv[2], &changed, target, error)
               : rewrite(argv[1], argv[2], &changed, error))) {
        std::fprintf(stderr, "rewrite failed: %s\n", error);
        return 1;
    }
    std::printf("callback changes=%d\n", changed);
    std::fprintf(stderr, "stage: load and scan\n");
    pdffix::PdfSeparationEngine before, after;
    std::string err;
    if (!before.loadDocument(argv[1], &err) || !after.loadDocument(argv[2], &err)) {
        std::fprintf(stderr, "re-open failed: %s\n", err.c_str());
        return 1;
    }
    for (auto* engine : {&before, &after}) {
      for (int pageIndex = 0; pageIndex < engine->pageCount(); ++pageIndex) {
        pdffix::PageObjects objects;
        if (!engine->scanObjects(pageIndex, &objects, &err)) {
            std::fprintf(stderr, "scan failed: %s\n", err.c_str());
            return 1;
        }
        for (auto& finding : pdffix::runPreflight(objects, pdffix::labelFlexoProfile()))
            std::printf("%s page=%d: %s objects=%zu\n", engine == &before ? "before" : "after",
                        pageIndex + 1, finding.code.c_str(), finding.objectIds.size());
      }
    }
    for (int pageIndex = 0; pageIndex < before.pageCount(); ++pageIndex) {
    std::fprintf(stderr, "stage: render page %d\n", pageIndex + 1);
    pdffix::PageSeparation a, b;
    const bool beforeRendered = before.extractPage(pageIndex, 800, &a, &err);
    std::fprintf(stderr, "stage: render output page %d\n", pageIndex + 1);
    if (!beforeRendered || !after.extractPage(pageIndex, 800, &b, &err)) {
        std::fprintf(stderr, "render failed: %s\n", err.c_str());
        return 1;
    }
    std::map<std::string, std::string> mapping =
        (spot || rename) ? std::map<std::string, std::string>{{"Pantone 185C", target}}
                         : std::map<std::string, std::string>{};
    auto comparison = (spot || rename) ? pdffix::compareMappedPlates(a, b, mapping, 3)
                                       : pdffix::comparePlates(a, b, 3);
    std::fprintf(stderr, "stage: compare page %d\n", pageIndex + 1);
    int paintedBefore = 0, paintedAfter = 0;
    if (spot || rename) {
        for (const auto& plate : a.planes)
            if (plate.kind == pdffix::kInkSpot)
                paintedBefore += static_cast<int>(std::count_if(plate.pixels.begin(), plate.pixels.end(),
                                                                [](uint8_t v) { return v != 0; }));
        for (const auto& plate : b.planes)
            if (plate.kind == pdffix::kInkSpot)
                paintedAfter += static_cast<int>(std::count_if(plate.pixels.begin(), plate.pixels.end(),
                                                               [](uint8_t v) { return v != 0; }));
        std::printf("page=%d painted spot pixels before=%d after=%d\n",
                    pageIndex + 1, paintedBefore, paintedAfter);
    }
    for (auto& plane : a.planes) std::printf("before plate=%s\n", plane.name.c_str());
    for (auto& plane : b.planes) std::printf("after plate=%s\n", plane.name.c_str());
    std::printf("page=%d plate comparable=%d worstDiffPercent=%g note=%s\n",
                pageIndex + 1, comparison.comparable, comparison.worstDiffPercent, comparison.note.c_str());
    if (!comparison.comparable || comparison.worstDiffPercent != 0 ||
        ((spot || rename) && (!paintedBefore || !paintedAfter))) return 1;
    }
    return 0;
}
