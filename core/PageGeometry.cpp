// Page boxes (TrimBox / BleedBox) and the font list of a page.
//
// Same longjmp rule as the other MuPDF files: no fz_try in a frame that owns C++ objects. All
// MuPDF work happens in readGeometry() with POD locals; the C++ result is built afterwards.
//
// NOTE: written against MuPDF 1.28 names (fz_bound_page_box, fz_box_type, pdf_specifics,
// pdf_load_page, pdf_dict_get / pdf_dict_get_inheritable, PDF_NAME(...)). If a name differs in
// your headers, fix it here only.

#include <algorithm>
#include <cmath>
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

constexpr int kMaxFonts = 256;
constexpr int kMaxSpots = 256;
constexpr int kMaxVisitedResources = 2048;
constexpr int kMaxTraversalDepth = 16;

struct FontRaw {
    char name[96];
    char subtype[32];
    int embedded;
    int type3;
    int status;  // static_cast<int>(FontStatus)
    int inAnnotation;
    int fromNestedForm;
};

struct SpotRaw {
    char name[96];
};

struct TraversalGuard {
    int active[kMaxTraversalDepth + 2];
    int activeCount;
    int visited[kMaxVisitedResources];
    int visitedCount;
};

struct GeomRaw {
    int ok;
    int isPdf;
    int transparencyUsed;
    int blendInspectionIncomplete;
    int fontInspectionIncomplete;
    int fontCycleDetected;
    int transparencyInspectionIncomplete;
    int spotInspectionIncomplete;
    int resourceVisits;
    float cropW, cropH;
    int hasCrop, hasTrim, hasBleed, hasArt;
    int rotate;
    float userUnit;
    int mediaValid;
    int boxesOutsideMedia;
    float media[4], crop[4], trim[4], bleed[4], art[4];
    int fontCount;
    FontRaw fonts[kMaxFonts];
    int spotCount;
    SpotRaw spots[kMaxSpots];
    TraversalGuard fontGuard;
    TraversalGuard transGuard;
    char err[256];
};

bool hasKey(fz_context* ctx, pdf_obj* dict, pdf_obj* key) {
    return dict && pdf_dict_get(ctx, dict, key) != nullptr;
}

bool inList(const int* arr, int count, int val) {
    for (int i = 0; i < count; ++i)
        if (arr[i] == val) return true;
    return false;
}

// Returns true if we should enter this object; sets *incomplete = 1 on cycle/budget hit,
// and returns false without setting *incomplete if it is an already-inspected shared DAG node.
bool enterObject(TraversalGuard* g, int num, int depth, int* incomplete, int* cycleDetected, int* totalVisits) {
    if (depth >= kMaxTraversalDepth) {
        *incomplete = 1;
        return false;
    }
    if (num > 0) {
        if (inList(g->active, g->activeCount, num)) {
            *incomplete = 1;
            if (cycleDetected) *cycleDetected = 1;
            return false;
        }
        if (inList(g->visited, g->visitedCount, num)) {
            return false;
        }
        if (g->visitedCount >= kMaxVisitedResources) {
            *incomplete = 1;
            return false;
        }
        g->visited[g->visitedCount++] = num;
    }
    if (g->activeCount >= kMaxTraversalDepth + 1) {
        *incomplete = 1;
        return false;
    }
    g->active[g->activeCount++] = num;
    ++(*totalVisits);
    return true;
}

void leaveObject(TraversalGuard* g) {
    if (g->activeCount > 0) --g->activeCount;
}

bool validFontStream(fz_context* ctx, pdf_obj* streamObj) {
    if (!streamObj || !pdf_is_stream(ctx, streamObj)) return false;
    pdf_obj* resolved = pdf_resolve_indirect(ctx, streamObj);
    if (!resolved) return false;
    pdf_obj* lenObj = pdf_dict_get(ctx, resolved, PDF_NAME(Length));
    if (lenObj && pdf_is_int(ctx, lenObj) && pdf_to_int(ctx, lenObj) <= 0) return false;
    return true;
}

