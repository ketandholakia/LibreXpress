// OE-3A Stage A feasibility probe (not a production target, not a CTest target).
//
// Proves, on an authored PDF, that MuPDF's page-content colour filter can change
// only the tint operand of a qualified Separation while preserving the resource
// array (colourant, alternate space, tint transform, including a stream function),
// the graphics state and excluded auxiliary content. Reopens the result and checks
// the authored process/spot separation planes independently.
//
// This is a development probe only. Stage A evidence is captured by running it;
// production OE-3A work starts only if every check passes.

#include "export_tiff_test_support.h"
#include "spot_tint_probe_support.h"

#include "MupdfContext.h"
#include "PdfSeparationEngine.h"
#include "ObjectModel.h"
#include "export/Sha256.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include <windows.h>

extern "C" {
#include <mupdf/pdf.h>
}

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace oe3a {
using namespace pdffix;
namespace fs = std::filesystem;

std::string spotDef(const std::string& name, const std::string& fn) {
    std::string n;
    for (char c : name) n += c == ' ' ? std::string("#20") : std::string(1, c);
    return "[/Separation /" + n + " /DeviceCMYK " + fn + "]";
}

// Nonlinear Type 2 transform (N = 2): deliberately not a simple tint scale.
std::string nonlinearFn() {
    return "<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 .8 .4 0] /N 2 >>";
}

// Stream-backed Type 0 transform. Four samples over the domain, linear order.
std::string streamFn() {
    return "/FunctionType 0 /Domain [0 1] /Range [0 1 0 1 0 1 0 1] "
           "/Size [4] /BitsPerSample 8 /Order 1 /Encode [0 3] "
           "/Decode [0 1 0 1 0 1 0 1]";
}

std::string streamSamples() {
    std::string samples;
    // C, M, Y, K at t = 0, 1/3, 2/3, 1 (8-bit, independently authored).
    const int s[4][4] = {{0, 0, 0, 0}, {0, 64, 32, 0}, {0, 128, 64, 0}, {0, 192, 96, 32}};
    for (const auto& row : s)
        for (int v : row) samples += static_cast<char>(v);
    return samples;
}

Fixture makeFixture(bool inheritedFormPaint) {
    tt::MiniPdf pdf;
    const auto fn1 = std::to_string(pdf.add(nonlinearFn())) + " 0 R";
    const std::string samples = streamSamples();
    const auto fn2 = std::to_string(pdf.stream(streamFn(), samples)) + " 0 R";
    const auto s1 = spotDef("OE3A Spot", fn1);
    const auto s2 = spotDef("OE3A Stream Spot", fn2);
    // Same colorant name as s1, different tint transform: a name-only rule is ambiguous.
    const auto fn3 = std::to_string(pdf.add(
        "<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [.2 .2 .2 0] /N 1 >>")) + " 0 R";
    const auto s3 = spotDef("OE3A Spot", fn3);
    const auto form = std::to_string(pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 40 40] /Resources << /ColorSpace << /S1 " + s1 + " >> >>",
        inheritedFormPaint ? "0 0 30 30 re f" : "q /S1 cs 1 scn 0 0 30 30 re f Q")) + " 0 R";
    const auto annot = std::to_string(pdf.add(
        "<< /Type /Annot /Subtype /Stamp /Rect [150 150 200 200] /AP << /N " + form + " >> >>")) + " 0 R";
    const std::string resources =
        "/ColorSpace << /S1 " + s1 + " /S2 " + s2 + " >> /XObject << /F " + form + " >> "
        "/ExtGState << /OP1 << /OP true /op false /OPM 1 /ca .7 /CA .8 /BM /Multiply >> "
        "/OP2 << /OP false /op true /OPM 0 /ca 1 /CA 1 /BM /Normal >> >>";
    // Second page additionally carries a same-name, different-transform definition (used, so it
    // survives resource pruning) to exercise ambiguous-name rejection.
    const std::string resources2 =
        "/ColorSpace << /S1 " + s1 + " /S2 " + s2 + " /S3 " + s3 + " >>";
    const std::string firstPage =
        "q /OP1 gs /S1 cs 1 scn 20 20 40 40 re f .4 scn 20 70 40 40 re f /S1 CS 1 SCN 6 w 70 20 m 110 20 l S Q\n"
        "q /OP2 gs /S2 cs 1 scn 20 130 40 40 re f .6 scn 20 180 40 40 re f Q\n"
        ".5 0 0 0 k 130 20 30 30 re f\n";
    const std::string formPaintState = inheritedFormPaint
        ? "q /S1 cs 1 scn 70 70 30 30 re f 1 0 0 1 130 70 cm /F Do Q"
        : "q 1 0 0 1 130 70 cm /F Do Q";
    pdf.page(firstPage + formPaintState, resources, "/MediaBox [0 0 220 220]", "/Annots [" + annot + "]");
    pdf.page(
        "q /S1 cs 1 scn 20 20 40 40 re f .4 scn 20 70 40 40 re f Q\n"
        "q /S2 cs .6 scn 20 130 40 40 re f Q\n"
        "q /S3 cs 1 scn 130 130 40 40 re f Q\n"
        "0 0 0 .8 k 130 20 30 30 re f",
        resources2, "/MediaBox [0 0 220 220]");
    return {pdf.build()};
}

