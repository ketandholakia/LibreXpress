#include "SpotTintReplacement.h"

#include "MupdfContext.h"
#include "export/Sha256.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#endif

namespace pdffix {
namespace {

bool unit(float value) {
    return std::isfinite(value) && value >= 0.f && value <= 1.f;
}

#if PDFFIX_HAVE_MUPDF
// These limits are on the admitted resource graph, not on PDF xref numbers.
constexpr int maxDictionaryKeys = 32;
constexpr int maxObjectDepth = 12;
constexpr int maxSampleBytes = 65536;

void fingerprintObject(fz_context* ctx, pdf_obj* obj, pexport::Sha256& hash, int depth, int* budget,
                       bool fontGraph = false) {
    if (depth > maxObjectDepth || --*budget < 0)
        fz_throw(ctx, FZ_ERROR_LIMIT, "A colour or graphics-state resource is too complex.");
    const auto scalar = [&hash](const auto& value) { hash.update(&value, sizeof(value)); };
    const auto text = [&hash, &scalar](const char* value) {
        const size_t length = std::strlen(value);
        scalar(length);
        hash.update(value, length);
    };
    if (fontGraph && pdf_is_string(ctx, obj)) {
        scalar('t');
        const size_t length = pdf_to_str_len(ctx, obj);
        scalar(length);
        hash.update(pdf_to_str_buf(ctx, obj), length);
    } else if (fontGraph && pdf_is_null(ctx, obj)) {
        scalar('z');
    } else if (pdf_is_name(ctx, obj)) {
        scalar('n');
        text(pdf_to_name(ctx, obj));
    } else if (pdf_is_bool(ctx, obj)) {
        scalar('b');
        scalar(pdf_to_bool(ctx, obj));
    } else if (pdf_is_number(ctx, obj)) {
        if (pdf_is_int(ctx, obj)) {
            scalar('i');
            scalar(pdf_to_int64(ctx, obj));
        } else {
            const float value = pdf_to_real(ctx, obj);
            if (!std::isfinite(value)) fz_throw(ctx, FZ_ERROR_FORMAT, "Nonfinite resource number.");
            scalar('r');
            scalar(value);
        }
    } else if (pdf_is_array(ctx, obj)) {
        scalar('a');
        const int count = pdf_array_len(ctx, obj);
        scalar(count);
        for (int i = 0; i < count; ++i)
            fingerprintObject(ctx, pdf_array_get(ctx, obj, i), hash, depth + 1, budget, fontGraph);
    } else if (pdf_is_dict(ctx, obj)) {
        const bool stream = pdf_is_stream(ctx, obj);
        scalar(stream ? 's' : 'd');
        const int count = pdf_dict_len(ctx, obj);
        if (count > maxDictionaryKeys)
            fz_throw(ctx, FZ_ERROR_LIMIT, "A colour or graphics-state dictionary is too large.");
        int ordered[maxDictionaryKeys];
        int size = 0;
        for (int i = 0; i < count; ++i) {
            const auto* key = pdf_to_name(ctx, pdf_dict_get_key(ctx, obj, i));
            // Encoding may change on save. The decoded bytes are included below.
            if (stream && (!std::strcmp(key, "Length") || !std::strcmp(key, "Filter") ||
                           !std::strcmp(key, "DecodeParms") || !std::strcmp(key, "DL"))) continue;
            ordered[size++] = i;
        }
        std::sort(ordered, ordered + size, [&](int a, int b) {
            return std::strcmp(pdf_to_name(ctx, pdf_dict_get_key(ctx, obj, a)),
                               pdf_to_name(ctx, pdf_dict_get_key(ctx, obj, b))) < 0;
        });
        scalar(size);
        for (int i = 0; i < size; ++i) {
            text(pdf_to_name(ctx, pdf_dict_get_key(ctx, obj, ordered[i])));
            fingerprintObject(ctx, pdf_dict_get_val(ctx, obj, ordered[i]), hash, depth + 1, budget, fontGraph);
        }
        if (stream) {
            fz_stream* input = pdf_open_stream(ctx, obj);
            fz_try(ctx) {
                unsigned char buffer[4096];
                int total = 0;
                while (const size_t bytes = fz_read(ctx, input, buffer, sizeof(buffer))) {
                    total += static_cast<int>(bytes);
                    if (total > (fontGraph ? 16 * 1024 * 1024 : maxSampleBytes))
                        fz_throw(ctx, FZ_ERROR_LIMIT, "A tint transform stream is too large.");
                    hash.update(buffer, bytes);
                }
                scalar(total);
            }
            fz_always(ctx) { fz_drop_stream(ctx, input); }
            fz_catch(ctx) { fz_rethrow(ctx); }
        }
    } else {
        fz_throw(ctx, FZ_ERROR_FORMAT, "Unresolved or unsupported value in a colour or graphics-state resource.");
    }
}

bool numberArray(fz_context* ctx, pdf_obj* array, int length) {
    if (pdf_array_len(ctx, array) != length) return false;
    for (int i = 0; i < length; ++i)
        if (!pdf_is_number(ctx, pdf_array_get(ctx, array, i)) ||
            !std::isfinite(pdf_array_get_real(ctx, array, i))) return false;
    return true;
}

void checkFunction(fz_context* ctx, pdf_obj* function) {
    auto* type = pdf_dict_get(ctx, function, PDF_NAME(FunctionType));
    auto* domain = pdf_dict_get(ctx, function, PDF_NAME(Domain));
    if (!pdf_is_int(ctx, type) || !numberArray(ctx, domain, 2) ||
        pdf_array_get_real(ctx, domain, 0) != 0.f || pdf_array_get_real(ctx, domain, 1) != 1.f)
        fz_throw(ctx, FZ_ERROR_ARGUMENT, "Unsupported Separation tint function domain or type.");
    const int functionType = pdf_to_int(ctx, type);
    auto* range = pdf_dict_get(ctx, function, PDF_NAME(Range));
    for (int i = 0; i < pdf_dict_len(ctx, function); ++i) {
        auto* key = pdf_dict_get_key(ctx, function, i);
        if (pdf_name_eq(ctx, key, PDF_NAME(FunctionType)) || pdf_name_eq(ctx, key, PDF_NAME(Domain)) ||
            pdf_name_eq(ctx, key, PDF_NAME(Range))) continue;
        const bool known = functionType == 2
            ? pdf_name_eq(ctx, key, PDF_NAME(C0)) || pdf_name_eq(ctx, key, PDF_NAME(C1)) || pdf_name_eq(ctx, key, PDF_NAME(N))
            : pdf_name_eq(ctx, key, PDF_NAME(Size)) || pdf_name_eq(ctx, key, PDF_NAME(BitsPerSample)) ||
              pdf_name_eq(ctx, key, PDF_NAME(Encode)) || pdf_name_eq(ctx, key, PDF_NAME(Decode)) ||
              pdf_name_eq(ctx, key, PDF_NAME(Order)) || pdf_name_eq(ctx, key, PDF_NAME(Length)) ||
              pdf_name_eq(ctx, key, PDF_NAME(Filter));
        if (!known) fz_throw(ctx, FZ_ERROR_ARGUMENT, "Unsupported /%s in the Separation tint transform.", pdf_to_name(ctx, key));
    }
    if (functionType == 2 && !pdf_is_stream(ctx, function)) {
        auto* exponent = pdf_dict_get(ctx, function, PDF_NAME(N));
        if (pdf_is_number(ctx, exponent) && std::isfinite(pdf_to_real(ctx, exponent)) &&
            pdf_to_real(ctx, exponent) > 0 &&
            numberArray(ctx, pdf_dict_get(ctx, function, PDF_NAME(C0)), 4) &&
            numberArray(ctx, pdf_dict_get(ctx, function, PDF_NAME(C1)), 4) &&
            (!range || numberArray(ctx, range, 8))) return;
    } else if (functionType == 0 && pdf_is_stream(ctx, function) && numberArray(ctx, range, 8)) {
        auto* size = pdf_dict_get(ctx, function, PDF_NAME(Size));
        auto* bits = pdf_dict_get(ctx, function, PDF_NAME(BitsPerSample));
        const int samples = pdf_array_get_int(ctx, size, 0);
        const int bps = pdf_to_int(ctx, bits);
        auto* encode = pdf_dict_get(ctx, function, PDF_NAME(Encode));
        auto* decode = pdf_dict_get(ctx, function, PDF_NAME(Decode));
        auto* order = pdf_dict_get(ctx, function, PDF_NAME(Order));
        auto* filter = pdf_dict_get(ctx, function, PDF_NAME(Filter));
        auto* length = pdf_dict_get(ctx, function, PDF_NAME(Length));
        if (pdf_array_len(ctx, size) == 1 && pdf_is_int(ctx, pdf_array_get(ctx, size, 0)) &&
            samples >= 2 && samples <= 4096 && pdf_is_int(ctx, bits) && (bps == 8 || bps == 16) &&
            (!encode || numberArray(ctx, encode, 2)) && (!decode || numberArray(ctx, decode, 8)) &&
            (!order || (pdf_is_int(ctx, order) && pdf_to_int(ctx, order) == 1)) &&
            (!filter || pdf_name_eq(ctx, filter, PDF_NAME(FlateDecode))) &&
            pdf_is_int(ctx, length) && pdf_to_int64(ctx, length) > 0) {
            fz_stream* input = pdf_open_stream(ctx, function);
            bool complete = false;
            fz_try(ctx) {
                unsigned char buffer[4096];
                int remaining = samples * 4 * (bps / 8);
                while (remaining) {
                    const size_t amount = std::min<int>(remaining, sizeof(buffer));
                    if (fz_read(ctx, input, buffer, amount) != amount) break;
                    remaining -= static_cast<int>(amount);
                }
                complete = remaining == 0 && fz_read_byte(ctx, input) == EOF;
            }
            fz_always(ctx) { fz_drop_stream(ctx, input); }
            fz_catch(ctx) { fz_rethrow(ctx); }
            if (complete) return;
        }
    }
    fz_throw(ctx, FZ_ERROR_ARGUMENT, "Unsupported or incomplete Separation tint transform (qualified Type 2 or sampled Type 0 required).");
}

struct DocumentAudit {
    SpotTintEligibility qualification;
    std::vector<std::vector<std::string>> states;
    std::vector<std::vector<std::string>> spaces;
    std::vector<std::vector<std::string>> stateUses;
    std::vector<std::vector<std::string>> fonts;
    std::vector<std::string> text;
    size_t settings = 0;
};

bool addDefinition(DocumentAudit* audit, const char* name, pexport::Sha256& digest) noexcept {
    try {
        const auto id = digest.hexDigest();
        const auto pos = audit->qualification.inks.try_emplace(name, SpotTintEligibility::Ink{id, {}});
        audit->spaces.back().push_back(id);
        return pos.first->second.definition == id;
    } catch (...) { return false; }
}

bool addState(DocumentAudit* audit, pexport::Sha256& digest) noexcept {
    try {
        audit->states.back().push_back(digest.hexDigest());
        return true;
    } catch (...) { return false; }
}

bool addPage(DocumentAudit* audit) noexcept {
    try {
        audit->states.emplace_back();
        audit->spaces.emplace_back();
        audit->stateUses.emplace_back();
        audit->fonts.emplace_back();
        audit->text.emplace_back();
        return true;
    } catch (...) { return false; }
}

void requireDict(fz_context* ctx, pdf_obj* object, const char* description) {
    if (object && !pdf_is_dict(ctx, object))
        fz_throw(ctx, FZ_ERROR_FORMAT, "Malformed or unresolved %s.", description);
}

void checkFont(fz_context* ctx, pdf_document* doc, pdf_obj* resources, pdf_obj* font, const char* alias) {
    auto* subtype = pdf_dict_get(ctx, font, PDF_NAME(Subtype));
    const char* kind = pdf_is_name(ctx, subtype) ? pdf_to_name(ctx, subtype) : "missing";
    if (!pdf_is_dict(ctx, font) || pdf_is_stream(ctx, font) ||
        !pdf_name_eq(ctx, pdf_dict_get(ctx, font, PDF_NAME(Type)), PDF_NAME(Font)))
        fz_throw(ctx, FZ_ERROR_ARGUMENT, "Font /%s (%s): malformed or unresolved font dictionary.", alias, kind);
    if (pdf_name_eq(ctx, subtype, PDF_NAME(Type3)))
        fz_throw(ctx, FZ_ERROR_ARGUMENT, "Font /%s (Type3): glyph programs may inherit changed colour state; Type 3 is not qualified.", alias);
    auto* programFont = font;
    if (pdf_name_eq(ctx, subtype, PDF_NAME(Type0))) {
        auto* descendants = pdf_dict_get(ctx, font, PDF_NAME(DescendantFonts));
        programFont = pdf_array_get(ctx, descendants, 0);
        if (!pdf_name_eq(ctx, pdf_dict_get(ctx, font, PDF_NAME(Encoding)), PDF_NAME(Identity_H)) ||
            pdf_array_len(ctx, descendants) != 1 ||
            !pdf_name_eq(ctx, pdf_dict_get(ctx, programFont, PDF_NAME(Subtype)), PDF_NAME(CIDFontType2)))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Font /%s (Type0): qualified Identity-H / CIDFontType2 descendant required.", alias);
    } else if (pdf_name_eq(ctx, subtype, PDF_NAME(Type1))) {
        const char* base = pdf_to_name(ctx, pdf_dict_get(ctx, font, PDF_NAME(BaseFont)));
        const char* standard[] = {"Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique",
            "Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic", "Courier", "Courier-Bold",
            "Courier-Oblique", "Courier-BoldOblique", "Symbol", "ZapfDingbats"};
        if (std::none_of(std::begin(standard), std::end(standard), [&](const char* name) { return !std::strcmp(name, base); }))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Font /%s (Type1): only standard base-14 Type 1 fonts are qualified.", alias);
    } else if (!pdf_name_eq(ctx, subtype, PDF_NAME(TrueType))) {
        fz_throw(ctx, FZ_ERROR_ARGUMENT, "Font /%s (%s): unqualified font subtype.", alias, kind);
    }
    if (!pdf_name_eq(ctx, subtype, PDF_NAME(Type1)) &&
        !pdf_is_stream(ctx, pdf_dict_getp(ctx, programFont, "FontDescriptor/FontFile2")))
        fz_throw(ctx, FZ_ERROR_ARGUMENT, "Font /%s (%s): embedded TrueType FontFile2 is missing or unresolved.", alias, kind);
    // Font programs are not PDF content streams for these admitted subtypes.
    // Reject executable resources hidden behind nonstandard font dictionary entries.
    for (auto* object : {font, programFont, pdf_dict_get(ctx, programFont, PDF_NAME(FontDescriptor))})
        if (pdf_dict_get(ctx, object, PDF_NAME(Resources)) || pdf_dict_get(ctx, object, PDF_NAME(CharProcs)))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Font /%s (%s): unexpected glyph resources or CharProcs.", alias, kind);
    pdf_resource_stack stack{};
    stack.resources = resources;
    pdf_font_desc* loaded = nullptr;
    fz_try(ctx) { loaded = pdf_load_font(ctx, doc, &stack, font); }
    fz_catch(ctx) {
        fz_throw(ctx, FZ_ERROR_ARGUMENT, "Font /%s (%s): loading failed: %s", alias, kind, fz_convert_error(ctx, nullptr));
    }
    const bool ok = loaded && loaded->font && !fz_font_t3_procs(ctx, loaded->font);
    pdf_drop_font(ctx, loaded);
    if (!ok) fz_throw(ctx, FZ_ERROR_ARGUMENT, "Font /%s (%s): font loading did not resolve an ordinary font.", alias, kind);
}

void checkResources(fz_context* ctx, pdf_document* doc, pdf_obj* resources, DocumentAudit* audit) {
    requireDict(ctx, resources, "page resources");
    auto* objects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
    requireDict(ctx, objects, "XObject resources");
    for (int i = 0; i < pdf_dict_len(ctx, objects); ++i)
        if (pdf_name_eq(ctx, pdf_dict_get(ctx, pdf_dict_get_val(ctx, objects, i), PDF_NAME(Subtype)), PDF_NAME(Form)))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Form XObject /%s may inherit page paint.",
                     pdf_to_name(ctx, pdf_dict_get_key(ctx, objects, i)));
    for (int i = 0; i < pdf_dict_len(ctx, resources); ++i) {
        auto* key = pdf_dict_get_key(ctx, resources, i);
        if (!pdf_name_eq(ctx, key, PDF_NAME(Font)) &&
            !pdf_name_eq(ctx, key, PDF_NAME(ColorSpace)) && !pdf_name_eq(ctx, key, PDF_NAME(ExtGState)) &&
            !pdf_name_eq(ctx, key, PDF_NAME(ProcSet)))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Unsupported /%s resource in the Form-free vector profile.", pdf_to_name(ctx, key));
    }
    auto* fonts = pdf_dict_get(ctx, resources, PDF_NAME(Font));
    requireDict(ctx, fonts, "Font resources");
    for (int i = 0; i < pdf_dict_len(ctx, fonts); ++i) {
        auto* font = pdf_dict_get_val(ctx, fonts, i);
        const char* alias = pdf_to_name(ctx, pdf_dict_get_key(ctx, fonts, i));
        checkFont(ctx, doc, resources, font, alias);
        pexport::Sha256 hash;
        int budget = 262144;
        fingerprintObject(ctx, font, hash, 0, &budget, true);
        try {
            audit->fonts.back().push_back(hash.hexDigest());
        } catch (...) { fz_throw(ctx, FZ_ERROR_LIMIT, "Font resource inspection could not be recorded."); }
    }
    auto* spaces = pdf_dict_get(ctx, resources, PDF_NAME(ColorSpace));
    requireDict(ctx, spaces, "ColorSpace resources");
    auto* procSet = pdf_dict_get(ctx, resources, PDF_NAME(ProcSet));
    if (procSet && !pdf_is_array(ctx, procSet)) fz_throw(ctx, FZ_ERROR_FORMAT, "Malformed ProcSet resource.");
    for (int i = 0; i < pdf_array_len(ctx, procSet); ++i)
        if (!pdf_is_name(ctx, pdf_array_get(ctx, procSet, i)))
            fz_throw(ctx, FZ_ERROR_FORMAT, "Malformed ProcSet entry.");
    for (int i = 0; i < pdf_dict_len(ctx, spaces); ++i) {
        auto* key = pdf_dict_get_key(ctx, spaces, i);
        auto* space = pdf_dict_get_val(ctx, spaces, i);
        auto* name = pdf_array_get(ctx, space, 1);
        if (pdf_name_eq(ctx, key, PDF_NAME(DefaultCMYK)) || pdf_name_eq(ctx, key, PDF_NAME(DefaultGray)) ||
            pdf_name_eq(ctx, key, PDF_NAME(DefaultRGB)) || pdf_array_len(ctx, space) != 4 ||
            !pdf_name_eq(ctx, pdf_array_get(ctx, space, 0), PDF_NAME(Separation)) ||
            !pdf_is_name(ctx, name) || pdf_name_eq(ctx, name, PDF_NAME(All)) || pdf_name_eq(ctx, name, PDF_NAME(None)) ||
            !pdf_name_eq(ctx, pdf_array_get(ctx, space, 2), PDF_NAME(DeviceCMYK)))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Unsupported colour space /%s in the Form-free vector profile.", pdf_to_name(ctx, key));
        checkFunction(ctx, pdf_array_get(ctx, space, 3));
        pexport::Sha256 hash;
        int budget = 4096;
        fingerprintObject(ctx, space, hash, 0, &budget);
        if (!addDefinition(audit, pdf_to_name(ctx, name), hash))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Ambiguous Separation definition for /%s.", pdf_to_name(ctx, name));
        fz_colorspace* loaded = pdf_load_colorspace(ctx, space);
        const bool valid = loaded && fz_colorspace_type(ctx, loaded) == FZ_COLORSPACE_SEPARATION &&
                           fz_colorspace_n(ctx, loaded) == 1;
        fz_drop_colorspace(ctx, loaded);
        if (!valid) fz_throw(ctx, FZ_ERROR_FORMAT, "Separation /%s could not be resolved.", pdf_to_name(ctx, name));
    }
    auto* states = pdf_dict_get(ctx, resources, PDF_NAME(ExtGState));
    requireDict(ctx, states, "ExtGState resources");
    for (int i = 0; i < pdf_dict_len(ctx, states); ++i) {
        auto* state = pdf_dict_get_val(ctx, states, i);
        if (!pdf_is_dict(ctx, state) || pdf_is_stream(ctx, state))
            fz_throw(ctx, FZ_ERROR_FORMAT, "Malformed or unresolved graphics state.");
        for (int j = 0; j < pdf_dict_len(ctx, state); ++j) {
            auto* key = pdf_dict_get_key(ctx, state, j);
            auto* value = pdf_dict_get_val(ctx, state, j);
            const bool valid =
                (pdf_name_eq(ctx, key, PDF_NAME(Type)) && pdf_name_eq(ctx, value, PDF_NAME(ExtGState))) ||
                ((pdf_name_eq(ctx, key, PDF_NAME(OP)) || pdf_name_eq(ctx, key, PDF_NAME(op))) && pdf_is_bool(ctx, value)) ||
                (pdf_name_eq(ctx, key, PDF_NAME(OPM)) && pdf_is_int(ctx, value) &&
                    (pdf_to_int(ctx, value) == 0 || pdf_to_int(ctx, value) == 1)) ||
                ((pdf_name_eq(ctx, key, PDF_NAME(ca)) || pdf_name_eq(ctx, key, PDF_NAME(CA))) &&
                    pdf_is_number(ctx, value) && unit(pdf_to_real(ctx, value))) ||
                (pdf_name_eq(ctx, key, PDF_NAME(BM)) &&
                    (pdf_name_eq(ctx, value, PDF_NAME(Normal)) || pdf_name_eq(ctx, value, PDF_NAME(Multiply))));
            if (!valid) fz_throw(ctx, FZ_ERROR_ARGUMENT, "Unsupported or malformed /%s graphics-state setting.", pdf_to_name(ctx, key));
        }
        pexport::Sha256 hash;
        int budget = 4096;
        fingerprintObject(ctx, state, hash, 0, &budget);
        if (!addState(audit, hash)) fz_throw(ctx, FZ_ERROR_LIMIT, "Could not record graphics-state definitions.");
    }
}

struct PaintSpace {
    const char* spotName = nullptr;
    int count = 1;  // initial DeviceGray
    bool implicit = false;
};

struct AuditProcessor {
    pdf_processor super;
    DocumentAudit* audit;
    struct State { PaintSpace fill; PaintSpace stroke; int render = 0; bool font = false; } stack[64];
    int depth;
    const char* issue;
    bool inText;
};

template<typename... Args>
void textEvent(AuditProcessor& p, char op, const Args&... values) noexcept {
    try {
        auto& out = p.audit->text.back();
        out += op;
        (out.append(reinterpret_cast<const char*>(&values), sizeof(values)), ...);
    } catch (...) { p.issue = "Text inspection could not be completed."; }
}

void textPaint(fz_context* ctx, pdf_processor* proc) {
    auto& p = *reinterpret_cast<AuditProcessor*>(proc);
    if (!p.inText || !p.stack[p.depth].font) p.issue = "Text paint without a qualified font and balanced BT/ET.";
    const int mode = p.stack[p.depth].render;
    if (mode == 0 || mode == 2 || mode == 4 || mode == 6) {
        if (p.stack[p.depth].fill.implicit) p.issue = "Text fill consumes an implicit Separation tint.";
    }
    if (mode == 1 || mode == 2 || mode == 5 || mode == 6) {
        if (p.stack[p.depth].stroke.implicit) p.issue = "Text stroke consumes an implicit Separation tint.";
    }
    (void)ctx;
}

void textString(fz_context* ctx, pdf_processor* proc, char* str, size_t length) {
    auto& p = *reinterpret_cast<AuditProcessor*>(proc);
    textPaint(ctx, proc);
    textEvent(p, 'j', length);
    try { p.audit->text.back().append(str, length); }
    catch (...) { p.issue = "Text string inspection could not be completed."; }
}

template<char Op>
void textValue(fz_context*, pdf_processor* proc, float value) {
    auto& p = *reinterpret_cast<AuditProcessor*>(proc);
    if (!std::isfinite(value)) p.issue = "Nonfinite text-state operand.";
    textEvent(p, Op, value);
}

template<char Op>
void textPosition(fz_context*, pdf_processor* proc, float x, float y) {
    auto& p = *reinterpret_cast<AuditProcessor*>(proc);
    if (!std::isfinite(x) || !std::isfinite(y)) p.issue = "Nonfinite text position.";
    textEvent(p, Op, x, y);
}

void observeState(fz_context* ctx, pdf_processor* processor, const char*, pdf_obj* object) {
    auto* audit = reinterpret_cast<AuditProcessor*>(processor)->audit;
    pexport::Sha256 hash;
    int budget = 4096;
    fingerprintObject(ctx, object, hash, 0, &budget);
    try {
        audit->stateUses.back().push_back(hash.hexDigest());
    } catch (...) {
        reinterpret_cast<AuditProcessor*>(processor)->issue = "Graphics-state use could not be recorded.";
    }
}

AuditProcessor& reader(pdf_processor* processor) {
    return *reinterpret_cast<AuditProcessor*>(processor);
}

template<bool Stroke> PaintSpace& paint(AuditProcessor& p) {
    if constexpr (Stroke) return p.stack[p.depth].stroke;
    return p.stack[p.depth].fill;
}

template<bool Stroke>
void selectSpace(fz_context* ctx, pdf_processor* processor, const char* alias, fz_colorspace* cs) {
    auto& p = reader(processor);
    auto& selected = paint<Stroke>(p);
    if (p.issue) return;
    if (cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_SEPARATION && fz_colorspace_n(ctx, cs) == 1) {
        pdf_obj* def = pdf_lookup_resource(ctx, processor->rstack, PDF_NAME(ColorSpace), alias);
        auto* name = pdf_array_get(ctx, def, 1);
        if (!pdf_name_eq(ctx, pdf_array_get(ctx, def, 0), PDF_NAME(Separation)) || !pdf_is_name(ctx, name)) {
            p.issue = "Unresolved Separation colour selection.";
            return;
        }
        // The resource dictionary owns this PDF name for the entire page pass.
        selected = {pdf_to_name(ctx, name), 1, true};
    } else if (cs && (cs == fz_device_gray(ctx) || cs == fz_device_rgb(ctx) || cs == fz_device_cmyk(ctx))) {
        selected = {nullptr, fz_colorspace_n(ctx, cs), false};
    } else {
        p.issue = "Unsupported colour selection in page content.";
    }
}

template<bool Stroke>
void readComponents(fz_context*, pdf_processor* processor, int count, float* operands) {
    auto& p = reader(processor);
    auto& selected = paint<Stroke>(p);
    if (p.issue) return;
    if (count != selected.count || !std::all_of(operands, operands + count, unit)) {
        p.issue = "Malformed or out-of-range page colour operands.";
    } else if (selected.spotName) {
        try {
            auto it = p.audit->qualification.inks.find(selected.spotName);
            if (it == p.audit->qualification.inks.end() || ++p.audit->settings > 1000000) {
                p.issue = "Separation settings could not be fully inspected.";
                return;
            }
            it->second.explicitTints.push_back(operands[0]);
            selected.implicit = false;
        } catch (...) { p.issue = "Separation settings could not be fully inspected."; }
    }
}

template<bool Stroke, typename... Components>
void devicePaint(fz_context* ctx, pdf_processor* processor, Components... components) {
    float values[]{components...};
    paint<Stroke>(reader(processor)) = {nullptr, sizeof...(components), false};
    readComponents<Stroke>(ctx, processor, sizeof...(components), values);
}

template<bool Fill, bool Stroke>
void pathPaint(fz_context*, pdf_processor* processor) {
    auto& p = reader(processor);
    if (!p.issue && ((Fill && paint<false>(p).implicit) || (Stroke && paint<true>(p).implicit)))
        p.issue = "A Separation path uses an implicit tint; an explicit tint setting is required.";
}

template<typename... Args>
void rejectOperator(fz_context*, pdf_processor* processor, Args...) {
    reader(processor).issue = "Unsupported text, marked content, image, pattern or auxiliary operator.";
}

AuditProcessor* makeAuditProcessor(fz_context* ctx, DocumentAudit* audit) {
    auto* proc = static_cast<AuditProcessor*>(pdf_new_processor(ctx, sizeof(AuditProcessor)));
    proc->audit = audit;
    proc->stack[0] = {};
    auto& op = proc->super;
    op.op_q = [](fz_context*, pdf_processor* processor) {
        auto& p = reader(processor);
        if (p.depth == 63) p.issue = "Graphics-state nesting limit exceeded.";
        else { p.stack[p.depth + 1] = p.stack[p.depth]; ++p.depth; }
    };
    op.op_Q = [](fz_context*, pdf_processor* processor) {
        auto& p = reader(processor);
        if (p.depth == 0) p.issue = "Unbalanced graphics-state restore.";
        else --p.depth;
    };
    op.op_cs = selectSpace<false>;
    op.op_CS = selectSpace<true>;
    op.op_gs_begin = observeState;
    op.op_sc_color = readComponents<false>;
    op.op_SC_color = readComponents<true>;
    op.op_g = devicePaint<false, float>;
    op.op_G = devicePaint<true, float>;
    op.op_rg = devicePaint<false, float, float, float>;
    op.op_RG = devicePaint<true, float, float, float>;
    op.op_k = devicePaint<false, float, float, float, float>;
    op.op_K = devicePaint<true, float, float, float, float>;
    op.op_f = op.op_F = op.op_fstar = pathPaint<true, false>;
    op.op_S = op.op_s = pathPaint<false, true>;
    op.op_B = op.op_Bstar = op.op_b = op.op_bstar = pathPaint<true, true>;
    op.op_BI = rejectOperator<fz_image*, const char*>;
    op.op_Do_form = rejectOperator<const char*, pdf_obj*>;
    op.op_Do_image = rejectOperator<const char*, fz_image*>;
    op.op_sh = rejectOperator<const char*, fz_shade*>;
    op.op_BT = [](fz_context*, pdf_processor* proc) {
        auto& p = reader(proc);
        if (p.inText) p.issue = "Nested BT text object.";
        p.inText = true;
        textEvent(p, '[');
    };
    op.op_ET = [](fz_context*, pdf_processor* proc) {
        auto& p = reader(proc);
        if (!p.inText) p.issue = "ET without BT text object.";
        p.inText = false;
        textEvent(p, ']');
    };
    op.op_Tf = [](fz_context* ctx, pdf_processor* proc, const char* alias, pdf_font_desc* font, float size) {
        auto& p = reader(proc);
        auto* fonts = pdf_lookup_resource(ctx, proc->rstack, PDF_NAME(Font), alias);
        if (!font || !font->font || !fonts || fz_font_t3_procs(ctx, font->font) || !std::isfinite(size))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Font /%s (Tf): unresolved or unqualified font selection.", alias);
        p.stack[p.depth].font = true;
        textEvent(p, 'f', size);
        pexport::Sha256 hash;
        int budget = 262144;
        fingerprintObject(ctx, fonts, hash, 0, &budget, true);
        try { p.audit->text.back() += hash.hexDigest(); }
        catch (...) { p.issue = "Font selection inspection could not be completed."; }
    };
    op.op_Tr = [](fz_context*, pdf_processor* proc, int mode) {
        auto& p = reader(proc);
        if (mode < 0 || mode > 7) p.issue = "Unqualified text rendering mode.";
        p.stack[p.depth].render = mode;
        textEvent(p, 'r', mode);
    };
    op.op_Tc = textValue<'c'>; op.op_Tw = textValue<'w'>; op.op_Tz = textValue<'z'>;
    op.op_TL = textValue<'l'>; op.op_Ts = textValue<'s'>;
    op.op_Td = textPosition<'d'>; op.op_TD = textPosition<'D'>;
    op.op_Tstar = [](fz_context*, pdf_processor* proc) { textEvent(reader(proc), '*'); };
    op.op_Tm = [](fz_context*, pdf_processor* proc, float a, float b, float c, float d, float e, float f) {
        for (float value : {a,b,c,d,e,f})
            if (!std::isfinite(value)) reader(proc).issue = "Nonfinite text matrix.";
        textEvent(reader(proc), 'm', a, b, c, d, e, f);
    };
    op.op_Tj = textString;
    op.op_TJ = [](fz_context* ctx, pdf_processor* proc, pdf_obj* array) {
        textPaint(ctx, proc);
        auto& p = reader(proc);
        textEvent(p, 'J');
        pexport::Sha256 hash;
        int budget = 262144;
        fingerprintObject(ctx, array, hash, 0, &budget, true);
        try { p.audit->text.back() += hash.hexDigest(); }
        catch (...) { p.issue = "Text array inspection failed."; }
    };
    op.op_squote = [](fz_context* ctx, pdf_processor* proc, char* str, size_t count) {
        textEvent(reader(proc), '\'');
        textString(ctx, proc, str, count);
    };
    op.op_dquote = [](fz_context* ctx, pdf_processor* proc, float word, float letter, char* str, size_t count) {
        textEvent(reader(proc), '"', word, letter);
        textString(ctx, proc, str, count);
    };
    op.op_BX = op.op_EX = op.op_EMC = rejectOperator<>;
    op.op_MP = op.op_BMC = rejectOperator<const char*>;
    op.op_DP = op.op_BDC = rejectOperator<const char*, pdf_obj*, pdf_obj*>;
    op.op_sc_pattern = op.op_SC_pattern = rejectOperator<const char*, pdf_pattern*, int, float*>;
    op.op_sc_shade = op.op_SC_shade = rejectOperator<const char*, fz_shade*>;
    return proc;
}

void noteDiagnostic(void* user, const char*) {
    *static_cast<int*>(user) = 1;
}

bool readDocument(const char* path, DocumentAudit* audit, const CancellationToken& cancel,
                  char* error, size_t capacity) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) return false;
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    AuditProcessor* proc = nullptr;
    int diagnostics = 0;
    int pageNumber = 0;
    bool ok = false;
    fz_set_error_callback(ctx, noteDiagnostic, &diagnostics);
    fz_set_warning_callback(ctx, noteDiagnostic, &diagnostics);
    fz_var(doc);
    fz_var(page);
    fz_var(proc);
    fz_var(pageNumber);
    fz_var(diagnostics);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path);
        if (pdf_was_repaired(ctx, doc) || pdf_needs_password(ctx, doc) ||
            pdf_dict_get(ctx, pdf_trailer(ctx, doc), PDF_NAME(Encrypt)))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Repaired or encrypted PDF.");
        auto* catalog = pdf_dict_get(ctx, pdf_trailer(ctx, doc), PDF_NAME(Root));
        if (pdf_dict_get(ctx, catalog, PDF_NAME(AcroForm)) || pdf_dict_get(ctx, catalog, PDF_NAME(OCProperties)))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Interactive forms or optional content are outside the vector profile.");
        const int count = pdf_count_pages(ctx, doc);
        for (int i = 0; i < count; ++i) {
            pageNumber = i + 1;
            if (cancel.isCancellationRequested()) fz_throw(ctx, FZ_ERROR_ABORT, "Cancelled.");
            if (!addPage(audit)) fz_throw(ctx, FZ_ERROR_LIMIT, "Could not inspect all pages.");
            page = pdf_load_page(ctx, doc, i);
            auto* pageObject = pdf_lookup_page_obj(ctx, doc, i);
            auto* resources = pdf_page_resources(ctx, page); // resolves page-tree inheritance
            checkResources(ctx, doc, resources, audit);
            auto* annotations = pdf_dict_get(ctx, pageObject, PDF_NAME(Annots));
            if ((annotations && !pdf_is_array(ctx, annotations)) || pdf_array_len(ctx, annotations) ||
                pdf_dict_get(ctx, pageObject, PDF_NAME(Group)))
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "Annotations or a page transparency group are outside the vector profile.");
            auto* contents = pdf_page_contents(ctx, page);
            if (pdf_is_array(ctx, contents)) {
                for (int j = 0; j < pdf_array_len(ctx, contents); ++j)
                    if (!pdf_is_stream(ctx, pdf_array_get(ctx, contents, j)))
                        fz_throw(ctx, FZ_ERROR_FORMAT, "Unresolved page content stream.");
            } else if (contents && !pdf_is_stream(ctx, contents)) {
                fz_throw(ctx, FZ_ERROR_FORMAT, "Unresolved page content stream.");
            }
            proc = makeAuditProcessor(ctx, audit);
            fz_cookie cookie{};
            pdf_process_contents(ctx, &proc->super, doc, resources, contents, &cookie, nullptr);
            pdf_close_processor(ctx, &proc->super);
            fz_flush_warnings(ctx);
            if (proc->issue) fz_throw(ctx, FZ_ERROR_ARGUMENT, "%s", proc->issue);
            if (diagnostics || cookie.errors || cookie.incomplete || proc->depth != 0 || proc->inText)
                fz_throw(ctx, FZ_ERROR_FORMAT, "Colour and resource inspection did not complete cleanly.");
            pdf_drop_processor(ctx, &proc->super);
            proc = nullptr;
            fz_drop_page(ctx, &page->super);
            page = nullptr;
        }
        ok = true;
    }
    fz_always(ctx) {
        if (proc) pdf_drop_processor(ctx, &proc->super);
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) {
        const char* message = fz_convert_error(ctx, nullptr);
        if (pageNumber > 0) std::snprintf(error, capacity, "Page %d: %s", pageNumber, message);
        else std::snprintf(error, capacity, "%s", message);
    }
    fz_drop_context(ctx);
    for (auto* pages : {&audit->states, &audit->spaces, &audit->fonts}) {
        for (auto& resources : *pages) {
            std::sort(resources.begin(), resources.end());
            resources.erase(std::unique(resources.begin(), resources.end()), resources.end());
        }
    }
    return ok;
}