void addFont(fz_context* ctx, pdf_obj* font, GeomRaw* g, bool inAnnotation, bool fromNestedForm) {
    if (!font) return;
    font = pdf_resolve_indirect(ctx, font);
    if (!font || !pdf_is_dict(ctx, font)) {
        g->fontInspectionIncomplete = 1;
        return;
    }
    if (g->fontCount >= kMaxFonts) {
        g->fontInspectionIncomplete = 1;
        return;
    }

    FontRaw raw;
    std::memset(&raw, 0, sizeof(raw));
    raw.inAnnotation = inAnnotation ? 1 : 0;
    raw.fromNestedForm = fromNestedForm ? 1 : 0;

    pdf_obj* subtype = pdf_dict_get(ctx, font, PDF_NAME(Subtype));
    const char* subName = subtype ? pdf_to_name(ctx, subtype) : "";
    std::snprintf(raw.subtype, sizeof(raw.subtype), "%s", (subName && *subName) ? subName : "");

    pdf_obj* descriptorHolder = font;
    if (subtype && pdf_name_eq(ctx, subtype, PDF_NAME(Type3))) {
        raw.type3 = 1;
        pdf_obj* charProcs = pdf_resolve_indirect(ctx, pdf_dict_get(ctx, font, PDF_NAME(CharProcs)));
        bool hasValidProc = false;
        if (charProcs && pdf_is_dict(ctx, charProcs)) {
            const int cpLen = pdf_dict_len(ctx, charProcs);
            for (int i = 0; i < cpLen; ++i) {
                pdf_obj* proc = pdf_dict_get_val(ctx, charProcs, i);
                if (proc && pdf_is_stream(ctx, proc)) {
                    hasValidProc = true;
                    break;
                }
            }
        }
        raw.embedded = hasValidProc ? 1 : 0;
        raw.status = static_cast<int>(hasValidProc ? FontStatus::NotApplicable : FontStatus::Malformed);
    } else {
        bool malformed = false;
        if (subtype && pdf_name_eq(ctx, subtype, PDF_NAME(Type0))) {
            pdf_obj* desc = pdf_resolve_indirect(ctx, pdf_dict_get(ctx, font, PDF_NAME(DescendantFonts)));
            if (!desc || !pdf_is_array(ctx, desc) || pdf_array_len(ctx, desc) < 1) {
                malformed = true;
                descriptorHolder = nullptr;
            } else {
                descriptorHolder = pdf_resolve_indirect(ctx, pdf_array_get(ctx, desc, 0));
                if (!descriptorHolder || !pdf_is_dict(ctx, descriptorHolder)) {
                    malformed = true;
                    descriptorHolder = nullptr;
                }
            }
        }

        if (malformed) {
            raw.embedded = 0;
            raw.status = static_cast<int>(FontStatus::Malformed);
        } else {
            pdf_obj* fd = descriptorHolder
                              ? pdf_resolve_indirect(ctx, pdf_dict_get(ctx, descriptorHolder, PDF_NAME(FontDescriptor)))
                              : nullptr;
            if (!fd) {
                raw.embedded = 0;
                raw.status = static_cast<int>(FontStatus::NotEmbedded);
            } else if (!pdf_is_dict(ctx, fd)) {
                raw.embedded = 0;
                raw.status = static_cast<int>(FontStatus::Malformed);
            } else {
                pdf_obj* ff1 = pdf_dict_get(ctx, fd, PDF_NAME(FontFile));
                pdf_obj* ff2 = pdf_dict_get(ctx, fd, PDF_NAME(FontFile2));
                pdf_obj* ff3 = pdf_dict_get(ctx, fd, PDF_NAME(FontFile3));
                if (!ff1 && !ff2 && !ff3) {
                    raw.embedded = 0;
                    raw.status = static_cast<int>(FontStatus::NotEmbedded);
                } else if (validFontStream(ctx, ff1) || validFontStream(ctx, ff2) || validFontStream(ctx, ff3)) {
                    raw.embedded = 1;
                    raw.status = static_cast<int>(FontStatus::Embedded);
                } else {
                    raw.embedded = 0;
                    raw.status = static_cast<int>(FontStatus::Malformed);
                }
            }
        }
    }

    pdf_obj* base = pdf_dict_get(ctx, font, PDF_NAME(BaseFont));
    const char* name = base ? pdf_to_name(ctx, base) : "";
    if ((!name || !*name) && raw.type3) {
        pdf_obj* fn = pdf_dict_get(ctx, font, PDF_NAME(Name));
        if (fn) name = pdf_to_name(ctx, fn);
    }
    std::snprintf(raw.name, sizeof(raw.name), "%s", (name && *name) ? name : "(unnamed)");

    for (int i = 0; i < g->fontCount; ++i) {
        if (std::strcmp(g->fonts[i].name, raw.name) == 0 &&
            std::strcmp(g->fonts[i].subtype, raw.subtype) == 0) {
            // Any unembedded or malformed use wins conservatively.
            if (!raw.embedded) {
                g->fonts[i].embedded = 0;
                if (raw.status == static_cast<int>(FontStatus::Malformed) ||
                    g->fonts[i].status == static_cast<int>(FontStatus::Embedded)) {
                    g->fonts[i].status = raw.status;
                }
            }
            g->fonts[i].inAnnotation = g->fonts[i].inAnnotation || raw.inAnnotation;
            g->fonts[i].fromNestedForm = g->fonts[i].fromNestedForm || raw.fromNestedForm;
            return;
        }
    }
    g->fonts[g->fontCount++] = raw;
}

