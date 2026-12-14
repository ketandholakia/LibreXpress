// Colour replace: MuPDF colour filter driven by a list of ReplaceRule.
//
// Same memory-safety rules as ObjectScanner.cpp: every MuPDF call that can throw (longjmp) runs
// inside a helper whose frame holds only plain C data, and the colour callback never lets a C++
// exception escape into MuPDF.
//
// The MuPDF wiring at the bottom (pdf_color_filter_options / pdf_new_color_filter /
// pdf_filter_page_contents / pdf_save_document) follows MuPDF's own `mutool recolor`
// implementation. If it fails to compile against your MuPDF version, compare the field and
// function names with include/mupdf/pdf/processor.h, pdf/recolor.h and pdf/document.h.

#include "ColorReplace.h"

#include "MupdfContext.h"
#include "export/ExportOutputTransaction.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#endif

namespace pdffix {
namespace {

#if PDFFIX_HAVE_MUPDF
void countPdfError(void* user, const char*) {
    ++*static_cast<int*>(user);
}
#endif

bool isSpotKind(ColorSpaceKind kind) {
    return kind == ColorSpaceKind::Separation || kind == ColorSpaceKind::DeviceN;
}

bool ruleMatches(const ReplaceRule& rule, const ObjColor& color) {
    if (!color.present) return false;
    if (rule.anySpot) return isSpotKind(color.kind);
    if (!rule.source.present) return false;
    if (rule.anyTint) {
        return color.kind == rule.source.kind && color.colorants == rule.source.colorants;
    }
    return sameColor(rule.source, color, rule.tolerance);
}

std::string pct(float v01) {
    char buf[32];
    const float p = v01 * 100.f;
    if (std::fabs(p - std::round(p)) < 0.05f) {
        std::snprintf(buf, sizeof(buf), "%.0f", p);
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f", p);
    }
    return buf;
}

}  // namespace

const ReplaceRule* firstMatchingRule(const std::vector<ReplaceRule>& rules, const ObjColor& color) {
    for (const ReplaceRule& rule : rules) {
        if (ruleMatches(rule, color)) return &rule;
    }
    return nullptr;
}

std::string describeRule(const ReplaceRule& rule) {
    std::string from;
    if (rule.anySpot) {
        from = "All spot colors";
    } else if (rule.anyTint && !rule.source.colorants.empty()) {
        from = "Spot \"" + rule.source.colorants[0] + "\" (any tint)";
    } else {
        from = describeColor(rule.source);
    }

    if (rule.mode == ReplaceRule::Mode::ConvertToCmyk) {
        return from + "  ->  CMYK (from the spot alternate)";
    }
    return from + "  ->  CMYK " + pct(rule.cmyk[0]) + "/" + pct(rule.cmyk[1]) + "/" +
           pct(rule.cmyk[2]) + "/" + pct(rule.cmyk[3]);
}

#if !PDFFIX_HAVE_MUPDF

bool replaceColorsInFile(const std::string&, const std::string&, const std::vector<ReplaceRule>&,
                         int, ReplaceStats*, std::string* error, const CancellationToken&) {
    if (error) *error = "The LibreXpress native engine was built without libmupdf.";
    return false;
}

#else  // PDFFIX_HAVE_MUPDF

namespace {

struct RewriteCtx {
    const std::vector<ReplaceRule>* rules;
    int replaced;
    int conversionFailures;
    int unreadable;
    bool explicitOnly;
    bool stencil = false;
    int beforePage = 0;
    pdf_filter_options* filterOptions = nullptr;
};

void finishPage(fz_context*, fz_buffer*, void* opaque) {
    auto* rc = static_cast<RewriteCtx*>(opaque);
    rc->filterOptions->no_update = rc->beforePage == rc->replaced;
}

void noteImage(fz_context*, void* opaque, fz_image** image, fz_matrix, pdf_obj*) {
    auto* rc = static_cast<RewriteCtx*>(opaque);
    rc->stencil |= *image && (*image)->imagemask;
}

bool loadColorspace(fz_context* ctx, pdf_obj* obj, fz_colorspace** out) {
    *out = nullptr;
    bool ok = false;
    fz_try(ctx) {
        *out = pdf_load_colorspace(ctx, obj);
        ok = (*out != nullptr);
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        *out = nullptr;
        ok = false;
    }
    return ok;
}

bool convertToCmyk(fz_context* ctx, fz_colorspace* cs, const float* color, float* cmyk) {
    bool ok = false;
    fz_try(ctx) {
        float v[FZ_MAX_COLORS] = {0.f, 0.f, 0.f, 0.f};
        fz_convert_color(ctx, cs, color, fz_device_cmyk(ctx), v, nullptr, fz_default_color_params);
        for (int i = 0; i < 4; ++i) cmyk[i] = v[i] < 0.f ? 0.f : (v[i] > 1.f ? 1.f : v[i]);
        ok = true;
    }
    fz_catch(ctx) { fz_report_error(ctx); }
    return ok;
}

/** Called by MuPDF for every colour setting in the filtered content. */
void colorRewrite(fz_context* ctx, void* opaque, pdf_obj** csObj, int* n,
                  float color[FZ_MAX_COLORS]) {
    RewriteCtx* rc = static_cast<RewriteCtx*>(opaque);
    if (!rc || !csObj || !*csObj) return;
    if (pdf_name_eq(ctx, *csObj, PDF_NAME(Pattern))) return;  // pattern fills are not touched
    if (rc->explicitOnly && (!pdf_name_eq(ctx, *csObj, PDF_NAME(DeviceCMYK)) || *n != 4))
        return;

    fz_colorspace* cs = nullptr;
    if (!loadColorspace(ctx, *csObj, &cs) || !cs) {
        ++rc->unreadable;
        return;
    }

    try {
        ObjColor current;
        if (rc->explicitOnly && std::any_of(color, color + 4, [](float v) {
                return !std::isfinite(v) || v < 0.f || v > 1.f;
            })) {
            ++rc->unreadable;
        } else if (!captureObjColor(ctx, cs, color, &current)) {
            ++rc->unreadable;
        } else if (const ReplaceRule* rule = firstMatchingRule(*rc->rules, current)) {
            float cmyk[4] = {0.f, 0.f, 0.f, 0.f};
            bool ok = false;
            if (rule->mode == ReplaceRule::Mode::SetCmyk) {
                for (int i = 0; i < 4; ++i) cmyk[i] = rule->cmyk[i];
                ok = true;
            } else {
                ok = convertToCmyk(ctx, cs, color, cmyk);
            }

            if (ok) {
                pdf_drop_obj(ctx, *csObj);
                *csObj = pdf_keep_obj(ctx, PDF_NAME(DeviceCMYK));
                *n = 4;
                for (int i = 0; i < 4; ++i) color[i] = cmyk[i];
                ++rc->replaced;
            } else {
                ++rc->conversionFailures;
            }
        }
    } catch (...) {
        ++rc->unreadable;
    }
    fz_drop_colorspace(ctx, cs);
}

// The color processor rebuilds page resource dictionaries and does not copy PDF
// default color-space entries or arbitrary inherited Form resource names.
void checkReplacementResources(fz_context* ctx, pdf_obj* res) {
    pdf_obj* spaces = pdf_dict_get(ctx, res, PDF_NAME(ColorSpace));
    if (pdf_dict_get(ctx, spaces, PDF_NAME(DefaultCMYK)) ||
        pdf_dict_get(ctx, spaces, PDF_NAME(DefaultRGB)) ||
        pdf_dict_get(ctx, spaces, PDF_NAME(DefaultGray)))
        fz_throw(ctx, FZ_ERROR_ARGUMENT, "Replacement cannot preserve this page's Default color-space resources.");

    for (int i = 0; i < pdf_dict_len(ctx, spaces); ++i) {
        pdf_obj* space = pdf_dict_get_val(ctx, spaces, i);
        if (pdf_name_eq(ctx, pdf_array_get(ctx, space, 0), PDF_NAME(ICCBased))) {
            // OE-2 can observe a device fallback when a profile cannot be loaded.
            fz_colorspace* loaded = pdf_load_colorspace(ctx, space);
            const bool fallbackCmyk = fz_colorspace_is_device(ctx, loaded) &&
                                      fz_colorspace_type(ctx, loaded) == FZ_COLORSPACE_CMYK;
            fz_drop_colorspace(ctx, loaded);
            if (fallbackCmyk)
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "An ICCBased CMYK resource falls back to device values; the sampled colour is ambiguous.");
        }
    }

