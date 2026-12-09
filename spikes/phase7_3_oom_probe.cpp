// Phase 7.3 MuPDF 1.28.7 form-resource-push hang probe (standalone; NO LibreXpress engine, NO adapter).
//
// Question: can pdf_run_xobject leave pr->gbot raised after an exception thrown by pdf_processor_push_resources
// (which pdf_process_contents calls OUTSIDE its fz_try), so that pdf_close_run_processor spins forever in
// "while (pr->gtop) pdf_grestore()" (pdf_grestore returns early when gtop <= gbot)?
//
// The only code that can throw from the run processor's push_resources path in the stock library is the
// fz_malloc_struct() in pdf_processor_push_resources. This probe renders one page through a plain MuPDF context
// whose allocator fails the Nth allocation after the page has been loaded; the driver (phase7_3_oom_sweep.py) runs
// one child process per N with a timeout, so a hang is a timed-out child, never a hung test run.
//
// usage: phase7_3_oom_probe <pdf> <page> <fail-at-N | count>
//   count      render once, print how many allocations the render makes
//   fail-at-N  fail allocation number N (1-based) of the render; exit 0 = finished (error caught or not reached)
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
}

namespace {
long g_count = 0, g_failAt = -1;
bool g_armed = false;

void* mallocFn(void*, size_t n) {
    if (g_armed && ++g_count == g_failAt) return nullptr;
    return std::malloc(n);
}
void* reallocFn(void*, void* p, size_t n) {
    if (g_armed && ++g_count == g_failAt) return nullptr;
    return std::realloc(p, n);
}
void freeFn(void*, void* p) { std::free(p); }
}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    const int pageNo = std::atoi(argv[2]);
    const bool count = std::strcmp(argv[3], "count") == 0;
    g_failAt = count ? -1 : std::atol(argv[3]);

    fz_alloc_context alloc = {nullptr, mallocFn, reallocFn, freeFn};
    fz_context* ctx = fz_new_context(&alloc, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) return 3;
    fz_document* doc = nullptr;
    fz_page* page = nullptr;
    fz_pixmap* pix = nullptr;
    fz_device* dev = nullptr;
    int rc = 0;
    fz_var(doc);
    fz_var(page);
    fz_var(pix);
    fz_var(dev);
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        fz_disable_icc(ctx);
        doc = fz_open_document(ctx, argv[1]);
        page = fz_load_page(ctx, doc, pageNo);
        pix = fz_new_pixmap(ctx, fz_device_rgb(ctx), 64, 64, nullptr, 0);
        fz_clear_pixmap_with_value(ctx, pix, 255);
        dev = fz_new_draw_device(ctx, fz_scale(0.3f, 0.3f), pix);
        g_armed = true;  // everything from here on may fail
        fz_run_page(ctx, page, dev, fz_identity, nullptr);
        fz_close_device(ctx, dev);
    }
    fz_always(ctx) {
        g_armed = false;
        fz_drop_device(ctx, dev);
        fz_drop_pixmap(ctx, pix);
        fz_drop_page(ctx, page);
        fz_drop_document(ctx, doc);
    }
    fz_catch(ctx) { rc = 1; }
    if (count) std::printf("%ld\n", g_count);
    fz_drop_context(ctx);
    return rc;
}
