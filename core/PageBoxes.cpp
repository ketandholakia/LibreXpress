#include "PageBoxes.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <chrono>

#include "MupdfContext.h"
#include "PageGeometry.h"
#include "PdfSeparationEngine.h"

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#endif

namespace pdffix {

void bleedFromTrim(const float trim[4], float distancePt, float bleed[4]) {
    bleed[0] = trim[0] - distancePt;
    bleed[1] = trim[1] - distancePt;
    bleed[2] = trim[2] + distancePt;
    bleed[3] = trim[3] + distancePt;
}

bool insetPageBox(const float trim[4], float distancePt, float safe[4]) {
    if (!trim || !safe || !std::isfinite(distancePt) || distancePt < 0.f) return false;
    safe[0] = trim[0] + distancePt;
    safe[1] = trim[1] + distancePt;
    safe[2] = trim[2] - distancePt;
    safe[3] = trim[3] - distancePt;
    return validPageBox(safe);
}

bool validPageBox(const float rect[4]) {
    return rect && std::isfinite(rect[0]) && std::isfinite(rect[1]) &&
           std::isfinite(rect[2]) && std::isfinite(rect[3]) &&
           rect[2] > rect[0] && rect[3] > rect[1];
}

#if PDFFIX_HAVE_MUPDF
namespace {

// Only POD locals in this frame: MuPDF fz_try can longjmp on error.
bool rewrite(const char* input, const char* temp, const BoxChange* changes, size_t count,
             char* error, size_t errorSize) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        std::snprintf(error, errorSize, "Could not create a MuPDF context.");
        return false;
    }
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    pdf_obj* rectangle = nullptr;
    bool ok = false;
    fz_var(doc);
    fz_var(page);
    fz_var(rectangle);
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        doc = pdf_open_document(ctx, input);
        if (pdf_needs_password(ctx, doc))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Password-protected PDF cannot be edited.");
        const int pageCount = pdf_count_pages(ctx, doc);
        for (size_t i = 0; i < count; ++i) {
            const BoxChange* change = &changes[i];
            if (change->pageIndex < 0 || change->pageIndex >= pageCount)
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "Page index out of range.");
            page = pdf_load_page(ctx, doc, change->pageIndex);
            fz_rect mediaBox;
            fz_matrix transform;
            pdf_page_transform(ctx, page, &mediaBox, &transform);
            if (!std::isfinite(mediaBox.x0) || !std::isfinite(mediaBox.y0) ||
                !std::isfinite(mediaBox.x1) || !std::isfinite(mediaBox.y1) ||
                mediaBox.x1 <= mediaBox.x0 || mediaBox.y1 <= mediaBox.y0)
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "Page has invalid MediaBox.");
            const fz_matrix inverse = fz_invert_matrix(transform);
            const fz_rect crop = fz_bound_page_box(ctx, &page->super, FZ_CROP_BOX);
            if (!std::isfinite(crop.x0) || !std::isfinite(crop.y0) ||
                !std::isfinite(crop.x1) || !std::isfinite(crop.y1))
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "Page has non-finite CropBox.");
            const fz_rect viewMedia = fz_bound_page_box(ctx, &page->super, FZ_MEDIA_BOX);
            const float* values[4] = {change->crop, change->trim, change->bleed, change->art};
            pdf_obj* keys[4] = {PDF_NAME(CropBox), PDF_NAME(TrimBox), PDF_NAME(BleedBox), PDF_NAME(ArtBox)};
            const bool flags[4] = {change->setCrop, change->setTrim, change->setBleed, change->setArt};
            for (int k = 0; k < 4; ++k) {
                if (!flags[k]) continue;
                const float* v = values[k];
                const fz_rect view = {crop.x0 + v[0], crop.y0 + v[1],
                                      crop.x0 + v[2], crop.y0 + v[3]};
                if (k == 0) {
                    constexpr float kEps = 0.025f;
                    const float mx0 = viewMedia.x0 < viewMedia.x1 ? viewMedia.x0 : viewMedia.x1;
                    const float mx1 = viewMedia.x0 < viewMedia.x1 ? viewMedia.x1 : viewMedia.x0;
                    const float my0 = viewMedia.y0 < viewMedia.y1 ? viewMedia.y0 : viewMedia.y1;
                    const float my1 = viewMedia.y0 < viewMedia.y1 ? viewMedia.y1 : viewMedia.y0;
                    if (view.x0 < mx0 - kEps || view.y0 < my0 - kEps ||
                        view.x1 > mx1 + kEps || view.y1 > my1 + kEps) {
                        fz_throw(ctx, FZ_ERROR_ARGUMENT,
                                 "CropBox falls outside the page's MediaBox (page %d).",
                                 change->pageIndex + 1);
                    }
                }
                const fz_rect pdfRect = fz_transform_rect(view, inverse);
                rectangle = pdf_new_rect(ctx, doc, pdfRect);
                pdf_dict_put(ctx, page->obj, keys[k], rectangle);
                pdf_drop_obj(ctx, rectangle);
                rectangle = nullptr;
            }
            fz_drop_page(ctx, &page->super);
            page = nullptr;
        }
        pdf_write_options options = pdf_default_write_options;
        pdf_save_document(ctx, doc, temp, &options);
        ok = true;
    }
    fz_always(ctx) {
        if (rectangle) pdf_drop_obj(ctx, rectangle);
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        const char* message = fz_caught_message(ctx);
        std::snprintf(error, errorSize, "%s", message ? message : "Could not write PDF boxes.");
    }
    fz_drop_context(ctx);
    return ok;
}