    pdf_obj* objects = pdf_dict_get(ctx, res, PDF_NAME(XObject));
    for (int i = 0; i < pdf_dict_len(ctx, objects); ++i) {
        pdf_obj* object = pdf_dict_get_val(ctx, objects, i);
        if (pdf_name_eq(ctx, pdf_dict_get(ctx, object, PDF_NAME(Subtype)), PDF_NAME(Form)) &&
            !pdf_is_dict(ctx, pdf_dict_get(ctx, object, PDF_NAME(Resources))))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "A Form inherits page resources; safe replacement is unavailable.");
    }
    pdf_obj* states = pdf_dict_get(ctx, res, PDF_NAME(ExtGState));
    for (int i = 0; i < pdf_dict_len(ctx, states); ++i) {
        pdf_obj* state = pdf_dict_get_val(ctx, states, i);
        pdf_obj* group = pdf_dict_getp(ctx, state, "SMask/G");
        if (group && !pdf_is_dict(ctx, pdf_dict_get(ctx, group, PDF_NAME(Resources))))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "A soft mask inherits page resources; safe replacement is unavailable.");
    }
    pdf_obj* patterns = pdf_dict_get(ctx, res, PDF_NAME(Pattern));
    for (int i = 0; i < pdf_dict_len(ctx, patterns); ++i) {
        pdf_obj* pattern = pdf_dict_get_val(ctx, patterns, i);
        if (pdf_dict_get_int(ctx, pattern, PDF_NAME(PatternType)) == 1 &&
            !pdf_is_dict(ctx, pdf_dict_get(ctx, pattern, PDF_NAME(Resources))))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "A tiling pattern inherits page resources; safe replacement is unavailable.");
    }
    pdf_obj* fonts = pdf_dict_get(ctx, res, PDF_NAME(Font));
    for (int i = 0; i < pdf_dict_len(ctx, fonts); ++i) {
        pdf_obj* font = pdf_dict_get_val(ctx, fonts, i);
        if (pdf_name_eq(ctx, pdf_dict_get(ctx, font, PDF_NAME(Subtype)), PDF_NAME(Type3)) &&
            !pdf_is_dict(ctx, pdf_dict_get(ctx, font, PDF_NAME(Resources))))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "A Type 3 font inherits page resources; safe replacement is unavailable.");
    }
}