struct ProbeCtx {
    const std::vector<Rule>* rules;
    int replaced;
};

void probeRewrite(fz_context* ctx, void* opaque, pdf_obj** csObj, int* n, float color[FZ_MAX_COLORS]) {
    auto* pc = static_cast<ProbeCtx*>(opaque);
    if (!pc || !csObj || !*csObj || !n) return;
    if (!pdf_is_array(ctx, *csObj)) return;
    if (!pdf_name_eq(ctx, pdf_array_get(ctx, *csObj, 0), PDF_NAME(Separation))) return;
    if (pdf_array_len(ctx, *csObj) < 4) return;
    if (*n != 1) return;
    const char* name = pdf_to_name(ctx, pdf_array_get(ctx, *csObj, 1));
    if (!name) return;
    for (const auto& r : *pc->rules) {
        if (r.name != name) continue;
        if (!r.definitionHash.empty() && objectHash(ctx, *csObj) != r.definitionHash) continue;
        if (std::fabs(color[0] - r.from) <= 0.005f) {
            color[0] = r.to;
            ++pc->replaced;
        }
        return;
    }
}

bool runFilter(const std::string& in, const std::string& out, const std::vector<Rule>& rules,
               int* replaced, std::string* error) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) { *error = "context"; return false; }
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    ProbeCtx pc{&rules, 0};
    bool ok = false;
    fz_var(doc);
    fz_var(page);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, in.c_str());
        const int count = pdf_count_pages(ctx, doc);
        pdf_filter_options options;
        pdf_color_filter_options copts;
        pdf_filter_factory list[2];
        std::memset(&options, 0, sizeof(options));
        std::memset(&copts, 0, sizeof(copts));
        std::memset(list, 0, sizeof(list));
        copts.opaque = &pc;
        copts.color_rewrite = probeRewrite;
        list[0].filter = pdf_new_color_filter;
        list[0].options = &copts;
        options.filters = list;
        options.recurse = 0;
        for (int i = 0; i < count; ++i) {
            page = pdf_load_page(ctx, doc, i);
            pdf_filter_page_contents(ctx, doc, page, &options);
            fz_drop_page(ctx, &page->super);
            page = nullptr;
        }
        pdf_write_options wopts = pdf_default_write_options;
        wopts.do_garbage = 1;
        pdf_save_document(ctx, doc, out.c_str(), &wopts);
        ok = true;
    }
    fz_always(ctx) {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        *error = fz_convert_error(ctx, nullptr);
        ok = false;
    }
    fz_drop_context(ctx);
    *replaced = pc.replaced;
    return ok;
}

// ---------------------------------------------------------------------------
// Exact object fingerprint (resolved, recursive, stream contents included).
// Deliberately independent of the production implementation.
// ---------------------------------------------------------------------------
void put(std::string& out, const void* p, size_t n) { out.append(static_cast<const char*>(p), n); }
void putU32(std::string& out, uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((v >> (8 * i)) & 255)); }
void putF32(std::string& out, float v) { uint32_t u; std::memcpy(&u, &v, 4); putU32(out, u); }