void addSpotName(const char* name, GeomRaw* g) {
    if (!name || !*name || std::strcmp(name, "All") == 0 || std::strcmp(name, "None") == 0) return;
    if (g->spotCount >= kMaxSpots) {
        g->spotInspectionIncomplete = 1;
        return;
    }
    for (int i = 0; i < g->spotCount; ++i)
        if (std::strcmp(g->spots[i].name, name) == 0) return;
    std::snprintf(g->spots[g->spotCount].name, sizeof(g->spots[g->spotCount].name), "%s", name);
    ++g->spotCount;
}

// A ColorSpace entry is [/Separation name alt tint] or [/DeviceN [names...] alt tint attrs].
void addSpotSpace(fz_context* ctx, pdf_obj* space, GeomRaw* g) {
    space = pdf_resolve_indirect(ctx, space);
    if (!space || !pdf_is_array(ctx, space) || pdf_array_len(ctx, space) < 2) return;
    pdf_obj* family = pdf_array_get(ctx, space, 0);
    const char* familyName = family ? pdf_to_name(ctx, family) : nullptr;
    if (!familyName) return;
    if (std::strcmp(familyName, "Separation") == 0) {
        pdf_obj* name = pdf_array_get(ctx, space, 1);
        addSpotName(name ? pdf_to_name(ctx, name) : nullptr, g);
    } else if (std::strcmp(familyName, "DeviceN") == 0) {
        pdf_obj* names = pdf_resolve_indirect(ctx, pdf_array_get(ctx, space, 1));
        if (!names || !pdf_is_array(ctx, names)) return;
        const int n = pdf_array_len(ctx, names);
        for (int i = 0; i < n; ++i) {
            pdf_obj* name = pdf_array_get(ctx, names, i);
            addSpotName(name ? pdf_to_name(ctx, name) : nullptr, g);
        }
    }
}

