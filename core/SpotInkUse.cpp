#include "SpotInkUse.h"

#include "MupdfContext.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#if PDFFIX_HAVE_MUPDF
extern "C" {
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
}
#endif

namespace pdffix {

std::string describeUsesOutsideReplacement(const SpotInkUse& use) {
    std::string text;
    const auto add = [&text](bool present, const char* name) {
        if (!present) return;
        if (!text.empty()) text += ", ";
        text += name;
    };
    add(use.gradients, "gradients");
    add(use.images, "images");
    add(use.mixedInks, "colours mixed with other inks");
    add(use.annotations, "annotations");
    return text;
}

#if !PDFFIX_HAVE_MUPDF

bool inspectSpotInks(const std::string&, SpotInkReport*, std::string* error, const CancellationToken&) {
    if (error) *error = "The LibreXpress native engine was built without libmupdf.";
    return false;
}

#else

namespace {

constexpr int kMaxDepth = 48;

enum UseFlag { kPlain = 0, kGradient = 1, kImage = 2, kMixed = 4, kAnnotation = 8 };

struct Walk {
    SpotInkReport* report;
    pdf_mark_list seen;
    bool failed = false;  // out of memory while recording a name
};

/** Returns the entry's colour slot when the CMYK equivalent is still unknown. No fitz calls here. */
SpotInkUse* record(Walk* walk, const char* name, int use) noexcept {
    if (!name || !*name || !std::strcmp(name, "All") || !std::strcmp(name, "None")) return nullptr;
    try {
        auto& ink = walk->report->inks[name];
        ink.gradients |= (use & kGradient) != 0;
        ink.images |= (use & kImage) != 0;
        ink.mixedInks |= (use & kMixed) != 0;
        ink.annotations |= (use & kAnnotation) != 0;
        return &ink;
    } catch (...) {
        walk->failed = true;
        return nullptr;
    }
}

void readSolidCmyk(fz_context* ctx, pdf_obj* separation, SpotInkUse* ink) {
    fz_colorspace* cs = nullptr;
    fz_var(cs);
    fz_try(ctx) {
        cs = pdf_load_colorspace(ctx, separation);
        const float solid[FZ_MAX_COLORS] = {1.f};
        float cmyk[FZ_MAX_COLORS] = {0.f};
        fz_convert_color(ctx, cs, solid, fz_device_cmyk(ctx), cmyk, nullptr, fz_default_color_params);
        ink->hasSolidCmyk = true;
        for (int i = 0; i < 4; ++i) {
            if (!std::isfinite(cmyk[i])) ink->hasSolidCmyk = false;
            ink->solidCmyk[static_cast<size_t>(i)] = std::clamp(cmyk[i], 0.f, 1.f);
        }
    }
    fz_always(ctx) { fz_drop_colorspace(ctx, cs); }
    fz_catch(ctx) {  // a broken definition: the ink is still listed, without an equivalent
        fz_rethrow_if(ctx, FZ_ERROR_SYSTEM);
        fz_report_error(ctx);
        ink->hasSolidCmyk = false;
    }
}

void noteSpace(fz_context* ctx, Walk* walk, pdf_obj* space, int use, int depth) {
    if (!pdf_is_array(ctx, space) || depth > kMaxDepth) return;
    auto* family = pdf_array_get(ctx, space, 0);
    if (pdf_name_eq(ctx, family, PDF_NAME(Separation))) {
        auto* ink = record(walk, pdf_array_get_name(ctx, space, 1), use);
        if (ink && !ink->hasSolidCmyk) readSolidCmyk(ctx, space, ink);
    } else if (pdf_name_eq(ctx, family, PDF_NAME(DeviceN))) {
        auto* names = pdf_array_get(ctx, space, 1);
        for (int i = 0; i < pdf_array_len(ctx, names); ++i)
            record(walk, pdf_array_get_name(ctx, names, i), use | kMixed);
    } else if (pdf_name_eq(ctx, family, PDF_NAME(Indexed)) || pdf_name_eq(ctx, family, PDF_NAME(Pattern))) {
        noteSpace(ctx, walk, pdf_array_get(ctx, space, 1), use, depth + 1);
    }
}

void walkResources(fz_context* ctx, Walk* walk, pdf_obj* resources, int use, int depth) {
    if (!pdf_is_dict(ctx, resources)) return;
    if (depth > kMaxDepth) fz_throw(ctx, FZ_ERROR_LIMIT, "Artwork is nested too deeply.");
    if (pdf_mark_list_push(ctx, &walk->seen, resources)) return;

    auto* spaces = pdf_dict_get(ctx, resources, PDF_NAME(ColorSpace));
    for (int i = 0; i < pdf_dict_len(ctx, spaces); ++i)
        noteSpace(ctx, walk, pdf_dict_get_val(ctx, spaces, i), use, 0);
    auto* defaultCmyk = pdf_dict_get(ctx, spaces, PDF_NAME(DefaultCMYK));
    if (defaultCmyk && !pdf_name_eq(ctx, defaultCmyk, PDF_NAME(DeviceCMYK)))
        walk->report->substitutesDeviceCmyk = true;

    auto* shadings = pdf_dict_get(ctx, resources, PDF_NAME(Shading));
    for (int i = 0; i < pdf_dict_len(ctx, shadings); ++i)
        noteSpace(ctx, walk, pdf_dict_get(ctx, pdf_dict_get_val(ctx, shadings, i), PDF_NAME(ColorSpace)),
                  use | kGradient, 0);

    auto* patterns = pdf_dict_get(ctx, resources, PDF_NAME(Pattern));
    for (int i = 0; i < pdf_dict_len(ctx, patterns); ++i) {
        auto* pattern = pdf_dict_get_val(ctx, patterns, i);
        auto* shading = pdf_dict_get(ctx, pattern, PDF_NAME(Shading));
        noteSpace(ctx, walk, pdf_dict_get(ctx, shading, PDF_NAME(ColorSpace)), use | kGradient, 0);
        walkResources(ctx, walk, pdf_dict_get(ctx, pattern, PDF_NAME(Resources)), use, depth + 1);
    }

    auto* objects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
    for (int i = 0; i < pdf_dict_len(ctx, objects); ++i) {
        auto* object = pdf_dict_get_val(ctx, objects, i);
        if (pdf_name_eq(ctx, pdf_dict_get(ctx, object, PDF_NAME(Subtype)), PDF_NAME(Image)))
            noteSpace(ctx, walk, pdf_dict_get(ctx, object, PDF_NAME(ColorSpace)), use | kImage, 0);
        else
            walkResources(ctx, walk, pdf_dict_get(ctx, object, PDF_NAME(Resources)), use, depth + 1);
    }

    auto* states = pdf_dict_get(ctx, resources, PDF_NAME(ExtGState));
    for (int i = 0; i < pdf_dict_len(ctx, states); ++i) {
        auto* mask = pdf_dict_get(ctx, pdf_dict_get_val(ctx, states, i), PDF_NAME(SMask));
        walkResources(ctx, walk, pdf_dict_get(ctx, pdf_dict_get(ctx, mask, PDF_NAME(G)), PDF_NAME(Resources)),
                      use, depth + 1);
    }

    auto* fonts = pdf_dict_get(ctx, resources, PDF_NAME(Font));
    for (int i = 0; i < pdf_dict_len(ctx, fonts); ++i)
        walkResources(ctx, walk, pdf_dict_get(ctx, pdf_dict_get_val(ctx, fonts, i), PDF_NAME(Resources)),
                      use, depth + 1);
}

void walkAppearance(fz_context* ctx, Walk* walk, pdf_obj* appearance, int depth) {
    if (depth > 3) return;
    if (pdf_is_stream(ctx, appearance)) {
        walkResources(ctx, walk, pdf_dict_get(ctx, appearance, PDF_NAME(Resources)), kAnnotation, 0);
        return;
    }
    for (int i = 0; i < pdf_dict_len(ctx, appearance); ++i)
        walkAppearance(ctx, walk, pdf_dict_get_val(ctx, appearance, i), depth + 1);
}

}  // namespace

bool inspectSpotInks(const std::string& path, SpotInkReport* out, std::string* error,
                     const CancellationToken& cancel) {
    if (!out) return false;
    *out = {};
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        if (error) *error = "Cannot create the MuPDF context.";
        return false;
    }
    char message[256] = {};
    const char* file = path.c_str();
    const CancellationToken* stop = &cancel;
    Walk walk{};
    walk.report = out;
    pdf_document* doc = nullptr;
    bool ok = false;
    fz_var(doc);
    pdf_mark_list_init(ctx, &walk.seen);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, file);
        if (pdf_needs_password(ctx, doc))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Document is encrypted and requires a password.");
        const int pages = pdf_count_pages(ctx, doc);
        // Annotations go last: resources they share with a page count as page artwork, and only
        // what is left is reported as annotation use.
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < pages; ++i) {
                if (stop->isCancellationRequested()) fz_throw(ctx, FZ_ERROR_ABORT, "Cancelled.");
                auto* page = pdf_lookup_page_obj(ctx, doc, i);
                if (pass == 0) {
                    walkResources(ctx, &walk, pdf_dict_get_inheritable(ctx, page, PDF_NAME(Resources)), kPlain, 0);
                    continue;
                }
                auto* annotations = pdf_dict_get(ctx, page, PDF_NAME(Annots));
                for (int j = 0; j < pdf_array_len(ctx, annotations); ++j)
                    walkAppearance(ctx, &walk,
                                   pdf_dict_get(ctx, pdf_array_get(ctx, annotations, j), PDF_NAME(AP)), 0);
            }
        ok = true;
    }
    fz_always(ctx) {
        pdf_mark_list_free(ctx, &walk.seen);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        std::snprintf(message, sizeof(message), "%s", fz_convert_error(ctx, nullptr));
        ok = false;
    }
    fz_drop_context(ctx);
    if (walk.failed) {
        ok = false;
        std::snprintf(message, sizeof(message), "Not enough memory to list the spot inks.");
    }
    if (!ok) *out = {};
    if (error) *error = ok ? std::string{} : std::string("The spot inks could not be listed: ") + message;
    return ok;
}

#endif

}  // namespace pdffix