bool dumpObj(fz_context* ctx, pdf_obj* reference, std::string& out, int depth) {
    if (depth > 48) return false;
    pdf_obj* obj = pdf_resolve_indirect(ctx, reference);
    if (!obj) { out += "Z"; return true; }
    if (pdf_is_null(ctx, obj)) { out += "Z"; return true; }
    if (pdf_is_bool(ctx, obj)) { out += pdf_to_bool(ctx, obj) ? "T" : "F"; return true; }
    if (pdf_is_int(ctx, obj)) { out += "I"; putU32(out, static_cast<uint32_t>(pdf_to_int(ctx, obj))); return true; }
    if (pdf_is_real(ctx, obj)) { out += "R"; putF32(out, static_cast<float>(pdf_to_real(ctx, obj))); return true; }
    if (pdf_is_name(ctx, obj)) { out += "N"; const char* s = pdf_to_name(ctx, obj); put(out, s, std::strlen(s)); out += "|"; return true; }
    if (pdf_is_string(ctx, obj)) { out += "S"; const char* s = pdf_to_str_buf(ctx, obj); put(out, s, pdf_to_str_len(ctx, obj)); out += "|"; return true; }
    if (pdf_is_array(ctx, obj)) {
        out += "A"; putU32(out, static_cast<uint32_t>(pdf_array_len(ctx, obj)));
        for (int i = 0; i < pdf_array_len(ctx, obj); ++i)
            if (!dumpObj(ctx, pdf_array_get(ctx, obj, i), out, depth + 1)) return false;
        return true;
    }
    if (pdf_is_dict(ctx, obj)) {
        const bool stream = pdf_is_stream(ctx, reference);
        std::vector<std::pair<std::string, pdf_obj*>> entries;
        for (int i = 0; i < pdf_dict_len(ctx, obj); ++i) {
            const char* k = pdf_to_name(ctx, pdf_dict_get_key(ctx, obj, i));
            std::string key = k ? k : "";
            // Stream storage details (raw length/filter) are not semantics; decoded bytes are hashed below.
            if (stream && (key == "Length" || key == "Filter" || key == "DecodeParms" || key == "DL")) continue;
            entries.push_back({std::move(key), pdf_dict_get_val(ctx, obj, i)});
        }
        std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        out += "D"; putU32(out, static_cast<uint32_t>(entries.size()));
        for (const auto& e : entries) {
            out += "K"; put(out, e.first.data(), e.first.size()); out += "=";
            if (!dumpObj(ctx, e.second, out, depth + 1)) return false;
        }
        if (stream) {
            fz_buffer* buf = pdf_load_stream(ctx, reference);
            unsigned char* data = nullptr;
            const size_t len = fz_buffer_storage(ctx, buf, &data);
            out += "X"; putU32(out, static_cast<uint32_t>(len)); put(out, data, len);
            fz_drop_buffer(ctx, buf);
        }
        return true;
    }
    return false;
}

std::string objectHash(fz_context* ctx, pdf_obj* obj) {
    std::string bytes;
    if (!dumpObj(ctx, obj, bytes, 0)) return "<unhashable>";
    return pexport::Sha256::hashHex(bytes.data(), bytes.size());
}

// Structural hash of one named Separation resource on one page (for exact rule qualification).
std::string resourceSeparationHash(const std::string& path, int pageIndex, const char* key) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    CHECK(ctx != nullptr);
    pdf_document* doc = nullptr;
    std::string out;
    fz_var(doc);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path.c_str());
        pdf_page* page = pdf_load_page(ctx, doc, pageIndex);
        pdf_obj* spaces = pdf_dict_get(ctx, pdf_page_resources(ctx, page), PDF_NAME(ColorSpace));
        out = objectHash(ctx, pdf_dict_gets(ctx, spaces, key));
        fz_drop_page(ctx, &page->super);
    }
    fz_always(ctx) { if (doc) fz_drop_document(ctx, &doc->super); }
    fz_catch(ctx) { std::fprintf(stderr, "resourceSeparationHash: %s\n", fz_convert_error(ctx, nullptr)); std::exit(1); }
    fz_drop_context(ctx);
    return out;
}