/** All MuPDF work. POD locals only; the caller owns every C++ object. */
bool runReplace(const char* inPath, const char* outPath, RewriteCtx* rc,
                int* pagesDone, char* err, size_t errCap, const CancellationToken* cancel) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        std::snprintf(err, errCap, "Cannot create the MuPDF context.");
        return false;
    }

    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    int done = 0;
    int reportedErrors = 0;
    if (rc->explicitOnly) fz_set_error_callback(ctx, countPdfError, &reportedErrors);
    bool ok = false;
    fz_var(doc);
    fz_var(page);
    fz_var(done);
    fz_var(reportedErrors);

    fz_try(ctx) {
        doc = pdf_open_document(ctx, inPath);
        if (pdf_needs_password(ctx, doc)) {
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Document is encrypted and requires a password.");
        }
        if (rc->explicitOnly && pdf_was_repaired(ctx, doc))
            fz_throw(ctx, FZ_ERROR_FORMAT, "This PDF required repair; colour replacement is unavailable.");

        const int count = pdf_count_pages(ctx, doc);
        pdf_filter_options options;
        pdf_color_filter_options copts;
        pdf_filter_factory list[2];
        std::memset(&options, 0, sizeof(options));
        std::memset(&copts, 0, sizeof(copts));
        std::memset(list, 0, sizeof(list));

        copts.opaque = rc;
        copts.color_rewrite = colorRewrite;
        if (rc->explicitOnly) copts.image_rewrite = noteImage;

        list[0].filter = pdf_new_color_filter;
        list[0].options = &copts;
        options.filters = list;
        // The legacy conversion operation keeps its existing recursive
        // semantics. The CMYK editor protects shared auxiliary streams.
        options.recurse = !rc->explicitOnly;
        if (rc->explicitOnly) {
            options.complete = finishPage;
            options.opaque = rc;
            rc->filterOptions = &options;
        }

        for (int i = 0; i < count; ++i) {
            if (cancel->isCancellationRequested()) fz_throw(ctx, FZ_ERROR_ABORT, "Colour replacement cancelled.");
            page = pdf_load_page(ctx, doc, i);
            if (rc->explicitOnly) checkReplacementResources(ctx, pdf_page_resources(ctx, page));
            rc->beforePage = rc->replaced;
            rc->stencil = false;
            options.no_update = 0;
            pdf_filter_page_contents(ctx, doc, page, &options);
            if (rc->explicitOnly && rc->stencil && !options.no_update)
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "A stencil image uses the current paint colour; safe replacement is unavailable.");
            if (rc->explicitOnly && (reportedErrors || rc->unreadable))
                fz_throw(ctx, FZ_ERROR_FORMAT, "Could not safely interpret the colour settings on page %d.", i + 1);
            fz_drop_page(ctx, &page->super);
            page = nullptr;
            ++done;
        }

        if (cancel->isCancellationRequested()) fz_throw(ctx, FZ_ERROR_ABORT, "Colour replacement cancelled.");
        pdf_write_options wopts = pdf_default_write_options;
        wopts.do_garbage = 1;
        pdf_save_document(ctx, doc, outPath, &wopts);
        ok = true;
    }
    fz_always(ctx) {
        rc->filterOptions = nullptr;
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        const char* message = fz_convert_error(ctx, nullptr);
        std::snprintf(err, errCap, "%s", message ? message : "Color replace failed.");
        ok = false;
    }

    *pagesDone = done;
    fz_drop_context(ctx);
    return ok;
}

}  // namespace

