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

#include <cmath>
#include <cstdio>
#include <cstring>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#endif

namespace pdffix {
namespace {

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
                         int, ReplaceStats*, std::string* error) {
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
};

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

    fz_colorspace* cs = nullptr;
    if (!loadColorspace(ctx, *csObj, &cs) || !cs) {
        ++rc->unreadable;
        return;
    }

    try {
        ObjColor current;
        if (!captureObjColor(ctx, cs, color, &current)) {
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
                *csObj = PDF_NAME(DeviceCMYK);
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

/** All MuPDF work. POD locals only; the caller owns every C++ object. */
bool runReplace(const char* inPath, const char* outPath, RewriteCtx* rc, int pageIndex,
                int* pagesDone, char* err, size_t errCap) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        std::snprintf(err, errCap, "Cannot create the MuPDF context.");
        return false;
    }

    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    int done = 0;
    bool ok = false;
    fz_var(doc);
    fz_var(page);
    fz_var(done);

    fz_try(ctx) {
        doc = pdf_open_document(ctx, inPath);
        if (pdf_needs_password(ctx, doc)) {
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Document is encrypted and requires a password.");
        }

        const int count = pdf_count_pages(ctx, doc);
        int first = 0;
        int last = count;
        if (pageIndex >= 0) {
            if (pageIndex >= count) fz_throw(ctx, FZ_ERROR_ARGUMENT, "Page index out of range.");
            first = pageIndex;
            last = pageIndex + 1;
        }

        pdf_filter_options options;
        pdf_color_filter_options copts;
        pdf_filter_factory list[2];
        std::memset(&options, 0, sizeof(options));
        std::memset(&copts, 0, sizeof(copts));
        std::memset(list, 0, sizeof(list));

        copts.opaque = rc;
        copts.color_rewrite = colorRewrite;

        list[0].filter = pdf_new_color_filter;
        list[0].options = &copts;
        options.filters = list;
        options.recurse = 1;  // also rewrite Form XObjects

        for (int i = first; i < last; ++i) {
            page = pdf_load_page(ctx, doc, i);
            pdf_filter_page_contents(ctx, doc, page, &options);
            fz_drop_page(ctx, &page->super);
            page = nullptr;
            ++done;
        }

        pdf_write_options wopts = pdf_default_write_options;
        wopts.do_garbage = 1;
        pdf_save_document(ctx, doc, outPath, &wopts);
        ok = true;
    }
    fz_always(ctx) {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        const char* message = fz_caught_message(ctx);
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
                         std::string* error) {
    if (inPath.empty() || outPath.empty()) {
        if (error) *error = "Missing file path.";
        return false;
    }
    if (inPath == outPath) {
        if (error) *error = "The output file must differ from the input file.";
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

    int pagesDone = 0;
    char err[512] = {0};

    // No fz_try in this frame: runReplace() contains it.
    const bool ok = runReplace(inPath.c_str(), outPath.c_str(), &rc, pageIndex, &pagesDone, err,
                               sizeof(err));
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

}  // namespace pdffix