// Distinct Separation definitions that share a colorant name in one page's resources.
// More than one means a name-only rule is ambiguous and must be rejected.
std::vector<std::string> namedSeparationHashes(const std::string& path, int pageIndex, const char* colorant) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    CHECK(ctx != nullptr);
    pdf_document* doc = nullptr;
    std::vector<std::string> out;
    fz_var(doc);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path.c_str());
        pdf_page* page = pdf_load_page(ctx, doc, pageIndex);
        pdf_obj* spaces = pdf_dict_get(ctx, pdf_page_resources(ctx, page), PDF_NAME(ColorSpace));
        for (int i = 0; i < pdf_dict_len(ctx, spaces); ++i) {
            pdf_obj* space = pdf_dict_get_val(ctx, spaces, i);
            if (!pdf_name_eq(ctx, pdf_array_get(ctx, space, 0), PDF_NAME(Separation))) continue;
            const char* name = pdf_to_name(ctx, pdf_array_get(ctx, space, 1));
            if (!name || std::strcmp(name, colorant)) continue;
            out.push_back(objectHash(ctx, space));
        }
        fz_drop_page(ctx, &page->super);
    }
    fz_always(ctx) { if (doc) fz_drop_document(ctx, &doc->super); }
    fz_catch(ctx) { std::fprintf(stderr, "namedSeparationHashes: %s\n", fz_convert_error(ctx, nullptr)); std::exit(1); }
    fz_drop_context(ctx);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// Decoded stream bytes only: the excluded-content identity we require (storage encoding may change on save).
std::string decodedStreamHash(fz_context* ctx, pdf_obj* stream) {
    if (!stream) return {};
    fz_buffer* buf = nullptr;
    std::string out;
    fz_var(buf);
    fz_try(ctx) {
        buf = pdf_load_stream(ctx, stream);
        unsigned char* data = nullptr;
        const size_t len = fz_buffer_storage(ctx, buf, &data);
        out = pexport::Sha256::hashHex(data, len);
    }
    fz_always(ctx) { fz_drop_buffer(ctx, buf); }
    fz_catch(ctx) { out.clear(); }
    return out;
}

std::vector<std::string> separationDefs(fz_context* ctx, pdf_document* doc, int pageIndex) {
    pdf_page* page = pdf_load_page(ctx, doc, pageIndex);
    std::vector<std::string> out;
    pdf_obj* spaces = pdf_dict_get(ctx, pdf_page_resources(ctx, page), PDF_NAME(ColorSpace));
    for (int i = 0; i < pdf_dict_len(ctx, spaces); ++i) {
        pdf_obj* space = pdf_dict_get_val(ctx, spaces, i);
        if (pdf_name_eq(ctx, pdf_array_get(ctx, space, 0), PDF_NAME(Separation)))
            out.push_back(objectHash(ctx, space));
    }
    fz_drop_page(ctx, &page->super);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> extGStateDefs(fz_context* ctx, pdf_document* doc, int pageIndex) {
    pdf_page* page = pdf_load_page(ctx, doc, pageIndex);
    std::vector<std::string> out;
    pdf_obj* states = pdf_dict_get(ctx, pdf_page_resources(ctx, page), PDF_NAME(ExtGState));
    for (int i = 0; i < pdf_dict_len(ctx, states); ++i)
        out.push_back(objectHash(ctx, pdf_dict_get_val(ctx, states, i)));
    fz_drop_page(ctx, &page->super);
    std::sort(out.begin(), out.end());
    return out;
}

struct DocFacts {
    std::vector<std::vector<std::string>> seps;
    std::vector<std::vector<std::string>> states;
    std::vector<std::string> formContents;
    std::vector<std::string> formSeps;
    std::string annot;
};

DocFacts readFacts(const std::string& path) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    CHECK(ctx != nullptr);
    pdf_document* doc = nullptr;
    DocFacts facts;
    fz_var(doc);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path.c_str());
        const int count = pdf_count_pages(ctx, doc);
        for (int i = 0; i < count; ++i) {
            facts.seps.push_back(separationDefs(ctx, doc, i));
            facts.states.push_back(extGStateDefs(ctx, doc, i));
        }
        pdf_page* page = pdf_load_page(ctx, doc, 0);
        pdf_obj* xobjs = pdf_dict_get(ctx, pdf_page_resources(ctx, page), PDF_NAME(XObject));
        for (int i = 0; i < pdf_dict_len(ctx, xobjs); ++i) {
            pdf_obj* x = pdf_dict_get_val(ctx, xobjs, i);
            if (!pdf_name_eq(ctx, pdf_dict_get(ctx, x, PDF_NAME(Subtype)), PDF_NAME(Form))) continue;
            facts.formContents.push_back(decodedStreamHash(ctx, x));
            pdf_obj* spaces = pdf_dict_get(ctx, pdf_dict_get(ctx, x, PDF_NAME(Resources)), PDF_NAME(ColorSpace));
            for (int j = 0; j < pdf_dict_len(ctx, spaces); ++j) {
                pdf_obj* space = pdf_dict_get_val(ctx, spaces, j);
                if (pdf_name_eq(ctx, pdf_array_get(ctx, space, 0), PDF_NAME(Separation)))
                    facts.formSeps.push_back(objectHash(ctx, space));
            }
        }
        std::sort(facts.formContents.begin(), facts.formContents.end());
        std::sort(facts.formSeps.begin(), facts.formSeps.end());
        pdf_annot* annot = pdf_first_annot(ctx, page);
        pdf_obj* ap = annot ? pdf_dict_get(ctx, pdf_annot_obj(ctx, annot), PDF_NAME(AP)) : nullptr;
        facts.annot = decodedStreamHash(ctx, pdf_dict_get(ctx, ap, PDF_NAME(N)));
        fz_drop_page(ctx, &page->super);
    }
    fz_always(ctx) { if (doc) fz_drop_document(ctx, &doc->super); }
    fz_catch(ctx) { std::fprintf(stderr, "readFacts: %s\n", fz_convert_error(ctx, nullptr)); std::exit(1); }
    fz_drop_context(ctx);
    return facts;
}

