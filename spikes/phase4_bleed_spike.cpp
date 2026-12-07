// Phase 4 feasibility SPIKE only; no production PDF rewrite path.
#include "PageGeometry.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"
#include "PlateRegionCompare.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include <mupdf/pdf.h>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace {
bool writeMirrors(const char* input, const char* output, float bleed, char* error, size_t capacity) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) return false;
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    pdf_obj* formDict = nullptr;
    pdf_obj* form = nullptr;
    pdf_obj* pageResources = nullptr;
    pdf_obj* xobjects = nullptr;
    pdf_obj* contents = nullptr;
    fz_stream* inputStream = nullptr;
    fz_buffer* original = nullptr;
    fz_buffer* drawn = nullptr;
    bool ok = false;
    fz_var(doc); fz_var(page); fz_var(formDict); fz_var(form);
    fz_var(pageResources); fz_var(xobjects); fz_var(contents);
    fz_var(inputStream); fz_var(original); fz_var(drawn);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, input);
        const int count = pdf_count_pages(ctx, doc);
        for (int index = 0; index < count; ++index) {
            page = pdf_load_page(ctx, doc, index);
            if (!pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(TrimBox)))
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "No TrimBox; cannot infer a trim.");
            fz_rect trim = pdf_dict_get_inheritable_rect(ctx, page->obj, PDF_NAME(TrimBox));
            fz_rect media = pdf_dict_get_inheritable_rect(ctx, page->obj, PDF_NAME(MediaBox));
            if (!fz_is_valid_rect(trim))
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "Invalid TrimBox.");
            fz_rect expanded = {trim.x0-bleed, trim.y0-bleed, trim.x1+bleed, trim.y1+bleed};
            media.x0 = fz_min(media.x0, expanded.x0);
            media.y0 = fz_min(media.y0, expanded.y0);
            media.x1 = fz_max(media.x1, expanded.x1);
            media.y1 = fz_max(media.y1, expanded.y1);

            // An inherited resource dictionary is borrowed: copy it for the form
            // and page; never modify an ancestor or shared Form XObject.
            pdf_obj* inherited = pdf_page_resources(ctx, page);
            formDict = pdf_new_dict(ctx, doc, 8);
            pdf_dict_put(ctx, formDict, PDF_NAME(Type), PDF_NAME(XObject));
            pdf_dict_put(ctx, formDict, PDF_NAME(Subtype), PDF_NAME(Form));
            pdf_dict_put_int(ctx, formDict, PDF_NAME(FormType), 1);
            pdf_dict_put_rect(ctx, formDict, PDF_NAME(BBox), media);
            pdf_dict_put_drop(ctx, formDict, PDF_NAME(Resources),
                              inherited ? pdf_copy_dict(ctx, inherited) : pdf_new_dict(ctx, doc, 4));
            inputStream = pdf_open_contents_stream(ctx, doc, pdf_page_contents(ctx, page));
            original = fz_read_all(ctx, inputStream, 1024);
            fz_drop_stream(ctx, inputStream); inputStream = nullptr;
            form = pdf_add_stream(ctx, doc, original, formDict, 0);
            fz_drop_buffer(ctx, original); original = nullptr;
            pdf_drop_obj(ctx, formDict); formDict = nullptr;

            pageResources = inherited ? pdf_copy_dict(ctx, inherited) : pdf_new_dict(ctx, doc, 4);
            pdf_obj* previousXobjects = pdf_dict_get(ctx, pageResources, PDF_NAME(XObject));
            xobjects = previousXobjects ? pdf_copy_dict(ctx, previousXobjects) : pdf_new_dict(ctx, doc, 2);
            pdf_dict_puts(ctx, xobjects, "PdffixBleedSource", form);
            pdf_dict_put(ctx, pageResources, PDF_NAME(XObject), xobjects);
            pdf_drop_obj(ctx, xobjects); xobjects = nullptr;
            pdf_dict_put(ctx, page->obj, PDF_NAME(Resources), pageResources);
            pdf_drop_obj(ctx, pageResources); pageResources = nullptr;
            pdf_drop_obj(ctx, form); form = nullptr;

            drawn = fz_new_buffer(ctx, 2048);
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
                        "q %.5f %.5f %.5f %.5f re W n %.0f 0 0 %.0f %.5f %.5f cm /PdffixBleedSource Do Q\n",
                        x0, y0, x1-x0, y1-y0, sx, sy, tx, ty);
                }
            }
            fz_append_string(ctx, drawn, "q /PdffixBleedSource Do Q\n");
            contents = pdf_add_stream(ctx, doc, drawn, nullptr, 0);
            pdf_dict_put(ctx, page->obj, PDF_NAME(Contents), contents);
            pdf_drop_obj(ctx, contents); contents = nullptr;
            fz_drop_buffer(ctx, drawn); drawn = nullptr;
            pdf_dict_put_rect(ctx, page->obj, PDF_NAME(MediaBox), media);
            pdf_dict_put_rect(ctx, page->obj, PDF_NAME(CropBox), media);
            pdf_dict_put_rect(ctx, page->obj, PDF_NAME(BleedBox), expanded);
            fz_drop_page(ctx, &page->super); page = nullptr;
        }
        pdf_write_options save = pdf_default_write_options;
        pdf_save_document(ctx, doc, output, &save);
        ok = true;
    }
    fz_always(ctx) {
        pdf_drop_obj(ctx, contents);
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
        std::snprintf(error, capacity, "%s", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    return ok;
}

int findings(const pdffix::PageObjects& objects, const pdffix::PageGeometry& geometry,
             const char* code) {
    int count = 0;
    for (const auto& item : pdffix::runPreflight(objects, pdffix::labelFlexoProfile(), &geometry))
        if (item.code == code) ++count;
    return count;
}
void names(const pdffix::PageSeparation& sep) {
    for (const auto& plane : sep.planes)
        std::printf(" %s", plane.name.c_str());
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    if (std::filesystem::exists(argv[2])) {
        std::fprintf(stderr, "Save As requires a new unused output filename.\n");
        return 2;
    }
    char message[512] = {};
    const float bleed = 3.f * 72.f / 25.4f;
    if (!writeMirrors(argv[1], argv[2], bleed, message, sizeof(message))) {
        std::fprintf(stderr, "spike rewrite failed: %s\n", message);
        return 1;
    }
    pdffix::PdfSeparationEngine original, result;
    std::string error;
    if (!original.loadDocument(argv[1], &error) || !result.loadDocument(argv[2], &error)) {
        std::fprintf(stderr, "re-open failed: %s\n", error.c_str());
        return 1;
    }
    for (int page = 0; page < original.pageCount(); ++page) {
        pdffix::PageGeometry oldGeometry, newGeometry;
        pdffix::PageObjects oldObjects, newObjects;
        if (!original.pageGeometry(page, &oldGeometry, &error) ||
            !result.pageGeometry(page, &newGeometry, &error) ||
            !original.scanObjects(page, &oldObjects, &error) ||
            !result.scanObjects(page, &newObjects, &error)) {
            std::fprintf(stderr, "re-check failed: %s\n", error.c_str()); return 1;
        }
        std::printf("page=%d rotate? trim before=[%.3f %.3f %.3f %.3f] after=[%.3f %.3f %.3f %.3f] bleed after=[%.3f %.3f %.3f %.3f] crop after=[%.3f %.3f %.3f %.3f]\n",
            page+1,oldGeometry.trim[0],oldGeometry.trim[1],oldGeometry.trim[2],oldGeometry.trim[3],
            newGeometry.trim[0],newGeometry.trim[1],newGeometry.trim[2],newGeometry.trim[3],
            newGeometry.bleed[0],newGeometry.bleed[1],newGeometry.bleed[2],newGeometry.bleed[3],
            newGeometry.crop[0],newGeometry.crop[1],newGeometry.crop[2],newGeometry.crop[3]);
        std::printf("page=%d preflight bleed-missing before=%d after=%d bleed-box-small before=%d after=%d\n",
            page+1,findings(oldObjects,oldGeometry,"bleed-missing"),
            findings(newObjects,newGeometry,"bleed-missing"),
            findings(oldObjects,oldGeometry,"bleed-box-small"),
            findings(newObjects,newGeometry,"bleed-box-small"));
        // Region rendering has the same scale on both sides despite different CropBoxes.
        constexpr float scale = 2.f;
        pdffix::PageSeparation a, b;
        const auto renderTrim = [&](pdffix::PdfSeparationEngine& engine,
                                     const pdffix::PageGeometry& g,
                                     pdffix::PageSeparation* out) {
            return engine.extractRegion(page, g.trim[0], g.trim[1], g.trim[2], g.trim[3],
                                        scale, out, &error);
        };
        if (!renderTrim(original,oldGeometry,&a) || !renderTrim(result,newGeometry,&b)) {
            std::fprintf(stderr, "region render failed: %s\n", error.c_str()); return 1;
        }
        std::printf("page=%d inside region pixels before=%dx%d after=%dx%d plateNames before:",
                    page+1,a.widthPx,a.heightPx,b.widthPx,b.heightPx);
        names(a);
        std::printf(" after:");
        names(b);
        std::puts("");
        const int w = std::min(a.widthPx,b.widthPx), h=std::min(a.heightPx,b.heightPx);
        const auto compared = pdffix::comparePlateRegions(a,{0,0,w,h},b,{0,0,w,h},0);
        std::printf("page=%d inside-trim comparable=%d worstPlate=%s worstDiffPercent=%.6f note=%s\n",
            page+1,compared.comparable,compared.worstPlane.c_str(),compared.worstDiffPercent,
            compared.note.c_str());
    }
    return 0;
}
