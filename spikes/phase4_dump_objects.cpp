// Phase 4 evidence tool: dump the object scan and bleed findings of one page.
// Usage: phase4_dump_objects <pdf> <1-based page number>
#include "ObjectModel.h"
#include "PageGeometry.h"
#include "PdfSeparationEngine.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include <mupdf/pdf.h>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
const char* kindName(pdffix::ObjKind kind) {
    switch (kind) {
        case pdffix::ObjKind::Path: return "Path";
        case pdffix::ObjKind::Text: return "Text";
        case pdffix::ObjKind::Image: return "Image";
        case pdffix::ObjKind::ImageMask: return "ImageMask";
        case pdffix::ObjKind::Shading: return "Shading";
    }
    return "?";
}
std::string paintName(const pdffix::ObjColor& color) {
    if (!color.present) return "-";
    std::string text = color.csName;
    for (const std::string& c : color.colorants) text += ":" + c;
    text += "[";
    for (size_t i = 0; i < color.comps.size(); ++i) {
        char piece[16];
        std::snprintf(piece, sizeof(piece), "%.2f", color.comps[i]);
        text += (i ? "," : "") + std::string(piece);
    }
    text += "]";
    return text;
}
} // namespace

// Raw (unrotated, unshifted) page-dict boxes straight from the PDF objects.
static void printRawBoxes(const char* path, int page1) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    pdf_document* doc = nullptr;
    fz_var(doc);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path);
        pdf_page* page = pdf_load_page(ctx, doc, page1 - 1);
        pdf_obj* obj = page->obj;
        std::printf("rotate=%d ", pdf_dict_get_int(ctx, obj, PDF_NAME(Rotate)));
        fz_rect media = pdf_dict_get_inheritable_rect(ctx, obj, PDF_NAME(MediaBox));
        fz_rect crop = pdf_dict_get_inheritable_rect(ctx, obj, PDF_NAME(CropBox));
        fz_rect trim = pdf_dict_get_inheritable_rect(ctx, obj, PDF_NAME(TrimBox));
        fz_rect bleed = pdf_dict_get_inheritable_rect(ctx, obj, PDF_NAME(BleedBox));
        std::printf("raw MediaBox=[%.3f %.3f %.3f %.3f] CropBox=[%.3f %.3f %.3f %.3f] "
                    "TrimBox=[%.3f %.3f %.3f %.3f] BleedBox=[%.3f %.3f %.3f %.3f]\n",
            media.x0, media.y0, media.x1, media.y1,
            crop.x0, crop.y0, crop.x1, crop.y1,
            trim.x0, trim.y0, trim.x1, trim.y1,
            bleed.x0, bleed.y0, bleed.x1, bleed.y1);
        fz_drop_page(ctx, &page->super);
    }
    fz_always(ctx) {
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        std::printf("raw boxes unavailable: %s\n", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    const int page1 = std::atoi(argv[2]);
    pdffix::PdfSeparationEngine engine;
    std::string error;
    if (!engine.loadDocument(argv[1], &error)) {
        std::fprintf(stderr, "load failed: %s\n", error.c_str());
        return 1;
    }
    printRawBoxes(argv[1], page1);
    if (page1 < 1 || page1 > engine.pageCount()) {
        std::fprintf(stderr, "page %d out of range 1..%d\n", page1, engine.pageCount());
        return 2;
    }
    const int page = page1 - 1;
    pdffix::PageGeometry geometry;
    pdffix::PageObjects objects;
    if (!engine.pageGeometry(page, &geometry, &error) ||
        !engine.scanObjects(page, &objects, &error)) {
        std::fprintf(stderr, "scan failed: %s\n", error.c_str());
        return 1;
    }
    std::printf("pdf=%s page=%d truncated=%d\n", argv[1], page1, objects.truncated ? 1 : 0);
    std::printf("geometry: available=%d crop=[%.3f %.3f %.3f %.3f] trim=[%.3f %.3f %.3f %.3f] "
                "bleed=[%.3f %.3f %.3f %.3f] media=[%.3f %.3f %.3f %.3f] hasTrim=%d hasBleed=%d\n",
        geometry.available ? 1 : 0,
        geometry.crop[0], geometry.crop[1], geometry.crop[2], geometry.crop[3],
        geometry.trim[0], geometry.trim[1], geometry.trim[2], geometry.trim[3],
        geometry.bleed[0], geometry.bleed[1], geometry.bleed[2], geometry.bleed[3],
        geometry.media[0], geometry.media[1], geometry.media[2], geometry.media[3],
        geometry.hasTrim ? 1 : 0, geometry.hasBleed ? 1 : 0);
    std::printf("spots:");
    for (const std::string& name : geometry.spotNames) std::printf(" %s", name.c_str());
    std::printf("\n");
    for (const pdffix::PageObject& o : objects.objects) {
        std::printf("obj id=%d kind=%s bounds=[%.3f %.3f %.3f %.3f] op=%d alpha=%.2f "
                    "fill=%s stroke=%s\n",
            o.id, kindName(o.kind), o.x0, o.y0, o.x1, o.y1, o.overprint ? 1 : 0, o.alpha,
            paintName(o.fill).c_str(), paintName(o.stroke).c_str());
    }
    for (const pdffix::PreflightFinding& f :
         pdffix::runPreflight(objects, pdffix::labelFlexoProfile(), &geometry)) {
        if (f.code != "bleed-missing" && f.code != "bleed-box-small") continue;
        std::printf("finding %s ids=[", f.code.c_str());
        for (size_t i = 0; i < f.objectIds.size(); ++i)
            std::printf("%s%d", i ? "," : "", f.objectIds[i]);
        std::printf("] msg=%s\n", f.message.c_str());
    }
    return 0;
}