std::string fileSha(const std::string& path) {
    auto bytes = tt::readFile(path);
    return pexport::Sha256::hashHex(bytes.data(), bytes.size());
}

bool inheritedFormPreserved(const std::string& src, const std::string& out) {
    PdfSeparationEngine beforeEngine, afterEngine;
    std::string error;
    CHECK(beforeEngine.loadDocument(src, &error) && afterEngine.loadDocument(out, &error));
    PageSeparation before, after;
    CHECK(beforeEngine.extractPage(0, 220, &before, &error));
    CHECK(afterEngine.extractPage(0, 220, &after, &error));
    const auto sample = [](const PageSeparation& page, int x, int y) {
        for (const auto& plane : page.planes) {
            if (plane.kind == kInkSpot && plane.name == "OE3A Spot") {
                CHECK(plane.pixels.size() == 220 * 220);
                return static_cast<int>(plane.pixels[(220 - y) * 220 + x]);
            }
        }
        CHECK(false);
        return -1;
    };
    const int directBefore = sample(before, 85, 85);
    const int directAfter = sample(after, 85, 85);
    const int formBefore = sample(before, 145, 85);
    const int formAfter = sample(after, 145, 85);
    std::printf("Shared paint setting: direct plate %d -> %d; excluded Form plate %d -> %d\n",
                directBefore, directAfter, formBefore, formAfter);
    CHECK(directBefore == 255 && directAfter >= 164 && directAfter <= 167);
    CHECK(formBefore == 255);
    return formBefore == formAfter;
}