void collectFonts(fz_context* ctx, pdf_obj* resources, GeomRaw* g, int depth,
                  bool inAnnotation, bool fromNestedForm) {
    const int resNum = resources ? pdf_to_num(ctx, resources) : 0;
    resources = pdf_resolve_indirect(ctx, resources);
    if (!resources || !pdf_is_dict(ctx, resources)) return;
    if (!enterObject(&g->fontGuard, resNum, depth, &g->fontInspectionIncomplete, &g->fontCycleDetected, &g->resourceVisits))
        return;

    pdf_obj* fonts = pdf_resolve_indirect(ctx, pdf_dict_get(ctx, resources, PDF_NAME(Font)));
    if (fonts && pdf_is_dict(ctx, fonts)) {
        const int n = pdf_dict_len(ctx, fonts);
        for (int i = 0; i < n; ++i) {
            pdf_obj* f = pdf_resolve_indirect(ctx, pdf_dict_get_val(ctx, fonts, i));
            addFont(ctx, f, g, inAnnotation, fromNestedForm);
            if (f && pdf_is_dict(ctx, f)) {
                pdf_obj* sub = pdf_dict_get(ctx, f, PDF_NAME(Subtype));
                if (sub && pdf_name_eq(ctx, sub, PDF_NAME(Type3))) {
                    pdf_obj* t3res = pdf_dict_get(ctx, f, PDF_NAME(Resources));
                    if (t3res) collectFonts(ctx, t3res, g, depth + 1, inAnnotation, true);
                }
            }
        }
    }

    pdf_obj* spaces = pdf_resolve_indirect(ctx, pdf_dict_get(ctx, resources, PDF_NAME(ColorSpace)));
    if (spaces && pdf_is_dict(ctx, spaces)) {
        const int n = pdf_dict_len(ctx, spaces);
        for (int i = 0; i < n; ++i) addSpotSpace(ctx, pdf_dict_get_val(ctx, spaces, i), g);
    }

    pdf_obj* patterns = pdf_resolve_indirect(ctx, pdf_dict_get(ctx, resources, PDF_NAME(Pattern)));
    if (patterns && pdf_is_dict(ctx, patterns)) {
        const int n = pdf_dict_len(ctx, patterns);
        for (int i = 0; i < n; ++i) {
            pdf_obj* pat = pdf_resolve_indirect(ctx, pdf_dict_get_val(ctx, patterns, i));
            if (pat && pdf_is_dict(ctx, pat) && pdf_dict_get_int(ctx, pat, PDF_NAME(PatternType)) == 1) {
                pdf_obj* patRes = pdf_dict_get(ctx, pat, PDF_NAME(Resources));
                if (patRes) collectFonts(ctx, patRes, g, depth + 1, inAnnotation, true);
            }
        }
    }

    pdf_obj* xobjects = pdf_resolve_indirect(ctx, pdf_dict_get(ctx, resources, PDF_NAME(XObject)));
    if (xobjects && pdf_is_dict(ctx, xobjects)) {
        const int n = pdf_dict_len(ctx, xobjects);
        for (int i = 0; i < n; ++i) {
            pdf_obj* xoRef = pdf_dict_get_val(ctx, xobjects, i);
            const int num = xoRef ? pdf_to_num(ctx, xoRef) : 0;
            pdf_obj* xo = pdf_resolve_indirect(ctx, xoRef);
            if (!xo) continue;
            pdf_obj* sub = pdf_dict_get(ctx, xo, PDF_NAME(Subtype));
            if (!sub || !pdf_name_eq(ctx, sub, PDF_NAME(Form))) continue;
            if (!enterObject(&g->fontGuard, num, depth + 1, &g->fontInspectionIncomplete, &g->fontCycleDetected, &g->resourceVisits))
                continue;
            collectFonts(ctx, pdf_dict_get(ctx, xo, PDF_NAME(Resources)), g, depth + 1, inAnnotation, true);
            leaveObject(&g->fontGuard);
        }
    }

    leaveObject(&g->fontGuard);
}