bool loadAudit(const std::string& path, DocumentAudit* audit, const CancellationToken& cancel) {
    char message[512] = {};
    const auto ops = pexport::makeWinFileOps();
    pexport::FileStat stamp;
    std::string before, after;
    uint64_t bytes = 0;
    if (!ops->stat(path, &stamp).ok || stamp.isDirectory || !ops->hashFile(path, cancel, &before, &bytes).ok) {
        audit->qualification.reason = "The PDF could not be read for spot tint qualification.";
    } else if (!readDocument(path.c_str(), audit, cancel, message, sizeof(message))) {
        audit->qualification.reason = message[0] ? message : "Spot tint inspection failed.";
    } else if (!ops->hashFile(path, cancel, &after, &bytes).ok || before != after ||
               !replacementSourceMatches(*ops, path, stamp) || cancel.isCancellationRequested()) {
        audit->qualification.reason = "The PDF changed during spot tint inspection, or inspection was cancelled.";
    } else {
        audit->qualification.sourceSha256 = std::move(before);
    }
    return audit->qualification.eligible();
}

bool verifyPaint(const ObjColor& before, const ObjColor& after, bool isFill,
                 const std::vector<ReplaceRule>& rules) {
    if (!before.present || !after.present) return before.present == after.present;
    if (before.kind != after.kind || before.colorants != after.colorants || before.comps.size() != after.comps.size())
        return false;
    for (const auto& rule : rules) {
        const bool chOk = isFill ? (rule.channelScope != ReplaceRule::ChannelScope::StrokeOnly)
                                 : (rule.channelScope != ReplaceRule::ChannelScope::FillOnly);
        if (!chOk) continue;
        bool matches = false;
        if (rule.mode == ReplaceRule::Mode::SetSpotTint) {
            matches = before.kind == ColorSpaceKind::Separation && before.colorants == rule.source.colorants &&
                      before.comps.size() == 1 && rule.source.comps.size() == 1 &&
                      spotTintMatches(rule.source.comps[0], before.comps[0], rule.tolerance);
        } else if (!rule.anySpot && rule.source.present) {
            matches = rule.anyTint ? (before.kind == rule.source.kind && before.colorants == rule.source.colorants)
                                   : sameColor(rule.source, before, rule.tolerance);
        }
        if (!matches) continue;
        if (!rule.changeColor) return sameColor(before, after, 2e-7f);
        if (rule.mode == ReplaceRule::Mode::SetSpotTint)
            return std::fabs(after.comps[0] - rule.spotTint) <= 2e-7f;
        for (size_t i = 0; i < after.comps.size(); ++i)
            if (std::fabs(after.comps[i] - rule.cmyk[i]) > 2e-7f) return false;
        return true;
    }
    return sameColor(before, after, 2e-7f);
}