void comparePlanes(const std::string& src, const std::string& out) {
    PdfSeparationEngine a, b;
    std::string error;
    CHECK(a.loadDocument(src, &error) && b.loadDocument(out, &error));
    for (int p = 0; p < 2; ++p) {
        PageSeparation before, after;
        CHECK(a.extractPage(p, 200, &before, &error) && b.extractPage(p, 200, &after, &error));
        CHECK(before.planes.size() == after.planes.size());
        bool anyChanged = false;
        for (size_t i = 0; i < after.planes.size(); ++i) {
            CHECK(after.planes[i].kind == before.planes[i].kind && after.planes[i].name == before.planes[i].name);
            const bool target = after.planes[i].kind == kInkSpot &&
                                (after.planes[i].name == "OE3A Spot" || after.planes[i].name == "OE3A Stream Spot");
            if (!target) {
                CHECK(after.planes[i].pixels == before.planes[i].pixels);
            } else {
                int changed = 0;
                for (size_t j = 0; j < after.planes[i].pixels.size(); ++j) {
                    if (after.planes[i].pixels[j] == before.planes[i].pixels[j]) continue;
                    ++changed;
                    // Only the authored source-tint rectangles may change (pixel bounds are conservative).
                    const int x = static_cast<int>(j % 200), y = static_cast<int>(j / 200);
                    const bool inside =
                        (x >= 14 && x <= 61 && y >= 141 && y <= 187) ||
                        (p == 0 && after.planes[i].name == "OE3A Stream Spot" &&
                         x >= 14 && x <= 61 && y >= 41 && y <= 86) ||
                        (p == 0 && x >= 61 && x <= 103 && y >= 175 && y <= 187);
                    if (!inside) {
                        std::fprintf(stderr, "OUTSIDE plane=%s page=%d x=%d y=%d before=%d after=%d\n",
                                     after.planes[i].name.c_str(), p + 1, x, y,
                                     before.planes[i].pixels[j], after.planes[i].pixels[j]);
                    }
                    CHECK(inside);
                }
                if (changed) anyChanged = true;
            }
        }
        CHECK(anyChanged);
        const auto plane = [&](const char* name) -> const InkPlane* {
            for (const auto& pl : after.planes) if (pl.name == name) return &pl;
            return nullptr;
        };
        // MediaBox is 220x220 rendered at 200x200: image y is flipped.
        const auto at = [](const InkPlane& pl, int pdfx, int pdfy) {
            const int px = (pdfx * 200 + 110) / 220;
            const int py = 200 - (pdfy * 200 + 110) / 220;
            const size_t idx = static_cast<size_t>(py) * 200 + static_cast<size_t>(px);
            if (idx >= pl.pixels.size()) return -1;
            return static_cast<int>(pl.pixels[idx]);
        };
        const auto* spot = plane("OE3A Spot");
        CHECK(spot != nullptr);
        const int solid = at(*spot, 40, 40);
        const int tint40 = at(*spot, 40, 90);
        const int stroke = at(*spot, 90, 20);
        // Page 0 paints under ca .7 / CA .8; page 1 under the default opaque state.
        const int wantSolid = p == 0 ? 116 : 166;   // .7*.65 vs .65
        const int wantTint40 = p == 0 ? 71 : 102;    // .7*.40 vs .40
        std::printf("page %d OE3A Spot: solid=%d (expected %d), 40%%=%d (expected %d)\n",
                    p + 1, solid, wantSolid, tint40, wantTint40);
        CHECK(std::abs(solid - wantSolid) <= 6);
        CHECK(std::abs(tint40 - wantTint40) <= 6);
        if (p == 0) {
            std::printf("page 1 stroke=%d (expected ~132 under CA .8)\n", stroke);
            CHECK(stroke >= 118 && stroke <= 145);  // .8*.65
            const auto* streamSpot = plane("OE3A Stream Spot");
            CHECK(streamSpot != nullptr);
            const int streamSolid = at(*streamSpot, 40, 150);
            std::printf("page 1 OE3A Stream Spot centre=%d (expected ~128 after 50%%)\n", streamSolid);
            CHECK(streamSolid >= 121 && streamSolid <= 135);
        }
        // Page 2 also paints the ambiguous same-name definition at 100%; it must stay untouched.
        if (p == 1) {
            const int shadow = at(*spot, 150, 150);
            std::printf("page 2 same-name shadow definition centre=%d (expected 255, unchanged)\n", shadow);
            CHECK(shadow >= 250);
        }
        std::printf("page %d: process planes and all non-target spot pixels unchanged\n", p + 1);
    }
}

}  // namespace oe3a