bool sameBox(const float* expected, const float* actual) {
    for (int i = 0; i < 4; ++i)
        if (std::fabs(expected[i] - actual[i]) > 0.025f) return false;
    return true;
}
}  // namespace
#endif

bool verifyPageBoxes(const std::string& input, const std::string& stagedPath,
                     const std::vector<BoxChange>& changes, std::string* verifyError) {
#if !PDFFIX_HAVE_MUPDF
    (void)input; (void)stagedPath; (void)changes;
    if (verifyError) *verifyError = "Page-box editing requires MuPDF.";
    return false;
#else
    PdfSeparationEngine before, verify;
    std::string issue;
    if (!before.loadDocument(input, &issue)) {
        if (verifyError) *verifyError = issue.empty() ? "Could not reopen original PDF." : issue;
        return false;
    }
    if (!verify.loadDocument(stagedPath, &issue)) {
        if (verifyError) *verifyError = issue.empty() ? "Could not reopen staged PDF." : issue;
        return false;
    }
    if (before.pageCount() != verify.pageCount()) {
        if (verifyError) *verifyError = "Staged PDF page count does not match original.";
        return false;
    }
    for (const auto& change : changes) {
        PageGeometry beforeGeom, geometry;
        if (!before.pageGeometry(change.pageIndex, &beforeGeom, &issue) ||
            !verify.pageGeometry(change.pageIndex, &geometry, &issue)) {
            if (verifyError) *verifyError = issue.empty() ? "Could not inspect edited page geometry." : issue;
            return false;
        }
        bool ok = true;
        if (change.setCrop) {
            const float dx = change.crop[0];
            const float dy = change.crop[1];
            const float expectedCrop[4] = {0.f, 0.f, change.crop[2] - dx, change.crop[3] - dy};
            const float expectedMedia[4] = {
                beforeGeom.media[0] - dx, beforeGeom.media[1] - dy,
                beforeGeom.media[2] - dx, beforeGeom.media[3] - dy
            };
            ok = ok && sameBox(expectedCrop, geometry.crop) && sameBox(expectedMedia, geometry.media);
        }
        const float shiftX = change.setCrop ? change.crop[0] : 0.f;
        const float shiftY = change.setCrop ? change.crop[1] : 0.f;
        auto shiftedMatches = [&](const float expected[4], const float actual[4]) {
            const float shifted[4] = {
                expected[0] - shiftX, expected[1] - shiftY,
                expected[2] - shiftX, expected[3] - shiftY
            };
            return sameBox(shifted, actual);
        };
        ok = ok &&
             (!change.setTrim || (geometry.hasTrim && shiftedMatches(change.trim, geometry.trim))) &&
             (!change.setBleed || (geometry.hasBleed && shiftedMatches(change.bleed, geometry.bleed))) &&
             (!change.setArt || (geometry.hasArt && shiftedMatches(change.art, geometry.art)));
        if (!ok) {
            if (verifyError) *verifyError = "Saved page boxes did not re-read identically.";
            return false;
        }
    }
    // Verify untargeted pages preserve their geometry.
    for (int i = 0; i < before.pageCount(); ++i) {
        bool targeted = false;
        for (const auto& c : changes) {
            if (c.pageIndex == i) { targeted = true; break; }
        }
        if (targeted) continue;
        PageGeometry gb, ga;
        if (!before.pageGeometry(i, &gb, &issue) || !verify.pageGeometry(i, &ga, &issue) ||
            !sameBox(gb.crop, ga.crop) || !sameBox(gb.media, ga.media) ||
            gb.hasTrim != ga.hasTrim || (gb.hasTrim && !sameBox(gb.trim, ga.trim)) ||
            gb.hasBleed != ga.hasBleed || (gb.hasBleed && !sameBox(gb.bleed, ga.bleed)) ||
            gb.hasArt != ga.hasArt || (gb.hasArt && !sameBox(gb.art, ga.art))) {
            if (verifyError) *verifyError = "Untargeted page geometry changed unexpectedly.";
            return false;
        }
    }
    return true;
#endif
}