bool verifyExpectedOverprint(const PageObject& before, const PageObject& after,
                               const std::vector<ReplaceRule>& rules) {
    bool expFillOp = before.fillOverprint;
    bool expStrokeOp = before.strokeOverprint;
    int expOpm = before.opm;
    auto matchesChannel = [](const ReplaceRule& r, const ObjColor& c) {
        if (!c.present) return false;
        if (r.mode == ReplaceRule::Mode::SetSpotTint)
            return c.kind == ColorSpaceKind::Separation && c.colorants == r.source.colorants &&
                   c.comps.size() == 1 && r.source.comps.size() == 1 &&
                   spotTintMatches(r.source.comps[0], c.comps[0], r.tolerance);
        return !r.anySpot && r.source.present && sameColor(r.source, c, r.tolerance);
    };
    for (const auto& r : rules) {
        const bool fMatch = before.fill.present && r.channelScope != ReplaceRule::ChannelScope::StrokeOnly &&
                            matchesChannel(r, before.fill);
        const bool sMatch = before.stroke.present && r.channelScope != ReplaceRule::ChannelScope::FillOnly &&
                            matchesChannel(r, before.stroke);
        if (!fMatch && !sMatch) continue;
        if (fMatch) {
            if (r.fillOverprint == ReplaceRule::OverprintChange::Enable) expFillOp = true;
            else if (r.fillOverprint == ReplaceRule::OverprintChange::Disable) expFillOp = false;
        }
        if (sMatch) {
            if (r.strokeOverprint == ReplaceRule::OverprintChange::Enable) expStrokeOp = true;
            else if (r.strokeOverprint == ReplaceRule::OverprintChange::Disable) expStrokeOp = false;
        }
        if (r.opm == ReplaceRule::OpmChange::Zero) expOpm = 0;
        else if (r.opm == ReplaceRule::OpmChange::One) expOpm = 1;
        break;
    }
    return after.fillOverprintKnown == before.fillOverprintKnown &&
           after.strokeOverprintKnown == before.strokeOverprintKnown &&
           after.fillOverprint == expFillOp && after.strokeOverprint == expStrokeOp &&
           (!before.opmKnown || (after.opmKnown && after.opm == expOpm));
}