int main(int argc, char** argv) {
    using namespace oe3a;
    if (argc == 2 && std::strcmp(argv[1], "--stage-a1") == 0) return runFormIsolationMatrix();
    if (argc == 2 && std::strcmp(argv[1], "--production-form-gate") == 0) return runProductionFormGate();
    if (argc == 2 && std::strcmp(argv[1], "--oe3b-fonts") == 0) return runOe3bFontFeasibility();
    if (argc == 2 && std::strcmp(argv[1], "--oe3b-production") == 0) return runOe3bFontFeasibility(true);
    const bool inheritedFormPaint = argc == 2 && std::strcmp(argv[1], "--inherited-form") == 0;
    CHECK(argc == 1 || inheritedFormPaint);
    if (!PdfSeparationEngine::isMupdfLinked()) {
        std::puts("OE-3A Stage A skipped: MuPDF not linked.");
        return 0;
    }
    const auto dir = fs::temp_directory_path() / ("oe3a-stage-a-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    const auto src = (dir / "source.pdf").u8string();
    const auto out = (dir / "result.pdf").u8string();
    const auto fixture = makeFixture(inheritedFormPaint);
    {
        std::ofstream f(fs::u8path(src), std::ios::binary);
        f << fixture.pdf;
        CHECK(f.good());
    }
    const std::string sourceSha = fileSha(src);

    // Exact structural qualification: the same colorant name also appears with a different
    // tint transform on this page, so a name-only rule would be ambiguous.
    const auto spotHashes = namedSeparationHashes(src, 1, "OE3A Spot");
    CHECK(spotHashes.size() == 2);
    const std::string s1Hash = resourceSeparationHash(src, 0, "S1");
    const std::string s2Hash = resourceSeparationHash(src, 0, "S2");
    const std::string s3Hash = resourceSeparationHash(src, 1, "S3");
    CHECK(s1Hash != s3Hash);
    CHECK(s1Hash == spotHashes[0] || s1Hash == spotHashes[1]);
    std::printf("ambiguous same-name definitions detected (%zu); rules are qualified by exact definition hash\n",
                spotHashes.size());

    std::vector<Rule> rules{{"OE3A Spot", s1Hash, 1.f, .65f}, {"OE3A Stream Spot", s2Hash, 1.f, .5f}};
    int replaced = 0;
    std::string error;
    const auto started = std::chrono::steady_clock::now();
    CHECK(runFilter(src, out, rules, &replaced, &error));
    CHECK(replaced == (inheritedFormPaint ? 5 : 4));
    CHECK(fs::exists(fs::u8path(out)));
    CHECK(fileSha(src) == sourceSha);
    std::printf("filtered %d page-content tint settings in %.2f ms\n", replaced,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    std::printf("source PDF unchanged (sha256 %s)\n", sourceSha.substr(0, 16).c_str());

    const auto before = readFacts(src);
    const auto after = readFacts(out);
    CHECK(before.seps == after.seps);
    CHECK(before.states == after.states);
    CHECK(!before.formContents.empty() && before.formContents == after.formContents);
    CHECK(before.formSeps == after.formSeps);
    CHECK(!before.annot.empty() && before.annot == after.annot);
    std::puts("Separation and ExtGState definitions, decoded Form and annotation streams unchanged.");

    bool formPreserved = true;
    if (inheritedFormPaint) {
        formPreserved = inheritedFormPreserved(src, out);
    } else {
        PdfSeparationEngine se;
        CHECK(se.loadDocument(out, &error));
        for (int p = 0; p < 2; ++p) {
            PageObjects objects;
            CHECK(se.scanObjects(p, &objects, &error));
            int spots1 = 0, spots2 = 0;
            for (const auto& o : objects.objects) {
                for (const ObjColor* c : {&o.fill, &o.stroke}) {
                    if (!c->present) continue;
                    if (c->kind == ColorSpaceKind::Separation && !c->colorants.empty()) {
                        if (c->colorants[0] == "OE3A Spot" && std::fabs(c->comps[0] - .65f) < 1e-6f) ++spots1;
                        if (c->colorants[0] == "OE3A Stream Spot" && std::fabs(c->comps[0] - .5f) < 1e-6f) ++spots2;
                    }
                }
            }
            // Page 1 has one fill; page 0 has a fill and a stroke of the same qualified spot.
            CHECK(p == 0 ? spots1 >= 2 : spots1 >= 1);
            if (p == 0) CHECK(spots2 >= 1);
            std::printf("page %d reopened: %d target spot tint(s), %d stream-spot tint(s)\n", p + 1, spots1, spots2);
            std::fflush(stdout);
        }
        comparePlanes(src, out);
    }
    CHECK(fileSha(src) == sourceSha);

    std::vector<fs::path> leftovers;
    for (const auto& e : fs::directory_iterator(dir)) leftovers.push_back(e.path());
    for (const auto& path : leftovers) {
        std::error_code ec;
        fs::remove(path, ec);
        CHECK(!ec);
    }
    {
        std::error_code ec;
        fs::remove(dir, ec);
        CHECK(!ec);
    }
    if (!formPreserved) {
        std::puts("OE-3A STAGE A FAIL: excluded Form paint changed.");
        return 1;
    }
    std::puts("OE-3A Stage A fixture passed.");
    return 0;
}
