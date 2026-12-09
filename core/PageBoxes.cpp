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
            const fz_matrix inverse = fz_invert_matrix(transform);
            const fz_rect crop = fz_bound_page_box(ctx, &page->super, FZ_CROP_BOX);
            const float* values[3] = {change->trim, change->bleed, change->art};
            pdf_obj* keys[3] = {PDF_NAME(TrimBox), PDF_NAME(BleedBox), PDF_NAME(ArtBox)};
            const bool flags[3] = {change->setTrim, change->setBleed, change->setArt};
            for (int k = 0; k < 3; ++k) {
                if (!flags[k]) continue;
                const float* v = values[k];
                const fz_rect view = {crop.x0 + v[0], crop.y0 + v[1],
                                      crop.x0 + v[2], crop.y0 + v[3]};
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

bool writePageBoxes(const std::string& input, const std::string& output,
                    const std::vector<BoxChange>& changes, std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
#if !PDFFIX_HAVE_MUPDF
    (void)input; (void)output; (void)changes;
    return fail("Page-box editing requires MuPDF.");
#else
    namespace fs = std::filesystem;
    if (input.empty() || output.empty() || changes.empty()) return fail("Input, output and edits are required.");
    std::error_code ec;
    if (!fs::exists(fs::u8path(input), ec)) return fail("Input file does not exist.");
    if (fs::exists(fs::u8path(output), ec)) return fail("The output file already exists; choose a new filename.");
    for (const auto& change : changes) {
        if (!(change.setTrim || change.setBleed || change.setArt) ||
            (change.setTrim && !validPageBox(change.trim)) ||
            (change.setBleed && !validPageBox(change.bleed)) ||
            (change.setArt && !validPageBox(change.art)))
            return fail("Each edited box must have finite coordinates and positive width and height.");
    }
    const fs::path temp = fs::u8path(output + ".pdffix-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp");
    char message[512] = {};
    const bool written = rewrite(input.c_str(), temp.u8string().c_str(),
                                  changes.data(), changes.size(), message, sizeof(message));
    if (!written) {
        fs::remove(temp, ec);
        return fail(message[0] ? message : "Could not save the edited boxes.");
    }
    std::string issue;
    bool valid = false;
    {
        PdfSeparationEngine verify;
        valid = verify.loadDocument(temp.u8string(), &issue);
        for (const auto& change : changes) {
            if (!valid) break;
            PageGeometry geometry;
            valid = verify.pageGeometry(change.pageIndex, &geometry, &issue);
            if (valid) valid = (!change.setTrim || (geometry.hasTrim && sameBox(change.trim, geometry.trim))) &&
                               (!change.setBleed || (geometry.hasBleed && sameBox(change.bleed, geometry.bleed))) &&
                               (!change.setArt || (geometry.hasArt && sameBox(change.art, geometry.art)));
            if (!valid && issue.empty()) issue = "Saved page boxes did not re-read identically.";
        }
    }
    if (!valid) {
        fs::remove(temp, ec);
        return fail(issue);
    }
    if (fs::exists(fs::u8path(output), ec)) {
        fs::remove(temp, ec);
        return fail("The output file already exists; choose a new filename.");
    }
    fs::rename(temp, fs::u8path(output), ec);
    if (ec) {
        fs::remove(temp, ec);
        return fail("Could not publish the verified PDF.");
    }
    if (error) error->clear();
    return true;
#endif
}

}  // namespace pdffix