void collectAnnotApFonts(fz_context* ctx, pdf_obj* apEntry, GeomRaw* g, int depth) {
    if (!apEntry) return;
    if (pdf_is_stream(ctx, apEntry)) {
        const int num = pdf_to_num(ctx, apEntry);
        if (!enterObject(&g->fontGuard, num, depth, &g->fontInspectionIncomplete, &g->fontCycleDetected, &g->resourceVisits))
            return;
        collectFonts(ctx, pdf_dict_get(ctx, apEntry, PDF_NAME(Resources)), g, depth + 1, true, true);
        leaveObject(&g->fontGuard);
        return;
    }
    apEntry = pdf_resolve_indirect(ctx, apEntry);
    if (apEntry && pdf_is_dict(ctx, apEntry) && depth < kMaxTraversalDepth) {
        const int n = pdf_dict_len(ctx, apEntry);
        for (int i = 0; i < n; ++i) {
            collectAnnotApFonts(ctx, pdf_dict_get_val(ctx, apEntry, i), g, depth + 1);
        }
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
    const int resNum = resources ? pdf_to_num(ctx, resources) : 0;
    resources = pdf_resolve_indirect(ctx, resources);
    if (!resources || !pdf_is_dict(ctx, resources) || g->transparencyUsed) return;
    if (!enterObject(&g->transGuard, resNum, depth, &g->transparencyInspectionIncomplete, nullptr, &g->resourceVisits))
        return;

    pdf_obj* states = pdf_resolve_indirect(ctx, pdf_dict_get(ctx, resources, PDF_NAME(ExtGState)));
    if (states && pdf_is_dict(ctx, states)) {
        const int n = pdf_dict_len(ctx, states);
        for (int i = 0; i < n && !g->transparencyUsed; ++i) {
            pdf_obj* state = pdf_resolve_indirect(ctx, pdf_dict_get_val(ctx, states, i));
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
    pdf_obj* xobjects = pdf_resolve_indirect(ctx, pdf_dict_get(ctx, resources, PDF_NAME(XObject)));
    if (xobjects && pdf_is_dict(ctx, xobjects)) {
        const int n = pdf_dict_len(ctx, xobjects);
        for (int i = 0; i < n && !g->transparencyUsed; ++i) {
            pdf_obj* xoRef = pdf_dict_get_val(ctx, xobjects, i);
            const int num = xoRef ? pdf_to_num(ctx, xoRef) : 0;
            pdf_obj* xo = pdf_resolve_indirect(ctx, xoRef);
            pdf_obj* subtype = xo ? pdf_dict_get(ctx, xo, PDF_NAME(Subtype)) : nullptr;
            if (subtype && pdf_name_eq(ctx, subtype, PDF_NAME(Form))) {
                if (!enterObject(&g->transGuard, num, depth + 1, &g->transparencyInspectionIncomplete, nullptr, &g->resourceVisits))
                    continue;
                pdf_obj* group = pdf_dict_get(ctx, xo, PDF_NAME(Group));
                pdf_obj* groupType = group ? pdf_dict_get(ctx, group, PDF_NAME(S)) : nullptr;
                const char* groupName = groupType ? pdf_to_name(ctx, groupType) : nullptr;
                if (groupName && std::strcmp(groupName, "Transparency") == 0) {
                    g->transparencyUsed = 1;
                    leaveObject(&g->transGuard);
                    break;
                }
                scanTransparency(ctx, pdf_dict_get(ctx, xo, PDF_NAME(Resources)), g, depth + 1);
                leaveObject(&g->transGuard);
            }
        }
    }
    leaveObject(&g->transGuard);
}

bool boxOutside(const fz_rect& inner, const fz_rect& outer) {
    constexpr float eps = 1e-2f;
    const float ix0 = std::min(inner.x0, inner.x1), ix1 = std::max(inner.x0, inner.x1);
    const float iy0 = std::min(inner.y0, inner.y1), iy1 = std::max(inner.y0, inner.y1);
    const float ox0 = std::min(outer.x0, outer.x1), ox1 = std::max(outer.x0, outer.x1);
    const float oy0 = std::min(outer.y0, outer.y1), oy1 = std::max(outer.y0, outer.y1);
    return ix0 < ox0 - eps || iy0 < oy0 - eps || ix1 > ox1 + eps || iy1 > oy1 + eps;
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

            pdf_obj* rotObj = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(Rotate));
            g->rotate = rotObj ? pdf_to_int(ctx, rotObj) : 0;
            pdf_obj* uuObj = pdf_dict_get(ctx, page->obj, PDF_NAME(UserUnit));
            const float uu = uuObj ? pdf_to_real(ctx, uuObj) : 1.f;
            g->userUnit = (std::isfinite(uu) && uu > 0.f) ? uu : 1.f;

            const fz_rect crop = fz_bound_page_box(ctx, fpage, FZ_CROP_BOX);
            g->cropW = crop.x1 - crop.x0;
            g->cropH = crop.y1 - crop.y0;
            const fz_rect media = fz_bound_page_box(ctx, fpage, FZ_MEDIA_BOX);
            pdf_obj* rawMediaObj = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(MediaBox));
            const fz_rect rawMedia = rawMediaObj ? pdf_to_rect(ctx, rawMediaObj) : fz_empty_rect;
            const bool haveRawMedia = rawMediaObj && !fz_is_empty_rect(rawMedia);
            g->mediaValid = (std::isfinite(media.x0) && std::isfinite(media.y0) &&
                             std::isfinite(media.x1) && std::isfinite(media.y1) &&
                             media.x1 > media.x0 && media.y1 > media.y0) ? 1 : 0;
            g->media[0] = media.x0 - crop.x0;
            g->media[1] = media.y0 - crop.y0;
            g->media[2] = media.x1 - crop.x0;
            g->media[3] = media.y1 - crop.y0;
            g->crop[0] = 0.f;
            g->crop[1] = 0.f;
            g->crop[2] = g->cropW;
            g->crop[3] = g->cropH;
            g->hasCrop = hasKey(ctx, page->obj, PDF_NAME(CropBox)) ? 1 : 0;
            if (g->hasCrop && haveRawMedia &&
                boxOutside(pdf_to_rect(ctx, pdf_dict_get(ctx, page->obj, PDF_NAME(CropBox))), rawMedia))
                g->boxesOutsideMedia = 1;

            // Boxes are optional and not inheritable, so presence is read from the page dict;
            // the rectangle (rotation aware) comes from fz_bound_page_box.
            if (hasKey(ctx, page->obj, PDF_NAME(TrimBox))) {
                const fz_rect r = fz_bound_page_box(ctx, fpage, FZ_TRIM_BOX);
                g->hasTrim = 1;
                g->trim[0] = r.x0 - crop.x0;
                g->trim[1] = r.y0 - crop.y0;
                g->trim[2] = r.x1 - crop.x0;
                g->trim[3] = r.y1 - crop.y0;
                if (haveRawMedia &&
                    boxOutside(pdf_to_rect(ctx, pdf_dict_get(ctx, page->obj, PDF_NAME(TrimBox))), rawMedia))
                    g->boxesOutsideMedia = 1;
            }
            if (hasKey(ctx, page->obj, PDF_NAME(BleedBox))) {
                const fz_rect r = fz_bound_page_box(ctx, fpage, FZ_BLEED_BOX);
                g->hasBleed = 1;
                g->bleed[0] = r.x0 - crop.x0;
                g->bleed[1] = r.y0 - crop.y0;
                g->bleed[2] = r.x1 - crop.x0;
                g->bleed[3] = r.y1 - crop.y0;
                if (haveRawMedia &&
                    boxOutside(pdf_to_rect(ctx, pdf_dict_get(ctx, page->obj, PDF_NAME(BleedBox))), rawMedia))
                    g->boxesOutsideMedia = 1;
            }
            if (hasKey(ctx, page->obj, PDF_NAME(ArtBox))) {
                const fz_rect r = fz_bound_page_box(ctx, fpage, FZ_ART_BOX);
                g->hasArt = 1;
                g->art[0] = r.x0 - crop.x0;
                g->art[1] = r.y0 - crop.y0;
                g->art[2] = r.x1 - crop.x0;
                g->art[3] = r.y1 - crop.y0;
                if (haveRawMedia &&
                    boxOutside(pdf_to_rect(ctx, pdf_dict_get(ctx, page->obj, PDF_NAME(ArtBox))), rawMedia))
                    g->boxesOutsideMedia = 1;
            }

            pdf_obj* pageRes = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(Resources));
            collectFonts(ctx, pageRes, g, 0, false, false);
            pdf_obj* annots = pdf_resolve_indirect(ctx, pdf_dict_get(ctx, page->obj, PDF_NAME(Annots)));
            if (annots && pdf_is_array(ctx, annots)) {
                const int na = pdf_array_len(ctx, annots);
                for (int i = 0; i < na; ++i) {
                    pdf_obj* annot = pdf_resolve_indirect(ctx, pdf_array_get(ctx, annots, i));
                    if (!annot || !pdf_is_dict(ctx, annot)) continue;
                    pdf_obj* ap = pdf_dict_get(ctx, annot, PDF_NAME(AP));
                    if (ap) collectAnnotApFonts(ctx, ap, g, 0);
                }
            }
            scanTransparency(ctx, pageRes, g, 0);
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
    raw->userUnit = 1.f;
    raw->mediaValid = 1;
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
        out->hasCrop = raw->hasCrop != 0;
        out->hasTrim = raw->hasTrim != 0;
        out->hasBleed = raw->hasBleed != 0;
        out->hasArt = raw->hasArt != 0;
        out->rotate = raw->rotate;
        out->userUnit = raw->userUnit;
        out->mediaValid = raw->mediaValid != 0;
        out->boxesOutsideMedia = raw->boxesOutsideMedia != 0;
        out->transparencyUsed = raw->transparencyUsed != 0;
        out->blendInspectionIncomplete = raw->blendInspectionIncomplete != 0;
        out->fontInspectionIncomplete = raw->fontInspectionIncomplete != 0;
        out->fontCycleDetected = raw->fontCycleDetected != 0;
        out->transparencyInspectionIncomplete = raw->transparencyInspectionIncomplete != 0;
        out->spotInspectionIncomplete = raw->spotInspectionIncomplete != 0;
        out->resourceVisits = raw->resourceVisits;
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
            f.status = static_cast<FontStatus>(raw->fonts[i].status);
            f.subtype = raw->fonts[i].subtype;
            f.inAnnotation = raw->fonts[i].inAnnotation != 0;
            f.fromNestedForm = raw->fonts[i].fromNestedForm != 0;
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