bool samePaths(const PageObject& a, const PageObject& b) {
    if (a.polys.size() != b.polys.size()) return false;
    for (size_t i = 0; i < a.polys.size(); ++i) {
        const auto& x = a.polys[i];
        const auto& y = b.polys[i];
        if (x.closed != y.closed || x.pts.size() != y.pts.size()) return false;
        for (size_t j = 0; j < x.pts.size(); ++j)
            if (x.pts[j].x != y.pts[j].x || x.pts[j].y != y.pts[j].y) return false;
    }
    return true;
}
#endif

} // namespace

bool spotTintMatches(float source, float candidate, float tolerance) {
    return unit(candidate) && candidate >= source - tolerance && candidate <= source + tolerance;
}

SpotTintEligibility inspectSpotTintEligibility(const std::string& path, const CancellationToken& cancel) {
#if PDFFIX_HAVE_MUPDF
    DocumentAudit audit;
    loadAudit(path, &audit, cancel);
    return std::move(audit.qualification);
#else
    SpotTintEligibility result;
    result.reason = "Spot tint replacement requires MuPDF.";
    return result;
#endif
}

bool spotTintRuleEligible(const SpotTintEligibility& context, const ReplaceRule& rule, std::string* error) {
    const auto fail = [error](const std::string& reason) { if (error) *error = reason; return false; };
    if (!context.eligible()) return fail(context.reason.empty() ? "Spot tint inspection is unavailable." : context.reason);
    if (rule.mode != ReplaceRule::Mode::SetSpotTint || rule.anySpot || rule.anyTint ||
        !rule.source.present || rule.source.kind != ColorSpaceKind::Separation || rule.source.colorants.size() != 1 ||
        rule.source.comps.size() != 1 || !unit(rule.source.comps[0]) || !unit(rule.spotTint) ||
        isNoOpRule(rule) || (rule.changeColor && rule.spotTint == rule.source.comps[0]) ||
        !unit(rule.tolerance) || rule.tolerance > .005f)
        return fail("Invalid same-Separation tint replacement rule.");
    if (rule.spotSourceSha256 != context.sourceSha256)
        return fail("The spot tint sample is stale. Reopen the original PDF and sample again.");
    const auto ink = context.inks.find(rule.source.colorants[0]);
    if (ink == context.inks.end() || ink->second.definition != rule.spotDefinition ||
        std::none_of(ink->second.explicitTints.begin(), ink->second.explicitTints.end(), [&](float tint) {
            return tint == rule.source.comps[0];
        })) return fail("The exact Separation definition and explicit source tint could not be qualified.");
    if (error) error->clear();
    return true;
}

