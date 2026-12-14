// Page boxes (TrimBox / BleedBox) and the font list of a page.
//
// Same longjmp rule as the other MuPDF files: no fz_try in a frame that owns C++ objects. All
// MuPDF work happens in readGeometry() with POD locals; the C++ result is built afterwards.
//
// NOTE: written against MuPDF 1.28 names (fz_bound_page_box, fz_box_type, pdf_specifics,
// pdf_load_page, pdf_dict_get / pdf_dict_get_inheritable, PDF_NAME(...)). If a name differs in
// your headers, fix it here only.

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "PageGeometry.h"
#include "PdfSeparationEngine.h"

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#endif

namespace pdffix {

#if !PDFFIX_HAVE_MUPDF

bool PdfSeparationEngine::pageGeometry(int, PageGeometry* out, std::string* error) {
    if (out) *out = PageGeometry();
    if (error) *error = "The LibreXpress native engine was built without libmupdf.";
    return false;
}

#else  // PDFFIX_HAVE_MUPDF

namespace {

constexpr int kMaxFonts = 96;
constexpr int kMaxForms = 64;
constexpr int kMaxSpots = 128;

struct FontRaw {
    char name[96];
    int embedded;
    int type3;
};

struct SpotRaw {
    char name[96];
};

struct GeomRaw {
    int ok;
    int isPdf;
    int transparencyUsed;
    int blendInspectionIncomplete;
    float cropW, cropH;
    int hasTrim, hasBleed, hasArt;
    float media[4], crop[4], trim[4], bleed[4], art[4];
    int fontCount;
    FontRaw fonts[kMaxFonts];
    int spotCount;
    SpotRaw spots[kMaxSpots];
    int formCount;
    int formNums[kMaxForms];
    char err[256];
};

bool hasKey(fz_context* ctx, pdf_obj* dict, pdf_obj* key) {
    return dict && pdf_dict_get(ctx, dict, key) != nullptr;
}

void addFont(fz_context* ctx, pdf_obj* font, GeomRaw* g) {
    if (!font || !pdf_is_dict(ctx, font) || g->fontCount >= kMaxFonts) return;

    FontRaw raw;
    std::memset(&raw, 0, sizeof(raw));

    pdf_obj* subtype = pdf_dict_get(ctx, font, PDF_NAME(Subtype));
    pdf_obj* descriptorHolder = font;
    if (subtype && pdf_name_eq(ctx, subtype, PDF_NAME(Type3))) {
        raw.type3 = 1;
        raw.embedded = 1;
    } else if (subtype && pdf_name_eq(ctx, subtype, PDF_NAME(Type0))) {
        pdf_obj* desc = pdf_dict_get(ctx, font, PDF_NAME(DescendantFonts));
        descriptorHolder = desc ? pdf_array_get(ctx, desc, 0) : nullptr;
    }

    if (!raw.type3) {
        pdf_obj* fd = descriptorHolder ? pdf_dict_get(ctx, descriptorHolder, PDF_NAME(FontDescriptor)) : nullptr;
        raw.embedded = fd && (hasKey(ctx, fd, PDF_NAME(FontFile)) || hasKey(ctx, fd, PDF_NAME(FontFile2)) ||
                              hasKey(ctx, fd, PDF_NAME(FontFile3)));
    }

    pdf_obj* base = pdf_dict_get(ctx, font, PDF_NAME(BaseFont));
    const char* name = base ? pdf_to_name(ctx, base) : "";
    std::snprintf(raw.name, sizeof(raw.name), "%s", (name && *name) ? name : "(unnamed)");

    for (int i = 0; i < g->fontCount; ++i) {
        if (std::strcmp(g->fonts[i].name, raw.name) == 0) {
            g->fonts[i].embedded = g->fonts[i].embedded && raw.embedded;  // any unembedded use counts
            return;
        }
    }
    g->fonts[g->fontCount++] = raw;
}

void addSpotName(const char* name, GeomRaw* g) {
    if (!name || !*name || std::strcmp(name, "All") == 0 || std::strcmp(name, "None") == 0) return;
    if (g->spotCount >= kMaxSpots) return;
    for (int i = 0; i < g->spotCount; ++i)
        if (std::strcmp(g->spots[i].name, name) == 0) return;
    std::snprintf(g->spots[g->spotCount].name, sizeof(g->spots[g->spotCount].name), "%s", name);
    ++g->spotCount;
}

// A ColorSpace entry is [/Separation name alt tint] or [/DeviceN [names...] alt tint attrs].
void addSpotSpace(fz_context* ctx, pdf_obj* space, GeomRaw* g) {
    if (!space || !pdf_is_array(ctx, space) || pdf_array_len(ctx, space) < 2) return;
    pdf_obj* family = pdf_array_get(ctx, space, 0);
    const char* familyName = family ? pdf_to_name(ctx, family) : nullptr;
    if (!familyName) return;
    if (std::strcmp(familyName, "Separation") == 0) {
        pdf_obj* name = pdf_array_get(ctx, space, 1);
        addSpotName(name ? pdf_to_name(ctx, name) : nullptr, g);
    } else if (std::strcmp(familyName, "DeviceN") == 0) {
        pdf_obj* names = pdf_array_get(ctx, space, 1);
        if (!names || !pdf_is_array(ctx, names)) return;
        const int n = pdf_array_len(ctx, names);
        for (int i = 0; i < n; ++i) {
            pdf_obj* name = pdf_array_get(ctx, names, i);
            addSpotName(name ? pdf_to_name(ctx, name) : nullptr, g);
        }
    }
}

void collectFonts(fz_context* ctx, pdf_obj* resources, GeomRaw* g, int depth) {
    if (!resources || !pdf_is_dict(ctx, resources)) return;

    pdf_obj* fonts = pdf_dict_get(ctx, resources, PDF_NAME(Font));
    if (fonts && pdf_is_dict(ctx, fonts)) {
        const int n = pdf_dict_len(ctx, fonts);
        for (int i = 0; i < n; ++i) addFont(ctx, pdf_dict_get_val(ctx, fonts, i), g);
    }

    pdf_obj* spaces = pdf_dict_get(ctx, resources, PDF_NAME(ColorSpace));
    if (spaces && pdf_is_dict(ctx, spaces)) {
        const int n = pdf_dict_len(ctx, spaces);
        for (int i = 0; i < n; ++i) addSpotSpace(ctx, pdf_dict_get_val(ctx, spaces, i), g);
    }

    if (depth >= 3) return;
    pdf_obj* xobjects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
    if (!xobjects || !pdf_is_dict(ctx, xobjects)) return;
    const int n = pdf_dict_len(ctx, xobjects);
    for (int i = 0; i < n; ++i) {
        pdf_obj* xo = pdf_dict_get_val(ctx, xobjects, i);
        if (!xo) continue;
        pdf_obj* sub = pdf_dict_get(ctx, xo, PDF_NAME(Subtype));
        if (!sub || !pdf_name_eq(ctx, sub, PDF_NAME(Form))) continue;
        const int num = pdf_to_num(ctx, xo);
        bool seen = false;
        for (int k = 0; k < g->formCount; ++k) seen = seen || g->formNums[k] == num;
        if (seen || g->formCount >= kMaxForms) continue;
        g->formNums[g->formCount++] = num;
        collectFonts(ctx, pdf_dict_get(ctx, xo, PDF_NAME(Resources)), g, depth + 1);
    }
}

// /BM is a name or a flat array of names (ISO 32000-1, 8.4.5). Never recurse into the
// elements: pdf_is_array follows indirect references, so a self-referencing array
// ("5 0 obj [5 0 R]") recursed until the stack overflowed, which fz_try cannot catch.
// Malformed entries (numbers, nested arrays, missing values) fail closed: they are
// reported as non-Normal blending rather than silently accepted as /Normal.
bool nonNormalBlend(fz_context* ctx, pdf_obj* value, int* incomplete) {
    if (!value) return false;
    if (pdf_is_array(ctx, value)) {
        const int n = pdf_array_len(ctx, value);
        // A conforming fallback list is small. Refuse empty or excessive metadata
        // rather than spending unbounded time or reporting verified Normal.
        if (n <= 0 || n > 64) { *incomplete = 1; return true; }
        for (int i = 0; i < n; ++i)
            if (!pdf_is_name(ctx, pdf_array_get(ctx, value, i))) {
                *incomplete = 1;
                return true;
            }
        for (int i = 0; i < n; ++i) {
            const char* name = pdf_to_name(ctx, pdf_array_get(ctx, value, i));
            if (name && std::strcmp(name, "Normal") != 0) return true;
        }
        return false;
    }
    if (!pdf_is_name(ctx, value)) { *incomplete = 1; return true; }
    const char* name = pdf_to_name(ctx, value);
    return name && std::strcmp(name, "Normal") != 0;
}

void scanTransparency(fz_context* ctx, pdf_obj* resources, GeomRaw* g, int depth) {
    if (!resources || !pdf_is_dict(ctx, resources) || depth > 8 || g->transparencyUsed) return;
    pdf_obj* states = pdf_dict_get(ctx, resources, PDF_NAME(ExtGState));
    if (states && pdf_is_dict(ctx, states)) {
        const int n = pdf_dict_len(ctx, states);
        for (int i = 0; i < n && !g->transparencyUsed; ++i) {
            pdf_obj* state = pdf_dict_get_val(ctx, states, i);
            if (!state || !pdf_is_dict(ctx, state)) continue;
            pdf_obj* ca = pdf_dict_get(ctx, state, PDF_NAME(ca));
            pdf_obj* bigCa = pdf_dict_get(ctx, state, PDF_NAME(CA));
            pdf_obj* bm = pdf_dict_get(ctx, state, PDF_NAME(BM));
            pdf_obj* smask = pdf_dict_get(ctx, state, PDF_NAME(SMask));
            if ((ca && pdf_to_real(ctx, ca) < 0.9999f) ||
                (bigCa && pdf_to_real(ctx, bigCa) < 0.9999f) ||
                nonNormalBlend(ctx, bm, &g->blendInspectionIncomplete) ||
                (smask && !pdf_name_eq(ctx, smask, PDF_NAME(None)))) {
                g->transparencyUsed = 1;
            }
        }
    }
    pdf_obj* xobjects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
    if (!xobjects || !pdf_is_dict(ctx, xobjects)) return;
    const int n = pdf_dict_len(ctx, xobjects);
    for (int i = 0; i < n && !g->transparencyUsed; ++i) {
        pdf_obj* xo = pdf_dict_get_val(ctx, xobjects, i);
        pdf_obj* subtype = xo ? pdf_dict_get(ctx, xo, PDF_NAME(Subtype)) : nullptr;
        if (subtype && pdf_name_eq(ctx, subtype, PDF_NAME(Form))) {
            pdf_obj* group = pdf_dict_get(ctx, xo, PDF_NAME(Group));
            pdf_obj* groupType = group ? pdf_dict_get(ctx, group, PDF_NAME(S)) : nullptr;
            const char* groupName = groupType ? pdf_to_name(ctx, groupType) : nullptr;
            if (groupName && std::strcmp(groupName, "Transparency") == 0) {
                g->transparencyUsed = 1;
                break;
            }
            scanTransparency(ctx, pdf_dict_get(ctx, xo, PDF_NAME(Resources)), g, depth + 1);
        }
    }
}

bool readGeometry(fz_context* ctx, fz_document* doc, int pageIndex, GeomRaw* g) {
    pdf_page* page = nullptr;
    fz_var(page);

    fz_try(ctx) {
        pdf_document* pdoc = pdf_specifics(ctx, doc);
        if (!pdoc) {
            g->isPdf = 0;
            g->ok = 1;
        } else {
            g->isPdf = 1;
            page = pdf_load_page(ctx, pdoc, pageIndex);
            fz_page* fpage = &page->super;

            const fz_rect crop = fz_bound_page_box(ctx, fpage, FZ_CROP_BOX);
            g->cropW = crop.x1 - crop.x0;
            g->cropH = crop.y1 - crop.y0;
            const fz_rect media = fz_bound_page_box(ctx, fpage, FZ_MEDIA_BOX);
            g->media[0] = media.x0 - crop.x0;
            g->media[1] = media.y0 - crop.y0;
            g->media[2] = media.x1 - crop.x0;
            g->media[3] = media.y1 - crop.y0;
            g->crop[0] = 0.f;
            g->crop[1] = 0.f;
            g->crop[2] = g->cropW;
            g->crop[3] = g->cropH;

            // Boxes are optional and not inheritable, so presence is read from the page dict;
            // the rectangle (rotation aware) comes from fz_bound_page_box.
            if (hasKey(ctx, page->obj, PDF_NAME(TrimBox))) {
                const fz_rect r = fz_bound_page_box(ctx, fpage, FZ_TRIM_BOX);
                g->hasTrim = 1;
                g->trim[0] = r.x0 - crop.x0;
                g->trim[1] = r.y0 - crop.y0;
                g->trim[2] = r.x1 - crop.x0;
                g->trim[3] = r.y1 - crop.y0;
            }
            if (hasKey(ctx, page->obj, PDF_NAME(BleedBox))) {
                const fz_rect r = fz_bound_page_box(ctx, fpage, FZ_BLEED_BOX);
                g->hasBleed = 1;
                g->bleed[0] = r.x0 - crop.x0;
                g->bleed[1] = r.y0 - crop.y0;
                g->bleed[2] = r.x1 - crop.x0;
                g->bleed[3] = r.y1 - crop.y0;
            }
            if (hasKey(ctx, page->obj, PDF_NAME(ArtBox))) {
                const fz_rect r = fz_bound_page_box(ctx, fpage, FZ_ART_BOX);
                g->hasArt = 1;
                g->art[0] = r.x0 - crop.x0;
                g->art[1] = r.y0 - crop.y0;
                g->art[2] = r.x1 - crop.x0;
                g->art[3] = r.y1 - crop.y0;
            }

            collectFonts(ctx, pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(Resources)), g, 0);
            scanTransparency(ctx, pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(Resources)), g, 0);
            pdf_obj* group = pdf_dict_get(ctx, page->obj, PDF_NAME(Group));
            if (group && pdf_dict_get(ctx, group, PDF_NAME(S))) {
                pdf_obj* type = pdf_dict_get(ctx, group, PDF_NAME(S));
                const char* typeName = pdf_to_name(ctx, type);
                if (typeName && std::strcmp(typeName, "Transparency") == 0) g->transparencyUsed = 1;
            }
            g->ok = 1;
        }
    }
    fz_always(ctx) {
        if (page) fz_drop_page(ctx, &page->super);
    }
    fz_catch(ctx) {
        const char* message = fz_caught_message(ctx);
        std::snprintf(g->err, sizeof(g->err), "%s", message ? message : "Failed to read the page boxes.");
        g->ok = 0;
    }
    return g->ok != 0;
}

}  // namespace

