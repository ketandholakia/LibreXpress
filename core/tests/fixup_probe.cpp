// Temporary command-line probe used while validating Fixups. Not part of the shipped app.
#include "Fixups.h"
#include "ObjectModel.h"
#include "MupdfContext.h"
#include "PdfSeparationEngine.h"
#include "Preflight.h"
#include "SpotPlateCompare.h"
#include <cstdio>
#include <string>
#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
static bool resave(const char* input, const char* output) {
    fz_context* ctx = pdffix::newMupdfContext(FZ_STORE_DEFAULT);
    pdf_document* doc = nullptr;
    bool ok = false;
    fz_var(doc);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, input);
        pdf_write_options save = pdf_default_write_options;
        save.do_garbage = 1;
        pdf_save_document(ctx, doc, output, &save);
        ok = true;
    }
    fz_always(ctx) { if (doc) fz_drop_document(ctx, &doc->super); }
    fz_catch(ctx) { std::fprintf(stderr, "resave: %s\n", fz_caught_message(ctx)); }
    fz_drop_context(ctx);
    return ok;
}
#endif
static bool scan(const char* input) {
    pdffix::PdfSeparationEngine engine;
    std::string error;
    if (!engine.loadDocument(input, &error)) {
        std::fprintf(stderr, "load failed: %s\n", error.c_str());
        return false;
    }
    for (int page = 0; page < engine.pageCount(); ++page) {
        pdffix::PageObjects objects;
        if (!engine.scanObjects(page, &objects, &error)) {
            std::fprintf(stderr, "scan failed: %s\n", error.c_str());
            return false;
        }
        std::printf("== page %d (%zu objects, truncated=%d)\n", page + 1, objects.objects.size(),
                    objects.truncated);
        for (const auto& object : objects.objects) {
            std::printf("  id=%d %s\n", object.id, pdffix::describeObject(object).c_str());
            std::printf("      fill=%s stroke=%s op=%d width=%.3f size=%.2f\n",
                        pdffix::describeColor(object.fill).c_str(),
                        pdffix::describeColor(object.stroke).c_str(),
                        object.overprint ? 1 : 0, object.strokeWidthPt, object.fontSizePt);
        }
        for (const auto& finding : pdffix::runPreflight(objects, pdffix::labelFlexoProfile()))
            std::printf("  finding %s (%zu): %s\n", finding.code.c_str(),
                        finding.objectIds.size(), finding.message.c_str());
    }
    return true;
}
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string mode = argc > 3 ? argv[3] : "scan";
    if (mode == "scan") return scan(argv[1]) ? 0 : 1;
#if PDFFIX_HAVE_MUPDF
    if (mode == "save") {
        if (!resave(argv[1], argv[2])) return 1;
        pdffix::PdfSeparationEngine before, after;
        std::string err;
        if (!before.loadDocument(argv[1], &err) || !after.loadDocument(argv[2], &err)) return 1;
        for (int page = 0; page < before.pageCount(); ++page) {
            pdffix::PageSeparation a, b;
            if (!before.extractPage(page, 1200, &a, &err) ||
                !after.extractPage(page, 1200, &b, &err)) return 1;
            const auto cmp = pdffix::comparePlates(a, b, 0);
            std::printf("page %d comparable=%d worst=%s %.6f%% note=%s\n", page + 1,
                        cmp.comparable, cmp.worstPlane.c_str(), cmp.worstDiffPercent,
                        cmp.note.c_str());
        }
        return 0;
    }
#endif
    if (argc < 4) return 2;
    pdffix::PreflightProfile profile = pdffix::labelFlexoProfile();
    pdffix::FixupSelection choice;
    if (mode == "hairline") choice.hairlines = true;
    else if (mode == "black") choice.blackText = true;
    else if (mode == "dieline") choice.dielines = true;
    else if (mode == "merge" || mode == "rename") {
        choice.spotMapping = true;
        choice.spotNames["Pantone 185C"] = mode == "merge" ? "PANTONE 185 C" : "PDFFIX 185";
    } else return 2;
    if (mode == "hairline") profile.limits.minLineWidthPt = 1.5f;
    pdffix::FixupReport preview, result;
    std::string error;
    if (!pdffix::previewFixups(argv[1], profile, choice, &preview, &error)) {
        std::fprintf(stderr, "preview failed: %s\n", error.c_str()); return 1;
    }
    std::printf("%s", pdffix::formatFixupReport(preview).c_str());
    std::fflush(stdout);
    if (!pdffix::applyFixups(argv[1], argv[2], profile, choice, &result, &error)) {
        std::fprintf(stderr, "apply failed: %s\n", error.c_str()); return 1;
    }
    std::printf("%s", pdffix::formatFixupReport(result).c_str());
    return 0;
}