bool writePageBoxes(const std::string& input, const std::string& output,
                    const std::vector<BoxChange>& changes, std::string* error) {
    return writePageBoxes(input, output, changes, {}, nullptr, nullptr, nullptr, error);
}

bool writePageBoxes(const std::string& input, const std::string& output,
                    const std::vector<BoxChange>& changes,
                    const CancellationToken& cancel,
                    const std::shared_ptr<pexport::IFileOps>& ops,
                    const pexport::FileStat* expectedSource,
                    PdfPublishResult* publishResult,
                    std::string* error) {
    auto fail = [&](PdfPublishStatus status, const std::string& message) {
        if (publishResult) {
            publishResult->status = status;
            publishResult->committed = false;
            publishResult->error = message;
        }
        if (error) *error = message;
        return false;
    };
#if !PDFFIX_HAVE_MUPDF
    (void)input; (void)output; (void)changes; (void)cancel; (void)ops; (void)expectedSource;
    return fail(PdfPublishStatus::Failed, "Page-box editing requires MuPDF.");
#else
    if (publishResult) *publishResult = PdfPublishResult();
    if (input.empty() || output.empty() || changes.empty()) {
        return fail(PdfPublishStatus::InvalidInput, "Input, output and edits are required.");
    }
    for (const auto& change : changes) {
        if (!(change.setCrop || change.setTrim || change.setBleed || change.setArt) ||
            (change.setCrop && !validPageBox(change.crop)) ||
            (change.setTrim && !validPageBox(change.trim)) ||
            (change.setBleed && !validPageBox(change.bleed)) ||
            (change.setArt && !validPageBox(change.art)))
            return fail(PdfPublishStatus::InvalidInput,
                        "Each edited box must have finite coordinates and positive width and height.");
    }

    auto generateFn = [&](const std::string& stagedPath, std::string* genError) -> bool {
        char message[512] = {};
        if (!rewrite(input.c_str(), stagedPath.c_str(),
                     changes.data(), changes.size(), message, sizeof(message))) {
            if (genError) *genError = message[0] ? message : "Could not save the edited boxes.";
            return false;
        }
        return true;
    };

    auto verifyFn = [&](const std::string& stagedPath, std::string* verifyError) -> bool {
        return verifyPageBoxes(input, stagedPath, changes, verifyError);
    };

    return publishVerifiedPdf(input, output, "page-boxes", expectedSource, cancel, ops,
                              generateFn, verifyFn, publishResult, error);
#endif
}

}  // namespace pdffix