bool replaceColorsInFile(const std::string& inPath, const std::string& outPath,
                         const std::vector<ReplaceRule>& rules, int pageIndex, ReplaceStats* stats,
                         std::string* error, const CancellationToken& cancel) {
    if (inPath.empty() || outPath.empty()) {
        if (error) *error = "Missing file path.";
        return false;
    }
    if (inPath == outPath) {
        if (error) *error = "The output file must differ from the input file.";
        return false;
    }
    if (pageIndex >= 0) {
        if (error) *error = "Current-page replacement is unavailable: shared PDF resources can affect other pages.";
        return false;
    }
    std::error_code pathError;
    const auto existing = std::filesystem::symlink_status(std::filesystem::u8path(outPath), pathError);
    if (existing.type() != std::filesystem::file_type::not_found) {
        if (error) *error = "Choose an unused staging path.";
        return false;
    }
    if (rules.empty()) {
        if (error) *error = "No replacement rules.";
        return false;
    }

    RewriteCtx rc;
    rc.rules = &rules;
    rc.replaced = 0;
    rc.conversionFailures = 0;
    rc.unreadable = 0;
    rc.explicitOnly = rules.front().deviceCmykOnly;
    for (const auto& rule : rules) {
        if (rule.deviceCmykOnly != rc.explicitOnly) {
            if (error) *error = "Preview and save CMYK matching and legacy colour conversion in separate passes.";
            return false;
        }
        if (!rc.explicitOnly) continue;
        const auto invalid = [](float v) { return !std::isfinite(v) || v < 0.f || v > 1.f; };
        if (rule.mode != ReplaceRule::Mode::SetCmyk || rule.anyTint || rule.anySpot ||
            !rule.source.present || rule.source.kind != ColorSpaceKind::Cmyk ||
            !rule.source.colorants.empty() || rule.source.comps.size() != 4 ||
            std::any_of(rule.source.comps.begin(), rule.source.comps.end(), invalid) ||
            std::any_of(rule.cmyk, rule.cmyk + 4, invalid) || invalid(rule.tolerance)) {
            if (error) *error = "Invalid DeviceCMYK replacement rule.";
            return false;
        }
    }

    int pagesDone = 0;
    char err[512] = {0};

    // No fz_try in this frame: runReplace() contains it.
    const bool ok = runReplace(inPath.c_str(), outPath.c_str(), &rc, &pagesDone, err,
                               sizeof(err), &cancel);
    if (!ok) {
        if (error) *error = err[0] ? err : "Color replace failed.";
        return false;
    }

    if (stats) {
        stats->pagesProcessed = pagesDone;
        stats->colorsReplaced = rc.replaced;
        stats->conversionFailures = rc.conversionFailures;
        stats->unreadableColors = rc.unreadable;
    }
    if (error) error->clear();
    return true;
}