bool PdfSeparationEngine::pageGeometry(int pageIndex, PageGeometry* out, std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!out) {
        if (error) *error = "Null output.";
        return false;
    }
    *out = PageGeometry();
    if (!ctx_ || !doc_) {
        if (error) *error = "No document is loaded.";
        return false;
    }

    GeomRaw* raw = new GeomRaw();  // large POD; the heap keeps the stack small
    std::memset(raw, 0, sizeof(*raw));
    const bool ok = readGeometry(static_cast<fz_context*>(ctx_), static_cast<fz_document*>(doc_), pageIndex, raw);
    if (!ok) {
        if (error) *error = raw->err[0] ? raw->err : "Failed to read the page boxes.";
        delete raw;
        return false;
    }

    try {
        auto order = [](const float* in, float* o) {
            o[0] = std::min(in[0], in[2]);
            o[1] = std::min(in[1], in[3]);
            o[2] = std::max(in[0], in[2]);
            o[3] = std::max(in[1], in[3]);
        };
        out->available = raw->isPdf != 0;
        out->cropWidthPt = raw->cropW;
        out->cropHeightPt = raw->cropH;
        out->hasTrim = raw->hasTrim != 0;
        out->hasBleed = raw->hasBleed != 0;
        out->hasArt = raw->hasArt != 0;
        out->transparencyUsed = raw->transparencyUsed != 0;
        out->blendInspectionIncomplete = raw->blendInspectionIncomplete != 0;
        order(raw->media, out->media);
        order(raw->crop, out->crop);
        order(raw->trim, out->trim);
        order(raw->bleed, out->bleed);
        order(raw->art, out->art);
        for (int i = 0; i < raw->fontCount; ++i) {
            FontInfo f;
            f.name = raw->fonts[i].name;
            f.embedded = raw->fonts[i].embedded != 0;
            f.type3 = raw->fonts[i].type3 != 0;
            out->fonts.push_back(std::move(f));
        }
        for (int i = 0; i < raw->spotCount; ++i) out->spotNames.emplace_back(raw->spots[i].name);
    } catch (...) {
        delete raw;
        if (error) *error = "Out of memory.";
        return false;
    }
    delete raw;
    if (error) error->clear();
    return true;
}

#endif  // PDFFIX_HAVE_MUPDF

}  // namespace pdffix