bool verifySpotTintOutput(const std::string& input, const std::string& output,
                          const SpotTintEligibility& source, const std::vector<ReplaceRule>& rules,
                          const CancellationToken& cancel, std::string* error) {
#if PDFFIX_HAVE_MUPDF
    const auto fail = [error](const char* reason) { if (error) *error = reason; return false; };
    DocumentAudit staged;
    if (!loadAudit(output, &staged, cancel))
        return fail(staged.qualification.reason.c_str());
    for (const auto& [name, ink] : source.inks) {
        const auto result = staged.qualification.inks.find(name);
        if (result == staged.qualification.inks.end() || ink.definition != result->second.definition ||
            ink.explicitTints.size() != result->second.explicitTints.size())
            return fail("The staged Separation definitions or explicit tint settings differ.");
        for (size_t i = 0; i < ink.explicitTints.size(); ++i) {
            const float original = ink.explicitTints[i];
            float expected = original;
            bool channelScoped = false;
            for (const auto& rule : rules) {
                if (rule.mode == ReplaceRule::Mode::SetSpotTint && rule.source.colorants[0] == name &&
                    spotTintMatches(rule.source.comps[0], original, rule.tolerance)) {
                    if (rule.changeColor) expected = rule.spotTint;
                    channelScoped = rule.channelScope != ReplaceRule::ChannelScope::FillAndStroke;
                    break;
                }
            }
            const float got = result->second.explicitTints[i];
            const bool okTint = std::fabs(got - expected) <= 2e-7f ||
                                (channelScoped && std::fabs(got - original) <= 2e-7f);
            if (!okTint)
                return fail("A staged tint setting does not match the requested replacement.");
        }
    }
    for (const auto& entry : staged.qualification.inks)
        if (!source.inks.count(entry.first)) return fail("The staged PDF contains an unexpected Separation.");
    DocumentAudit original;
    if (!loadAudit(input, &original, cancel) || original.qualification.sourceSha256 != source.sourceSha256)
        return fail("The original PDF changed during spot tint replacement.");
    const bool anyOverprintChange = std::any_of(rules.begin(), rules.end(), hasOverprintChange);
    if (original.spaces != staged.spaces ||
        (!anyOverprintChange && (original.states != staged.states || original.stateUses != staged.stateUses)) ||
        original.fonts != staged.fonts || original.text != staged.text)
        return fail("A page's Separation or ExtGState definitions changed during spot tint replacement.");
    PdfSeparationEngine before, after;
    if (!before.loadDocument(input, error) || !after.loadDocument(output, error)) return false;
    for (int i = 0; i < before.pageCount(); ++i) {
        if (cancel.isCancellationRequested()) return fail("Spot tint verification cancelled.");
        PageObjects a, b;
        if (!before.scanObjects(i, &a, error) || !after.scanObjects(i, &b, error)) return false;
        if (a.truncated || b.truncated || a.objects.size() != b.objects.size() ||
            a.pageWidthPt != b.pageWidthPt || a.pageHeightPt != b.pageHeightPt)
            return fail("The reopened spot tint paints could not be verified.");
        for (size_t j = 0; j < a.objects.size(); ++j) {
            const auto& x = a.objects[j];
            const auto& y = b.objects[j];
            if (x.kind != y.kind || x.x0 != y.x0 || x.y0 != y.y0 || x.x1 != y.x1 || x.y1 != y.y1 ||
                x.alpha != y.alpha || x.strokeWidthPt != y.strokeWidthPt || x.evenOdd != y.evenOdd ||
                x.fontSizePt != y.fontSizePt ||
                !samePaths(x, y) || !verifyPaint(x.fill, y.fill, true, rules) ||
                !verifyPaint(x.stroke, y.stroke, false, rules) ||
                !verifyExpectedOverprint(x, y, rules))
                return fail("A reopened paint, geometry or effective graphics state did not match.");
        }
    }
    return true;
#else
    if (error) *error = "Spot tint replacement requires MuPDF.";
    return false;
#endif
}

} // namespace pdffix