#endif  // PDFFIX_HAVE_MUPDF

bool replacementSourceMatches(pexport::IFileOps& ops, const std::string& path,
                              const pexport::FileStat& expected) {
    pexport::FileStat current;
    return ops.stat(path, &current).ok && !current.isDirectory && current.sameFile(expected) &&
           current.mtime100ns == expected.mtime100ns;
}

#if PDFFIX_HAVE_MUPDF
namespace {
bool verifyReplacement(const char* input, const char* staged, int pages,
                       const CancellationToken* cancel, char* error, size_t errorCapacity) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) return false;
    pdf_document* before = nullptr;
    pdf_document* after = nullptr;
    pdf_page* sourcePage = nullptr;
    pdf_page* outputPage = nullptr;
    fz_device* device = nullptr;
    int errors = 0;
    fz_set_error_callback(ctx, countPdfError, &errors);
    bool ok = false;
    fz_var(before);
    fz_var(after);
    fz_var(sourcePage);
    fz_var(outputPage);
    fz_var(device);
    fz_var(errors);
    fz_try(ctx) {
        before = pdf_open_document(ctx, input);
        after = pdf_open_document(ctx, staged);
        if (pdf_count_pages(ctx, before) != pages || pdf_count_pages(ctx, after) != pages ||
            pdf_was_repaired(ctx, after)) fz_throw(ctx, FZ_ERROR_FORMAT, "Unexpected output page structure.");
        for (int i = 0; i < pages; ++i) {
            if (cancel->isCancellationRequested()) fz_throw(ctx, FZ_ERROR_ABORT, "Cancelled.");
            sourcePage = pdf_load_page(ctx, before, i);
            outputPage = pdf_load_page(ctx, after, i);
            const fz_box_type boxes[] = {FZ_MEDIA_BOX, FZ_CROP_BOX, FZ_BLEED_BOX, FZ_TRIM_BOX, FZ_ART_BOX};
            for (auto box : boxes) {
                const auto a = pdf_bound_page(ctx, sourcePage, box);
                const auto b = pdf_bound_page(ctx, outputPage, box);
                if (a.x0 != b.x0 || a.y0 != b.y0 || a.x1 != b.x1 || a.y1 != b.y1)
                    fz_throw(ctx, FZ_ERROR_FORMAT, "Output page geometry differs.");
            }
            fz_rect bounds;
            fz_cookie cookie{};
            device = fz_new_bbox_device(ctx, &bounds);
            pdf_run_page(ctx, outputPage, device, fz_identity, &cookie);
            fz_close_device(ctx, device);
            if (cookie.errors || cookie.incomplete || errors)
                fz_throw(ctx, FZ_ERROR_FORMAT, "Could not interpret the verified output page.");
            fz_drop_device(ctx, device);
            device = nullptr;
            fz_drop_page(ctx, &sourcePage->super);
            sourcePage = nullptr;
            fz_drop_page(ctx, &outputPage->super);
            outputPage = nullptr;
        }
        ok = true;
    }
    fz_always(ctx) {
        fz_drop_device(ctx, device);
        if (sourcePage) fz_drop_page(ctx, &sourcePage->super);
        if (outputPage) fz_drop_page(ctx, &outputPage->super);
        if (before) fz_drop_document(ctx, &before->super);
        if (after) fz_drop_document(ctx, &after->super);
    }
    fz_catch(ctx) {
        std::snprintf(error, errorCapacity, "%s", fz_convert_error(ctx, nullptr));
        ok = false;
    }
    fz_drop_context(ctx);
    return ok;
}
}  // namespace
#endif

bool saveVerifiedReplacement(const std::string& input, const std::string& output,
                             const pexport::FileStat& expectedSource, int expectedPages,
                             const std::vector<ReplaceRule>& rules,
                             const CancellationToken& cancel,
                             const std::shared_ptr<pexport::IFileOps>& ops,
                             ReplaceStats* stats, std::string* error) {
    const auto fail = [error](const std::string& reason) {
        if (error) *error = reason;
        return false;
    };
#if PDFFIX_HAVE_MUPDF
    using namespace pexport;
    const auto destination = std::filesystem::u8path(output);
    FileStat existing;
    if (const auto status = ops->stat(output, &existing); status.ok || status.code != kErrFileNotFound)
        return fail("Choose a new, unused output path.");
    if (cancel.isCancellationRequested()) return fail("Replacement save cancelled.");
    if (!replacementSourceMatches(*ops, input, expectedSource)) return fail("The source PDF has changed. Reopen it first.");

    TxError txError;
    auto tx = OutputTransaction::begin(ops, {destination.parent_path().u8string(), input, "replacement"}, &txError);
    if (!tx) return fail(txError.message);
    const auto abort = [&](const std::string& reason) {
        tx->abort();
        const auto& leftovers = tx->tempLeftovers();
        return fail(leftovers.empty() ? reason : reason + "\nCould not remove: " + leftovers.front());
    };
    const auto name = destination.filename().u8string();
    std::string staged, problem;
    ReplaceStats actual;
    if (!tx->stage(name, &staged, &txError)) return abort(txError.message);
    if (!replaceColorsInFile(input, staged, rules, -1, &actual, &problem, cancel)) return abort(problem);
    if (cancel.isCancellationRequested()) return abort("Replacement save cancelled.");
    char verificationError[512] = {};
    if (!verifyReplacement(input.c_str(), staged.c_str(), expectedPages, &cancel,
                           verificationError, sizeof(verificationError)))
        return abort(cancel.isCancellationRequested() ? "Replacement save cancelled." :
                     std::string("The staged PDF did not pass reopening, page geometry and content verification. ") +
                         verificationError);
    if (!replacementSourceMatches(*ops, input, expectedSource))
        return abort("The source PDF changed during replacement. Reopen it first.");
    if (!tx->markWritten(name, 0, &txError)) return abort(txError.message);
    auto published = tx->commit(cancel);
    if (!published.committed()) return abort(published.error.message);
    if (stats) *stats = actual;
    if (error) *error = tx->tempLeftovers().empty() ? std::string{} :
        "Could not remove: " + tx->tempLeftovers().front();
    return true;
#else
    return fail("The LibreXpress native engine was built without libmupdf.");
#endif
}

}  // namespace pdffix
