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
#include "PdfSeparationEngine.h"
#include "SpotInkUse.h"
#include "SpotTintReplacement.h"
#include "export/ExportOutputTransaction.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#ifdef _WIN32
#include <windows.h>
#endif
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
    if (rule.mode == ReplaceRule::Mode::SetSpotTint)
        return color.kind == ColorSpaceKind::Separation && color.colorants == rule.source.colorants &&
               color.comps.size() == 1 && rule.source.comps.size() == 1 &&
               spotTintMatches(rule.source.comps[0], color.comps[0], rule.tolerance);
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

std::string describeOverprintSuffix(const ReplaceRule& rule) {
    std::string s;
    const auto addOp = [&](const char* label, ReplaceRule::OverprintChange ch) {
        if (ch == ReplaceRule::OverprintChange::Preserve) return;
        if (!s.empty()) s += ", ";
        s += label;
        s += (ch == ReplaceRule::OverprintChange::Enable ? " OP: On" : " OP: Off");
    };
    addOp("Fill", rule.fillOverprint);
    addOp("Stroke", rule.strokeOverprint);
    if (rule.opm != ReplaceRule::OpmChange::Preserve) {
        if (!s.empty()) s += ", ";
        s += (rule.opm == ReplaceRule::OpmChange::One ? "OPM: 1" : "OPM: 0");
    }
    if (rule.channelScope == ReplaceRule::ChannelScope::FillOnly) {
        if (!s.empty()) s += " ";
        s += "[Fill only]";
    } else if (rule.channelScope == ReplaceRule::ChannelScope::StrokeOnly) {
        if (!s.empty()) s += " ";
        s += "[Stroke only]";
    }
    return s;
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
    const std::string opSuffix = describeOverprintSuffix(rule);
    if (!rule.changeColor) {
        return from + "  ->  Keep colour" + (opSuffix.empty() ? std::string{} : " (" + opSuffix + ")");
    }
    std::string targetDesc;
    if (rule.mode == ReplaceRule::Mode::SetSpotTint) {
        char target[32];
        std::snprintf(target, sizeof(target), "%.8g", rule.spotTint * 100.f);
        targetDesc = "same Separation, " + std::string(target) + "%";
    } else {
        targetDesc = "CMYK " + pct(rule.cmyk[0]) + "/" + pct(rule.cmyk[1]) + "/" +
                     pct(rule.cmyk[2]) + "/" + pct(rule.cmyk[3]);
        if (isSpotToCmykRule(rule)) targetDesc += " at 100% tint";
    }
    return from + "  ->  " + targetDesc + (opSuffix.empty() ? std::string{} : " (" + opSuffix + ")");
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
    int refused = 0;
    bool explicitOnly;
    bool needsOe5a = false;
    bool stencil = false;
    bool spotTint = false;
    bool spotToCmyk = false;
    int beforePage = 0;
    pdf_filter_options* filterOptions = nullptr;
};

// The qualified profile has only Separation and simple ExtGState resources.
// The filter collects resources used by the new stream; retain any unused
// definitions too, including the resources that declare blank spot plates.
void retainSpotPageResources(fz_context* ctx, pdf_obj* before, pdf_obj* after) {
    const auto categories = {PDF_NAME(ColorSpace), PDF_NAME(ExtGState), PDF_NAME(Font),
                             PDF_NAME(XObject), PDF_NAME(Pattern), PDF_NAME(Properties),
                             PDF_NAME(Shading)};
    for (auto* category : categories) {
        auto* oldEntries = pdf_dict_get(ctx, before, category);
        auto* newEntries = pdf_dict_get(ctx, after, category);
        if (pdf_dict_len(ctx, oldEntries) && !newEntries)
            newEntries = pdf_dict_put_dict(ctx, after, category, pdf_dict_len(ctx, oldEntries));
        int suffix = 0;
        for (int i = 0; i < pdf_dict_len(ctx, oldEntries); ++i) {
            auto* original = pdf_dict_get_val(ctx, oldEntries, i);
            bool found = false;
            for (int j = 0; j < pdf_dict_len(ctx, newEntries); ++j)
                if (pdf_objcmp_resolve(ctx, original, pdf_dict_get_val(ctx, newEntries, j)) == 0) {
                    found = true;
                    break;
                }
            if (found) continue;
            auto* key = pdf_dict_get_key(ctx, oldEntries, i);
            if (!pdf_dict_get(ctx, newEntries, key)) {
                pdf_dict_put(ctx, newEntries, key, original);
            } else {
                char alias[32];
                do {
                    std::snprintf(alias, sizeof(alias), "Preserved%d", ++suffix);
                } while (pdf_dict_gets(ctx, newEntries, alias));
                pdf_dict_puts(ctx, newEntries, alias, original);
            }
        }
    }
    auto* procSet = pdf_dict_get(ctx, before, PDF_NAME(ProcSet));
    if (procSet) pdf_dict_put(ctx, after, PDF_NAME(ProcSet), procSet);
}

#ifdef _WIN32
class SourceReadGuard {
public:
    explicit SourceReadGuard(const std::string& path) {
        if (!path.empty())
            file_ = CreateFileW(pexport::winLongPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    ~SourceReadGuard() { if (locked()) CloseHandle(file_); }
    SourceReadGuard(const SourceReadGuard&) = delete;
    SourceReadGuard& operator=(const SourceReadGuard&) = delete;
    bool locked() const { return file_ != INVALID_HANDLE_VALUE; }
private:
    HANDLE file_ = INVALID_HANDLE_VALUE;
};
#endif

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
    // Admission binds every alias of this exact name to one definition.
    if (rc->spotTint && *n == 1 &&
        pdf_name_eq(ctx, pdf_array_get(ctx, *csObj, 0), PDF_NAME(Separation))) {
        const char* name = pdf_to_name(ctx, pdf_array_get(ctx, *csObj, 1));
        for (const auto& rule : *rc->rules) {
            if (rule.mode != ReplaceRule::Mode::SetSpotTint || rule.source.colorants[0] != name ||
                !spotTintMatches(rule.source.comps[0], color[0], rule.tolerance)) continue;
            color[0] = rule.spotTint;
            ++rc->replaced;
            break;
        }
        return;
    }
    if (pdf_name_eq(ctx, *csObj, PDF_NAME(Pattern))) return;  // pattern fills are not touched
    // Patterns and gradients arrive as dictionaries. They are reported by name in spotsLeft.
    if (rc->spotToCmyk && pdf_is_dict(ctx, *csObj)) return;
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
                const float tint = isSpotToCmykRule(*rule) ? std::clamp(current.comps[0], 0.f, 1.f) : 1.f;
                for (int i = 0; i < 4; ++i) cmyk[i] = rule->cmyk[i] * tint;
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

// Page resources are preserved on save, but a DefaultCMYK that substitutes
// another colour space reinterprets DeviceCMYK operands. Such a page must not
// undergo colour replacement; overprint-only rules leave operands untouched.
void checkReplacementResources(fz_context* ctx, pdf_obj* res, bool changesColour) {
    if (!changesColour) return;
    pdf_obj* spaces = pdf_dict_get(ctx, res, PDF_NAME(ColorSpace));
    pdf_obj* defaultCmyk = pdf_resolve_indirect(ctx, pdf_dict_get(ctx, spaces, PDF_NAME(DefaultCMYK)));
    // An ICC CMYK DefaultCMYK is admitted: operands are rewritten, and stay in that profile.
    bool iccDefault = false;
    if (pdf_name_eq(ctx, pdf_array_get(ctx, defaultCmyk, 0), PDF_NAME(ICCBased))) {
        fz_colorspace* loaded = pdf_load_colorspace(ctx, defaultCmyk);
        iccDefault = !fz_colorspace_is_device(ctx, loaded) &&
                     fz_colorspace_type(ctx, loaded) == FZ_COLORSPACE_CMYK;
        fz_drop_colorspace(ctx, loaded);
    }
    if (defaultCmyk && !iccDefault && !pdf_name_eq(ctx, defaultCmyk, PDF_NAME(DeviceCMYK)))
        fz_throw(ctx, FZ_ERROR_ARGUMENT, "The page DefaultCMYK resource substitutes DeviceCMYK; colour replacement is restricted.");
    for (int i = 0; i < pdf_dict_len(ctx, spaces); ++i) {
        pdf_obj* space = pdf_resolve_indirect(ctx, pdf_dict_get_val(ctx, spaces, i));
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
}

// ---- OE-5A Graphics-State-Isolated Colour + Overprint Processor ----

struct Oe5aState {
    bool cmykFill, cmykStroke;
    float fillCmyk[4], strokeCmyk[4];
    bool sepFill, sepStroke;
    char fillSepName[128], strokeSepName[128];
    float fillSepTint, strokeSepTint;
    bool fillOverprint, strokeOverprint;
    int opm;
    int textMode;
    bool type3;
};

enum Oe5aPathKind { kOeM = 0, kOeL, kOeC, kOeV, kOeY, kOeH, kOeRe };
struct Oe5aPathOp {
    Oe5aPathKind kind;
    float a[6];
};
enum Oe5aClipKind { kOeClipNone = 0, kOeClipNz, kOeClipEo };

struct Oe5aProcessor {
    pdf_processor super;
    pdf_document* doc;
    RewriteCtx* rc;
    pdf_obj* resCopy;
    pdf_obj* resStack[128];
    int resDepth;
    pdf_obj* gsStates[8];
    char gsNames[8][32];
    Oe5aState state;
    Oe5aState stack[128];
    int depth;
    bool insideText;
    bool inType3Glyph;
    bool sawFillOpInGs;
    bool textOverrideActive;
    int textTargetIdx;
    int textRestoreIdx;
    bool textRestoreFillCol;
    bool textRestoreStrokeCol;
    Oe5aState textRestoreState;
    const ReplaceRule* textFillRule;
    const ReplaceRule* textStrokeRule;
    Oe5aPathOp* pathOps;
    size_t pathCount;
    size_t pathCap;
    Oe5aClipKind pendingClip;
    bool pathDirty;
};

const ReplaceRule* findOe5aRule(const std::vector<ReplaceRule>& rules, const Oe5aState& st, bool isFill) {
    for (const ReplaceRule& r : rules) {
        if (isFill && r.channelScope == ReplaceRule::ChannelScope::StrokeOnly) continue;
        if (!isFill && r.channelScope == ReplaceRule::ChannelScope::FillOnly) continue;
        if (r.mode == ReplaceRule::Mode::SetCmyk) {
            if (!(isFill ? st.cmykFill : st.cmykStroke)) continue;
            const float* c = isFill ? st.fillCmyk : st.strokeCmyk;
            bool eq = true;
            for (int i = 0; i < 4; ++i) {
                if (std::fabs(c[i] - r.source.comps[i]) > r.tolerance) { eq = false; break; }
            }
            if (eq) return &r;
        } else if (r.mode == ReplaceRule::Mode::SetSpotTint) {
            if (!(isFill ? st.sepFill : st.sepStroke)) continue;
            const char* name = isFill ? st.fillSepName : st.strokeSepName;
            const float tint = isFill ? st.fillSepTint : st.strokeSepTint;
            if (!r.source.colorants.empty() && r.source.colorants[0] == name &&
                !r.source.comps.empty() && spotTintMatches(r.source.comps[0], tint, r.tolerance))
                return &r;
        }
    }
    return nullptr;
}

void oe5aPushPath(fz_context* ctx, Oe5aProcessor* p, Oe5aPathKind kind, float a0 = 0, float a1 = 0,
                  float a2 = 0, float a3 = 0, float a4 = 0, float a5 = 0) {
    if (p->pathCount >= p->pathCap) {
        const size_t next = p->pathCap ? p->pathCap * 2 : 64;
        p->pathOps = fz_realloc_array(ctx, p->pathOps, next, Oe5aPathOp);
        p->pathCap = next;
    }
    Oe5aPathOp& op = p->pathOps[p->pathCount++];
    op.kind = kind;
    op.a[0] = a0; op.a[1] = a1; op.a[2] = a2;
    op.a[3] = a3; op.a[4] = a4; op.a[5] = a5;
}

void oe5aFlushPath(fz_context* ctx, Oe5aProcessor* p) {
    pdf_processor* ch = p->super.chain;
    for (size_t i = 0; i < p->pathCount; ++i) {
        const Oe5aPathOp& op = p->pathOps[i];
        switch (op.kind) {
            case kOeM: ch->op_m(ctx, ch, op.a[0], op.a[1]); break;
            case kOeL: ch->op_l(ctx, ch, op.a[0], op.a[1]); break;
            case kOeC: ch->op_c(ctx, ch, op.a[0], op.a[1], op.a[2], op.a[3], op.a[4], op.a[5]); break;
            case kOeV: ch->op_v(ctx, ch, op.a[0], op.a[1], op.a[2], op.a[3]); break;
            case kOeY: ch->op_y(ctx, ch, op.a[0], op.a[1], op.a[2], op.a[3]); break;
            case kOeH: ch->op_h(ctx, ch); break;
            case kOeRe: ch->op_re(ctx, ch, op.a[0], op.a[1], op.a[2], op.a[3]); break;
        }
    }
    p->pathCount = 0;
    if (p->pendingClip == kOeClipNz) ch->op_W(ctx, ch);
    else if (p->pendingClip == kOeClipEo) ch->op_Wstar(ctx, ch);
    p->pendingClip = kOeClipNone;
    p->pathDirty = false;
}

void oe5aPushRes(fz_context* ctx, pdf_processor* base, pdf_obj* res) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    if (p->resDepth >= 128) fz_throw(ctx, FZ_ERROR_LIMIT, "Resource stack exceeded.");
    p->resCopy = res ? pdf_copy_dict(ctx, res) : pdf_new_dict(ctx, p->doc, 4);
    p->resStack[p->resDepth++] = p->resCopy;
    pdf_obj* orig = pdf_dict_get(ctx, p->resCopy, PDF_NAME(ExtGState));
    pdf_obj* gs = orig ? pdf_copy_dict(ctx, orig) : pdf_new_dict(ctx, p->doc, 16);
    pdf_dict_put_drop(ctx, p->resCopy, PDF_NAME(ExtGState), gs);
    for (int i = 0; i < 8; ++i) {
        for (int n = 0;; ++n) {
            std::snprintf(p->gsNames[i], sizeof(p->gsNames[i]),
                          n ? "PdffixOe5aGS%d_%d" : "PdffixOe5aGS%d", i, n);
            if (!pdf_dict_gets(ctx, gs, p->gsNames[i])) break;
        }
        pdf_dict_puts(ctx, gs, p->gsNames[i], p->gsStates[i]);
    }
    pdf_processor_push_resources(ctx, base->chain, p->resCopy);
}

pdf_obj* oe5aPopRes(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    pdf_obj* r = pdf_processor_pop_resources(ctx, base->chain);
    if (p->resDepth > 0) {
        pdf_drop_obj(ctx, p->resStack[--p->resDepth]);
        p->resStack[p->resDepth] = nullptr;
    }
    p->resCopy = p->resDepth ? p->resStack[p->resDepth - 1] : nullptr;
    return r;
}

void oe5aReset(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    std::memset(&p->state, 0, sizeof(p->state));
    p->depth = 0;
    p->insideText = false;
    p->inType3Glyph = false;
    p->sawFillOpInGs = false;
    p->textOverrideActive = false;
    p->textTargetIdx = 0;
    p->textRestoreIdx = 0;
    p->textRestoreFillCol = false;
    p->textRestoreStrokeCol = false;
    p->textFillRule = nullptr;
    p->textStrokeRule = nullptr;
    p->pathCount = 0;
    p->pendingClip = kOeClipNone;
    p->pathDirty = false;
    if (base->chain->reset_processor) base->chain->reset_processor(ctx, base->chain);
}

void oe5aDrop(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    while (p->resDepth > 0) pdf_drop_obj(ctx, p->resStack[--p->resDepth]);
    for (auto& g : p->gsStates) pdf_drop_obj(ctx, g);
    fz_free(ctx, p->pathOps);
    p->pathOps = nullptr;
    p->pathCount = p->pathCap = 0;
}

void oe5aRestoreColor(fz_context* ctx, pdf_processor* chain, const Oe5aState& st, bool isFill);

void oe5aEndTextOverride(fz_context* ctx, Oe5aProcessor* p) {
    if (!p->textOverrideActive) return;
    pdf_processor* ch = p->super.chain;
    if (p->textTargetIdx != p->textRestoreIdx) {
        ch->op_gs_begin(ctx, ch, p->gsNames[p->textRestoreIdx], p->gsStates[p->textRestoreIdx]);
        ch->op_gs_end(ctx, ch);
    }
    if (p->textRestoreFillCol) oe5aRestoreColor(ctx, ch, p->textRestoreState, true);
    if (p->textRestoreStrokeCol) oe5aRestoreColor(ctx, ch, p->textRestoreState, false);
    p->textOverrideActive = false;
    p->textFillRule = nullptr;
    p->textStrokeRule = nullptr;
}

void oe5aQ(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aEndTextOverride(ctx, p);
    if (p->pathCount > 0 || p->pendingClip != kOeClipNone) oe5aFlushPath(ctx, p);
    if (p->depth >= 128) fz_throw(ctx, FZ_ERROR_LIMIT, "Graphics state stack exceeded.");
    p->stack[p->depth++] = p->state;
    base->chain->op_q(ctx, base->chain);
}

void oe5aEndQ(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aEndTextOverride(ctx, p);
    if (p->pathCount > 0 || p->pendingClip != kOeClipNone) oe5aFlushPath(ctx, p);
    if (p->depth) p->state = p->stack[--p->depth];
    base->chain->op_Q(ctx, base->chain);
}

void oe5aCm(fz_context* ctx, pdf_processor* base, float a, float b, float c, float d, float e, float f) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    if (p->pathCount > 0) { oe5aFlushPath(ctx, p); p->pathDirty = true; }
    base->chain->op_cm(ctx, base->chain, a, b, c, d, e, f);
}

void oe5aFillK(fz_context* ctx, pdf_processor* base, float c, float m, float y, float k) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aEndTextOverride(ctx, p);
    p->state.cmykFill = true; p->state.sepFill = false;
    p->state.fillCmyk[0] = c; p->state.fillCmyk[1] = m; p->state.fillCmyk[2] = y; p->state.fillCmyk[3] = k;
    base->chain->op_k(ctx, base->chain, c, m, y, k);
}

void oe5aStrokeK(fz_context* ctx, pdf_processor* base, float c, float m, float y, float k) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aEndTextOverride(ctx, p);
    p->state.cmykStroke = true; p->state.sepStroke = false;
    p->state.strokeCmyk[0] = c; p->state.strokeCmyk[1] = m; p->state.strokeCmyk[2] = y; p->state.strokeCmyk[3] = k;
    base->chain->op_K(ctx, base->chain, c, m, y, k);
}

void oe5aClearFill(fz_context* ctx, Oe5aProcessor* p) {
    oe5aEndTextOverride(ctx, p);
    p->state.cmykFill = false; p->state.sepFill = false;
}
void oe5aClearStroke(fz_context* ctx, Oe5aProcessor* p) {
    oe5aEndTextOverride(ctx, p);
    p->state.cmykStroke = false; p->state.sepStroke = false;
}

void oe5aFillG(fz_context* ctx, pdf_processor* base, float v) { oe5aClearFill(ctx, reinterpret_cast<Oe5aProcessor*>(base)); base->chain->op_g(ctx, base->chain, v); }
void oe5aStrokeG(fz_context* ctx, pdf_processor* base, float v) { oe5aClearStroke(ctx, reinterpret_cast<Oe5aProcessor*>(base)); base->chain->op_G(ctx, base->chain, v); }
void oe5aFillRgb(fz_context* ctx, pdf_processor* base, float r, float g, float b) { oe5aClearFill(ctx, reinterpret_cast<Oe5aProcessor*>(base)); base->chain->op_rg(ctx, base->chain, r, g, b); }
void oe5aStrokeRgb(fz_context* ctx, pdf_processor* base, float r, float g, float b) { oe5aClearStroke(ctx, reinterpret_cast<Oe5aProcessor*>(base)); base->chain->op_RG(ctx, base->chain, r, g, b); }

void oe5aFillCs(fz_context* ctx, pdf_processor* base, const char* name, fz_colorspace* cs) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aClearFill(ctx, p);
    if (cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_CMYK && name && std::strcmp(name, "DeviceCMYK") == 0) {
        p->state.cmykFill = true;
    } else if (cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_SEPARATION) {
        p->state.sepFill = true;
        const char* ink = fz_colorspace_colorant(ctx, cs, 0);
        std::snprintf(p->state.fillSepName, sizeof(p->state.fillSepName), "%s", ink ? ink : "");
    }
    base->chain->op_cs(ctx, base->chain, name, cs);
}

void oe5aStrokeCs(fz_context* ctx, pdf_processor* base, const char* name, fz_colorspace* cs) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aClearStroke(ctx, p);
    if (cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_CMYK && name && std::strcmp(name, "DeviceCMYK") == 0) {
        p->state.cmykStroke = true;
    } else if (cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_SEPARATION) {
        p->state.sepStroke = true;
        const char* ink = fz_colorspace_colorant(ctx, cs, 0);
        std::snprintf(p->state.strokeSepName, sizeof(p->state.strokeSepName), "%s", ink ? ink : "");
    }
    base->chain->op_CS(ctx, base->chain, name, cs);
}

void oe5aFillColor(fz_context* ctx, pdf_processor* base, int n, float* color) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aEndTextOverride(ctx, p);
    if (p->state.cmykFill && n == 4) {
        for (int i = 0; i < 4; ++i) p->state.fillCmyk[i] = color[i];
    } else if (p->state.sepFill && n == 1) {
        p->state.fillSepTint = color[0];
    } else {
        oe5aClearFill(ctx, p);
    }
    base->chain->op_sc_color(ctx, base->chain, n, color);
}

void oe5aStrokeColor(fz_context* ctx, pdf_processor* base, int n, float* color) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aEndTextOverride(ctx, p);
    if (p->state.cmykStroke && n == 4) {
        for (int i = 0; i < 4; ++i) p->state.strokeCmyk[i] = color[i];
    } else if (p->state.sepStroke && n == 1) {
        p->state.strokeSepTint = color[0];
    } else {
        oe5aClearStroke(ctx, p);
    }
    base->chain->op_SC_color(ctx, base->chain, n, color);
}

void oe5aFillPattern(fz_context* ctx, pdf_processor* base, const char* name, pdf_pattern* pat, int n, float* color) {
    oe5aClearFill(ctx, reinterpret_cast<Oe5aProcessor*>(base));
    base->chain->op_sc_pattern(ctx, base->chain, name, pat, n, color);
}
void oe5aStrokePattern(fz_context* ctx, pdf_processor* base, const char* name, pdf_pattern* pat, int n, float* color) {
    oe5aClearStroke(ctx, reinterpret_cast<Oe5aProcessor*>(base));
    base->chain->op_SC_pattern(ctx, base->chain, name, pat, n, color);
}
void oe5aFillShade(fz_context* ctx, pdf_processor* base, const char* name, fz_shade* shade) {
    oe5aClearFill(ctx, reinterpret_cast<Oe5aProcessor*>(base));
    base->chain->op_sc_shade(ctx, base->chain, name, shade);
}
void oe5aStrokeShade(fz_context* ctx, pdf_processor* base, const char* name, fz_shade* shade) {
    oe5aClearStroke(ctx, reinterpret_cast<Oe5aProcessor*>(base));
    base->chain->op_SC_shade(ctx, base->chain, name, shade);
}

void oe5aGsBegin(fz_context* ctx, pdf_processor* base, const char* name, pdf_obj* ref) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aEndTextOverride(ctx, p);
    p->sawFillOpInGs = false;
    if (base->chain->op_gs_begin) base->chain->op_gs_begin(ctx, base->chain, name, ref);
}
void oe5aGsEnd(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    p->sawFillOpInGs = false;
    if (base->chain->op_gs_end) base->chain->op_gs_end(ctx, base->chain);
}
void oe5aGsOp(fz_context* ctx, pdf_processor* base, int yes) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    p->sawFillOpInGs = true;
    p->state.fillOverprint = yes != 0;
    if (base->chain->op_gs_op) base->chain->op_gs_op(ctx, base->chain, yes);
}
void oe5aGsStrokeOp(fz_context* ctx, pdf_processor* base, int yes) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    p->state.strokeOverprint = yes != 0;
    if (!p->sawFillOpInGs) p->state.fillOverprint = yes != 0;
    if (base->chain->op_gs_OP) base->chain->op_gs_OP(ctx, base->chain, yes);
}
void oe5aGsOpm(fz_context* ctx, pdf_processor* base, int i) {
    reinterpret_cast<Oe5aProcessor*>(base)->state.opm = (i != 0) ? 1 : 0;
    if (base->chain->op_gs_OPM) base->chain->op_gs_OPM(ctx, base->chain, i);
}
void oe5aTr(fz_context* ctx, pdf_processor* base, int render) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aEndTextOverride(ctx, p);
    p->state.textMode = render;
    base->chain->op_Tr(ctx, base->chain, render);
}
void oe5aTf(fz_context* ctx, pdf_processor* base, const char* name, pdf_font_desc* desc, float size) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aEndTextOverride(ctx, p);
    p->state.type3 = desc && desc->font && fz_font_t3_procs(ctx, desc->font);
    base->chain->op_Tf(ctx, base->chain, name, desc, size);
}
void oe5aD0(fz_context* ctx, pdf_processor* base, float wx, float wy) {
    reinterpret_cast<Oe5aProcessor*>(base)->inType3Glyph = true;
    if (base->chain->op_d0) base->chain->op_d0(ctx, base->chain, wx, wy);
}
void oe5aD1(fz_context* ctx, pdf_processor* base, float wx, float wy, float x0, float y0, float x1, float y1) {
    reinterpret_cast<Oe5aProcessor*>(base)->inType3Glyph = true;
    if (base->chain->op_d1) base->chain->op_d1(ctx, base->chain, wx, wy, x0, y0, x1, y1);
}
void oe5aBt(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    if (p->pathCount > 0 || p->pendingClip != kOeClipNone) oe5aFlushPath(ctx, p);
    p->insideText = true;
    base->chain->op_BT(ctx, base->chain);
}
void oe5aEt(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    oe5aEndTextOverride(ctx, p);
    p->insideText = false;
    base->chain->op_ET(ctx, base->chain);
}
void oe5aImage(fz_context* ctx, pdf_processor* base, const char* name, fz_image* image) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    if (image && image->imagemask) p->rc->stencil = true;
    base->chain->op_Do_image(ctx, base->chain, name, image);
}

void oe5aEmitRuleColor(fz_context* ctx, pdf_processor* chain, const ReplaceRule& r, bool isFill) {
    if (r.mode == ReplaceRule::Mode::SetCmyk) {
        if (isFill) chain->op_k(ctx, chain, r.cmyk[0], r.cmyk[1], r.cmyk[2], r.cmyk[3]);
        else chain->op_K(ctx, chain, r.cmyk[0], r.cmyk[1], r.cmyk[2], r.cmyk[3]);
    } else if (r.mode == ReplaceRule::Mode::SetSpotTint) {
        float tint = r.spotTint;
        if (isFill) chain->op_sc_color(ctx, chain, 1, &tint);
        else chain->op_SC_color(ctx, chain, 1, &tint);
    }
}

void oe5aRestoreColor(fz_context* ctx, pdf_processor* chain, const Oe5aState& st, bool isFill) {
    if (isFill) {
        if (st.cmykFill) chain->op_k(ctx, chain, st.fillCmyk[0], st.fillCmyk[1], st.fillCmyk[2], st.fillCmyk[3]);
        else if (st.sepFill) { float t = st.fillSepTint; chain->op_sc_color(ctx, chain, 1, &t); }
    } else {
        if (st.cmykStroke) chain->op_K(ctx, chain, st.strokeCmyk[0], st.strokeCmyk[1], st.strokeCmyk[2], st.strokeCmyk[3]);
        else if (st.sepStroke) { float t = st.strokeSepTint; chain->op_SC_color(ctx, chain, 1, &t); }
    }
}

bool oe5aPrepareOp(Oe5aProcessor* p, bool hasFill, bool hasStroke,
                   const ReplaceRule** fillRuleOut, const ReplaceRule** strokeRuleOut,
                   int* targetIdxOut, int* restoreIdxOut, bool* needFillColOut, bool* needStrokeColOut) {
    const ReplaceRule* fRule = hasFill ? findOe5aRule(*p->rc->rules, p->state, true) : nullptr;
    const ReplaceRule* sRule = hasStroke ? findOe5aRule(*p->rc->rules, p->state, false) : nullptr;
    *fillRuleOut = fRule;
    *strokeRuleOut = sRule;
    if (!fRule && !sRule) return false;
    bool targetFillOp = p->state.fillOverprint;
    bool targetStrokeOp = p->state.strokeOverprint;
    int targetOpm = p->state.opm;
    int fillOpmReq = -1, strokeOpmReq = -1;
    if (fRule) {
        if (fRule->fillOverprint == ReplaceRule::OverprintChange::Enable) targetFillOp = true;
        else if (fRule->fillOverprint == ReplaceRule::OverprintChange::Disable) targetFillOp = false;
        if (fRule->opm == ReplaceRule::OpmChange::Zero) fillOpmReq = 0;
        else if (fRule->opm == ReplaceRule::OpmChange::One) fillOpmReq = 1;
    }
    if (sRule) {
        if (sRule->strokeOverprint == ReplaceRule::OverprintChange::Enable) targetStrokeOp = true;
        else if (sRule->strokeOverprint == ReplaceRule::OverprintChange::Disable) targetStrokeOp = false;
        if (sRule->opm == ReplaceRule::OpmChange::Zero) strokeOpmReq = 0;
        else if (sRule->opm == ReplaceRule::OpmChange::One) strokeOpmReq = 1;
    }
    if (fillOpmReq >= 0 && strokeOpmReq >= 0 && fillOpmReq != strokeOpmReq) {
        ++p->rc->refused;
        return false;
    }
    if (fillOpmReq >= 0) targetOpm = fillOpmReq;
    else if (strokeOpmReq >= 0) targetOpm = strokeOpmReq;

    if (targetOpm != p->state.opm) {
        if ((hasFill && !fRule && p->state.fillOverprint) ||
            (hasStroke && !sRule && p->state.strokeOverprint)) {
            ++p->rc->refused;
            return false;
        }
    }
    *targetIdxOut = (targetFillOp ? 4 : 0) | (targetStrokeOp ? 2 : 0) | (targetOpm ? 1 : 0);
    *restoreIdxOut = (p->state.fillOverprint ? 4 : 0) | (p->state.strokeOverprint ? 2 : 0) | (p->state.opm ? 1 : 0);
    *needFillColOut = fRule && fRule->changeColor;
    *needStrokeColOut = sRule && sRule->changeColor;
    return (*targetIdxOut != *restoreIdxOut) || *needFillColOut || *needStrokeColOut;
}

void oe5aPaint(fz_context* ctx, pdf_processor* base, void (*next)(fz_context*, pdf_processor*),
               bool hasFill, bool hasStroke) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    const ReplaceRule* fRule = nullptr;
    const ReplaceRule* sRule = nullptr;
    int targetIdx = 0, restoreIdx = 0;
    bool needFillCol = false, needStrokeCol = false;
    const bool apply = oe5aPrepareOp(p, hasFill, hasStroke, &fRule, &sRule, &targetIdx, &restoreIdx, &needFillCol, &needStrokeCol);
    if (!apply) {
        oe5aFlushPath(ctx, p);
        next(ctx, base->chain);
        return;
    }
    if (p->pathDirty) {
        ++p->rc->refused;
        oe5aFlushPath(ctx, p);
        next(ctx, base->chain);
        return;
    }
    ++p->rc->replaced;
    const bool needGs = targetIdx != restoreIdx;
    if (p->pendingClip == kOeClipNone) {
        base->chain->op_q(ctx, base->chain);
        if (needGs) {
            base->chain->op_gs_begin(ctx, base->chain, p->gsNames[targetIdx], p->gsStates[targetIdx]);
            base->chain->op_gs_end(ctx, base->chain);
        }
        if (needFillCol) oe5aEmitRuleColor(ctx, base->chain, *fRule, true);
        if (needStrokeCol) oe5aEmitRuleColor(ctx, base->chain, *sRule, false);
        oe5aFlushPath(ctx, p);
        next(ctx, base->chain);
        base->chain->op_Q(ctx, base->chain);
    } else {
        if (needGs) {
            base->chain->op_gs_begin(ctx, base->chain, p->gsNames[targetIdx], p->gsStates[targetIdx]);
            base->chain->op_gs_end(ctx, base->chain);
        }
        if (needFillCol) oe5aEmitRuleColor(ctx, base->chain, *fRule, true);
        if (needStrokeCol) oe5aEmitRuleColor(ctx, base->chain, *sRule, false);
        oe5aFlushPath(ctx, p);
        next(ctx, base->chain);
        if (needGs) {
            base->chain->op_gs_begin(ctx, base->chain, p->gsNames[restoreIdx], p->gsStates[restoreIdx]);
            base->chain->op_gs_end(ctx, base->chain);
        }
        if (needFillCol) oe5aRestoreColor(ctx, base->chain, p->state, true);
        if (needStrokeCol) oe5aRestoreColor(ctx, base->chain, p->state, false);
    }
}

void oe5aTextShow(fz_context* ctx, pdf_processor* base, const std::function<void()>& emitShow) {
    auto* p = reinterpret_cast<Oe5aProcessor*>(base);
    if (!p->insideText) { emitShow(); return; }
    const int tm = p->state.textMode;
    const bool hasFill = (tm == 0 || tm == 2 || tm == 4 || tm == 6);
    const bool hasStroke = (tm == 1 || tm == 2 || tm == 5 || tm == 6);
    const ReplaceRule* fRule = nullptr;
    const ReplaceRule* sRule = nullptr;
    int targetIdx = 0, restoreIdx = 0;
    bool needFillCol = false, needStrokeCol = false;
    const bool apply = oe5aPrepareOp(p, hasFill, hasStroke, &fRule, &sRule, &targetIdx, &restoreIdx, &needFillCol, &needStrokeCol);
    if (!apply) {
        oe5aEndTextOverride(ctx, p);
        emitShow();
        return;
    }
    if (p->state.type3 || p->inType3Glyph) {
        oe5aEndTextOverride(ctx, p);
        ++p->rc->refused;
        emitShow();
        return;
    }
    ++p->rc->replaced;
    if (p->textOverrideActive &&
        p->textTargetIdx == targetIdx &&
        p->textRestoreFillCol == needFillCol &&
        p->textRestoreStrokeCol == needStrokeCol &&
        p->textFillRule == fRule &&
        p->textStrokeRule == sRule) {
        emitShow();
        return;
    }
    oe5aEndTextOverride(ctx, p);
    if (targetIdx != restoreIdx) {
        base->chain->op_gs_begin(ctx, base->chain, p->gsNames[targetIdx], p->gsStates[targetIdx]);
        base->chain->op_gs_end(ctx, base->chain);
    }
    if (needFillCol) oe5aEmitRuleColor(ctx, base->chain, *fRule, true);
    if (needStrokeCol) oe5aEmitRuleColor(ctx, base->chain, *sRule, false);
    p->textOverrideActive = true;
    p->textTargetIdx = targetIdx;
    p->textRestoreIdx = restoreIdx;
    p->textRestoreFillCol = needFillCol;
    p->textRestoreStrokeCol = needStrokeCol;
    p->textRestoreState = p->state;
    p->textFillRule = fRule;
    p->textStrokeRule = sRule;
    emitShow();
}

void oe5aTj(fz_context* ctx, pdf_processor* b, char* t, size_t l) { oe5aTextShow(ctx, b, [&] { b->chain->op_Tj(ctx, b->chain, t, l); }); }
void oe5aTJ(fz_context* ctx, pdf_processor* b, pdf_obj* a) { oe5aTextShow(ctx, b, [&] { b->chain->op_TJ(ctx, b->chain, a); }); }
void oe5aSquote(fz_context* ctx, pdf_processor* b, char* t, size_t l) { oe5aTextShow(ctx, b, [&] { b->chain->op_squote(ctx, b->chain, t, l); }); }
void oe5aDquote(fz_context* ctx, pdf_processor* b, float aw, float ac, char* t, size_t l) { oe5aTextShow(ctx, b, [&] { b->chain->op_dquote(ctx, b->chain, aw, ac, t, l); }); }

void oe5aM(fz_context* ctx, pdf_processor* b, float x, float y) { oe5aPushPath(ctx, reinterpret_cast<Oe5aProcessor*>(b), kOeM, x, y); }
void oe5aL(fz_context* ctx, pdf_processor* b, float x, float y) { oe5aPushPath(ctx, reinterpret_cast<Oe5aProcessor*>(b), kOeL, x, y); }
void oe5aC(fz_context* ctx, pdf_processor* b, float x1, float y1, float x2, float y2, float x3, float y3) { oe5aPushPath(ctx, reinterpret_cast<Oe5aProcessor*>(b), kOeC, x1, y1, x2, y2, x3, y3); }
void oe5aV(fz_context* ctx, pdf_processor* b, float x2, float y2, float x3, float y3) { oe5aPushPath(ctx, reinterpret_cast<Oe5aProcessor*>(b), kOeV, x2, y2, x3, y3); }
void oe5aY(fz_context* ctx, pdf_processor* b, float x1, float y1, float x3, float y3) { oe5aPushPath(ctx, reinterpret_cast<Oe5aProcessor*>(b), kOeY, x1, y1, x3, y3); }
void oe5aH(fz_context* ctx, pdf_processor* b) { oe5aPushPath(ctx, reinterpret_cast<Oe5aProcessor*>(b), kOeH); }
void oe5aRe(fz_context* ctx, pdf_processor* b, float x, float y, float w, float h) { oe5aPushPath(ctx, reinterpret_cast<Oe5aProcessor*>(b), kOeRe, x, y, w, h); }
void oe5aW(fz_context*, pdf_processor* b) { reinterpret_cast<Oe5aProcessor*>(b)->pendingClip = kOeClipNz; }
void oe5aWstar(fz_context*, pdf_processor* b) { reinterpret_cast<Oe5aProcessor*>(b)->pendingClip = kOeClipEo; }
void oe5aN(fz_context* ctx, pdf_processor* b) { oe5aFlushPath(ctx, reinterpret_cast<Oe5aProcessor*>(b)); b->chain->op_n(ctx, b->chain); }

#define OE5A_PAINT(nm, f, s) void oe5a_##nm(fz_context* ctx, pdf_processor* pr) { oe5aPaint(ctx, pr, pr->chain->op_##nm, f, s); }
OE5A_PAINT(S, false, true) OE5A_PAINT(s, false, true)
OE5A_PAINT(F, true, false) OE5A_PAINT(f, true, false) OE5A_PAINT(fstar, true, false)
OE5A_PAINT(B, true, true) OE5A_PAINT(Bstar, true, true) OE5A_PAINT(b, true, true) OE5A_PAINT(bstar, true, true)
#undef OE5A_PAINT

pdf_processor* createOe5aProcessor(fz_context* ctx, pdf_document* doc, pdf_processor* chain,
                                   int, fz_matrix, pdf_filter_options*, void* data) {
    auto* p = static_cast<Oe5aProcessor*>(pdf_new_processor(ctx, sizeof(Oe5aProcessor)));
    p->doc = doc;
    p->rc = static_cast<RewriteCtx*>(data);
    p->super.chain = chain;
    p->super.reset_processor = oe5aReset;
    p->super.push_resources = oe5aPushRes;
    p->super.pop_resources = oe5aPopRes;
    p->super.drop_processor = oe5aDrop;
    p->super.op_q = oe5aQ; p->super.op_Q = oe5aEndQ; p->super.op_cm = oe5aCm;
    p->super.op_k = oe5aFillK; p->super.op_K = oe5aStrokeK;
    p->super.op_g = oe5aFillG; p->super.op_G = oe5aStrokeG;
    p->super.op_rg = oe5aFillRgb; p->super.op_RG = oe5aStrokeRgb;
    p->super.op_cs = oe5aFillCs; p->super.op_CS = oe5aStrokeCs;
    p->super.op_sc_color = oe5aFillColor; p->super.op_SC_color = oe5aStrokeColor;
    p->super.op_sc_pattern = oe5aFillPattern; p->super.op_SC_pattern = oe5aStrokePattern;
    p->super.op_sc_shade = oe5aFillShade; p->super.op_SC_shade = oe5aStrokeShade;
    p->super.op_gs_begin = oe5aGsBegin; p->super.op_gs_end = oe5aGsEnd;
    p->super.op_gs_op = oe5aGsOp; p->super.op_gs_OP = oe5aGsStrokeOp; p->super.op_gs_OPM = oe5aGsOpm;
    p->super.op_Tr = oe5aTr; p->super.op_Tf = oe5aTf; p->super.op_d0 = oe5aD0; p->super.op_d1 = oe5aD1;
    p->super.op_BT = oe5aBt; p->super.op_ET = oe5aEt;
    p->super.op_Tj = oe5aTj; p->super.op_TJ = oe5aTJ;
    p->super.op_squote = oe5aSquote; p->super.op_dquote = oe5aDquote;
    p->super.op_Do_image = oe5aImage;
    p->super.op_m = oe5aM; p->super.op_l = oe5aL; p->super.op_c = oe5aC;
    p->super.op_v = oe5aV; p->super.op_y = oe5aY; p->super.op_h = oe5aH; p->super.op_re = oe5aRe;
    p->super.op_W = oe5aW; p->super.op_Wstar = oe5aWstar; p->super.op_n = oe5aN;
    p->super.op_S = oe5a_S; p->super.op_s = oe5a_s;
    p->super.op_F = oe5a_F; p->super.op_f = oe5a_f; p->super.op_fstar = oe5a_fstar;
    p->super.op_B = oe5a_B; p->super.op_Bstar = oe5a_Bstar; p->super.op_b = oe5a_b; p->super.op_bstar = oe5a_bstar;
    for (int i = 0; i < 8; ++i) {
        p->gsStates[i] = pdf_new_dict(ctx, doc, 3);
        pdf_dict_put_bool(ctx, p->gsStates[i], PDF_NAME(op), (i & 4) ? 1 : 0);
        pdf_dict_put_bool(ctx, p->gsStates[i], PDF_NAME(OP), (i & 2) ? 1 : 0);
        pdf_dict_put_int(ctx, p->gsStates[i], PDF_NAME(OPM), (i & 1) ? 1 : 0);
    }
    return &p->super;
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
    pdf_obj* originalResources = nullptr;
    int done = 0;
    int reportedErrors = 0;
    if (rc->explicitOnly) fz_set_error_callback(ctx, countPdfError, &reportedErrors);
    bool ok = false;
    fz_var(doc);
    fz_var(page);
    fz_var(originalResources);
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

        if (rc->needsOe5a) {
            list[0].filter = createOe5aProcessor;
            list[0].options = rc;
        } else {
            list[0].filter = pdf_new_color_filter;
            list[0].options = &copts;
        }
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
            if (rc->explicitOnly) {
                const bool changesColour = std::any_of(rc->rules->begin(), rc->rules->end(),
                    [](const ReplaceRule& rule) { return rule.changeColor; });
                checkReplacementResources(ctx, pdf_page_resources(ctx, page), changesColour);
            }
            rc->beforePage = rc->replaced;
            rc->stencil = false;
            options.no_update = 0;
            if (rc->spotTint || rc->explicitOnly)
                originalResources = pdf_keep_obj(ctx, pdf_page_resources(ctx, page));
            pdf_filter_page_contents(ctx, doc, page, &options);
            if ((rc->spotTint || rc->explicitOnly) && !options.no_update)
                retainSpotPageResources(ctx, originalResources, pdf_page_resources(ctx, page));
            pdf_drop_obj(ctx, originalResources);
            originalResources = nullptr;
            if (rc->explicitOnly && rc->stencil && !options.no_update)
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "A stencil image uses the current paint colour; safe replacement is unavailable.");
            if (rc->refused > 0)
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "Overprint or channel-scoped replacement cannot be safely isolated on page %d.", i + 1);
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
        pdf_drop_obj(ctx, originalResources);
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

bool verifyOe5aObjects(const std::string& inPath, const std::string& outPath,
                       const std::vector<ReplaceRule>& rules, const CancellationToken& cancel,
                       std::string* error) {
    PdfSeparationEngine before, after;
    if (!before.loadDocument(inPath, error) || !after.loadDocument(outPath, error)) return false;
    if (before.pageCount() != after.pageCount()) {
        if (error) *error = "Output page count differs during overprint verification.";
        return false;
    }
    for (int i = 0; i < before.pageCount(); ++i) {
        if (cancel.isCancellationRequested()) {
            if (error) *error = "Overprint verification cancelled.";
            return false;
        }
        PageObjects a, b;
        if (!before.scanObjects(i, &a, error) || !after.scanObjects(i, &b, error)) return false;
        if (a.truncated || b.truncated || a.objects.size() != b.objects.size()) {
            if (error) *error = "The reopened output objects could not be verified.";
            return false;
        }
        for (size_t j = 0; j < a.objects.size(); ++j) {
            const auto& x = a.objects[j];
            const auto& y = b.objects[j];
            const ReplaceRule* fRule = x.fill.present ? nullptr : nullptr;
            (void)fRule;
            bool expFillOp = x.fillOverprint;
            bool expStrokeOp = x.strokeOverprint;
            int expOpm = x.opm;
            ObjColor expFill = x.fill;
            ObjColor expStroke = x.stroke;
            auto matchRule = [&](const ObjColor& c, bool isFill) -> const ReplaceRule* {
                if (!c.present) return nullptr;
                for (const auto& r : rules) {
                    if (isFill && r.channelScope == ReplaceRule::ChannelScope::StrokeOnly) continue;
                    if (!isFill && r.channelScope == ReplaceRule::ChannelScope::FillOnly) continue;
                    if (r.mode == ReplaceRule::Mode::SetCmyk && sameColor(r.source, c, r.tolerance))
                        return &r;
                }
                return nullptr;
            };
            const ReplaceRule* fr = matchRule(x.fill, true);
            const ReplaceRule* sr = matchRule(x.stroke, false);
            if (fr) {
                if (fr->changeColor) {
                    expFill.comps.assign(fr->cmyk, fr->cmyk + 4);
                }
                if (fr->fillOverprint == ReplaceRule::OverprintChange::Enable) expFillOp = true;
                else if (fr->fillOverprint == ReplaceRule::OverprintChange::Disable) expFillOp = false;
                if (fr->opm == ReplaceRule::OpmChange::Zero) expOpm = 0;
                else if (fr->opm == ReplaceRule::OpmChange::One) expOpm = 1;
            }
            if (sr) {
                if (sr->changeColor) {
                    expStroke.comps.assign(sr->cmyk, sr->cmyk + 4);
                }
                if (sr->strokeOverprint == ReplaceRule::OverprintChange::Enable) expStrokeOp = true;
                else if (sr->strokeOverprint == ReplaceRule::OverprintChange::Disable) expStrokeOp = false;
                if (sr->opm == ReplaceRule::OpmChange::Zero) expOpm = 0;
                else if (sr->opm == ReplaceRule::OpmChange::One) expOpm = 1;
            }
            const bool opmAllowedOnNonOverprinting =
                !fr && !sr && !x.fillOverprint && !x.strokeOverprint &&
                std::any_of(rules.begin(), rules.end(), [&](const ReplaceRule& r) {
                    return (r.opm == ReplaceRule::OpmChange::Zero && y.opm == 0) ||
                           (r.opm == ReplaceRule::OpmChange::One && y.opm == 1);
                });
            const bool matchesExpected =
                (x.kind == y.kind &&
                 (!expFill.present || sameColor(expFill, y.fill, 2e-4f)) &&
                 (!expStroke.present || sameColor(expStroke, y.stroke, 2e-4f)) &&
                 y.fillOverprint == expFillOp && y.strokeOverprint == expStrokeOp &&
                 (!x.opmKnown || (y.opmKnown && (y.opm == expOpm || opmAllowedOnNonOverprinting))));
            const bool unchangedInForm =
                (x.kind == y.kind &&
                 (!x.fill.present || sameColor(x.fill, y.fill, 2e-4f)) &&
                 (!x.stroke.present || sameColor(x.stroke, y.stroke, 2e-4f)) &&
                 y.fillOverprint == x.fillOverprint && y.strokeOverprint == x.strokeOverprint &&
                 (!x.opmKnown || (y.opmKnown && y.opm == x.opm)));
            if (!matchesExpected && !unchangedInForm) {
                if (error) *error = "A reopened object colour or overprint state did not match the requested rule.";
                return false;
            }
        }
    }
    return true;
}

/**
 * Compares every painted object of the reopened result with the original. A matched colour must
 * have become the requested one (or have stayed, where the filter cannot reach it), and nothing
 * else may have changed: MuPDF's colour filter writes an explicit black into nested artwork that
 * takes its colour from the page around it.
 */
bool verifySpotConversion(const std::string& inPath, const std::string& outPath,
                             const std::vector<ReplaceRule>& rules, const CancellationToken& cancel,
                             std::string* error) {
    const auto fail = [error](const std::string& reason) {
        if (error) *error = reason;
        return false;
    };
    PdfSeparationEngine before, after;
    if (!before.loadDocument(inPath, error) || !after.loadDocument(outPath, error)) return false;
    if (before.pageCount() != after.pageCount()) return fail("The result has a different number of pages.");
    const auto colourOk = [&rules](const ObjColor& was, const ObjColor& now) {
        if (was.present != now.present) return false;
        if (!was.present || sameColor(was, now, 2e-4f)) return true;
        const ReplaceRule* rule = firstMatchingRule(rules, was);
        if (!rule || now.kind != ColorSpaceKind::Cmyk || now.comps.size() != 4) return false;
        if (!isSpotToCmykRule(*rule)) return true;  // ConvertToCmyk: MuPDF's own conversion
        for (size_t i = 0; i < 4; ++i)
            if (std::fabs(now.comps[i] - rule->cmyk[i] * std::clamp(was.comps[0], 0.f, 1.f)) > 5e-4f) return false;
        return true;
    };
    const auto same = [&colourOk](const std::vector<PageObject>& a, const std::vector<PageObject>& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            const auto& x = a[i];
            const auto& y = b[i];
            const auto close = [](float p, float q) { return std::fabs(p - q) <= 0.1f; };
            if (x.kind != y.kind || !colourOk(x.fill, y.fill) || !colourOk(x.stroke, y.stroke) ||
                x.fillOverprint != y.fillOverprint || x.strokeOverprint != y.strokeOverprint || x.opm != y.opm ||
                std::fabs(x.alpha - y.alpha) > 1e-3f || !close(x.x0, y.x0) || !close(x.y0, y.y0) ||
                !close(x.x1, y.x1) || !close(x.y1, y.y1)) return false;
        }
        return true;
    };
    for (int i = 0; i < before.pageCount(); ++i) {
        if (cancel.isCancellationRequested()) return fail("Colour replacement cancelled.");
        PageObjects a, b;
        if (!before.scanObjects(i, &a, error) || !after.scanObjects(i, &b, error)) return false;
        const std::string page = std::to_string(i + 1);
        if (a.truncated || b.truncated)
            return fail("Page " + page + " has too many objects to check the result, so no spot was replaced.");
        if (!same(a.objects, b.objects) || !same(a.patternArtwork, b.patternArtwork))
            return fail("The spot cannot be replaced safely: on page " + page +
                        ", other artwork would change too. This usually happens when grouped artwork takes its "
                        "colour from the page around it.");
    }
    return true;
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
    const auto modern = [](const ReplaceRule& rule) {
        return rule.deviceCmykOnly || rule.mode == ReplaceRule::Mode::SetSpotTint;
    };
    rc.explicitOnly = modern(rules.front());
    rc.spotTint = std::any_of(rules.begin(), rules.end(), [](const ReplaceRule& rule) {
        return rule.mode == ReplaceRule::Mode::SetSpotTint;
    });
    rc.needsOe5a = rc.explicitOnly && std::any_of(rules.begin(), rules.end(), [](const ReplaceRule& rule) {
        return hasOverprintChange(rule) || !rule.changeColor ||
               rule.channelScope != ReplaceRule::ChannelScope::FillAndStroke;
    });
    for (const auto& rule : rules) {
        const auto validOp = [](ReplaceRule::OverprintChange v) {
            return v == ReplaceRule::OverprintChange::Preserve ||
                   v == ReplaceRule::OverprintChange::Enable ||
                   v == ReplaceRule::OverprintChange::Disable;
        };
        const auto validOpm = [](ReplaceRule::OpmChange v) {
            return v == ReplaceRule::OpmChange::Preserve || v == ReplaceRule::OpmChange::Zero ||
                   v == ReplaceRule::OpmChange::One;
        };
        const auto validScope = [](ReplaceRule::ChannelScope v) {
            return v == ReplaceRule::ChannelScope::FillAndStroke ||
                   v == ReplaceRule::ChannelScope::FillOnly ||
                   v == ReplaceRule::ChannelScope::StrokeOnly;
        };
        if (!validOp(rule.fillOverprint) || !validOp(rule.strokeOverprint) ||
            !validOpm(rule.opm) || !validScope(rule.channelScope) || isNoOpRule(rule)) {
            if (error) *error = "Invalid or no-op replacement rule.";
            return false;
        }
        if (rule.channelScope == ReplaceRule::ChannelScope::FillOnly &&
            rule.strokeOverprint != ReplaceRule::OverprintChange::Preserve) {
            if (error) *error = "Incompatible Fill-only scope with stroke overprint change.";
            return false;
        }
        if (rule.channelScope == ReplaceRule::ChannelScope::StrokeOnly &&
            rule.fillOverprint != ReplaceRule::OverprintChange::Preserve) {
            if (error) *error = "Incompatible Stroke-only scope with fill overprint change.";
            return false;
        }
        if (!rc.explicitOnly && (hasOverprintChange(rule) || !rule.changeColor ||
                                 rule.channelScope != ReplaceRule::ChannelScope::FillAndStroke)) {
            if (error) *error = "Overprint and channel-scoped editing are unsupported for legacy spot-to-CMYK conversion.";
            return false;
        }
    }
#ifdef _WIN32
    const SourceReadGuard lock(rc.spotTint ? inPath : std::string{});
    if (rc.spotTint && !lock.locked()) {
        if (error) *error = "The original PDF could not be held for read-only spot tint replacement.";
        return false;
    }
#endif
    SpotTintEligibility spot;
    for (const auto& rule : rules) {
        if (modern(rule) != rc.explicitOnly) {
            if (error) *error = "Preview and save CMYK matching and legacy colour conversion in separate passes.";
            return false;
        }
        if (rule.mode == ReplaceRule::Mode::SetSpotTint) {
            if (spot.sourceSha256.empty() && spot.reason.empty())
                spot = inspectSpotTintEligibility(inPath, cancel);
            if (!spotTintRuleEligible(spot, rule, error)) return false;
            continue;
        }
        const auto invalid = [](float v) { return !std::isfinite(v) || v < 0.f || v > 1.f; };
        if (isSpotToCmykRule(rule)) {
            if (!rule.source.present || rule.source.colorants.size() != 1 || rule.source.colorants[0].empty() ||
                rule.source.colorants[0] == "All" || rule.source.colorants[0] == "None" ||
                std::any_of(rule.cmyk, rule.cmyk + 4, invalid)) {
                if (error) *error = "Invalid spot to CMYK replacement rule.";
                return false;
            }
            rc.spotToCmyk = true;
        }
        if (!rc.explicitOnly) continue;
        if (rule.mode != ReplaceRule::Mode::SetCmyk || rule.anyTint || rule.anySpot ||
            !rule.source.present || rule.source.kind != ColorSpaceKind::Cmyk ||
            !rule.source.colorants.empty() || rule.source.comps.size() != 4 ||
            std::any_of(rule.source.comps.begin(), rule.source.comps.end(), invalid) ||
            std::any_of(rule.cmyk, rule.cmyk + 4, invalid) || invalid(rule.tolerance)) {
            if (error) *error = "Invalid DeviceCMYK replacement rule.";
            return false;
        }
    }

    if (rc.spotToCmyk) {
        SpotInkReport report;
        if (!inspectSpotInks(inPath, &report, error, cancel)) return false;
        if (report.substitutesDeviceCmyk) {
            if (error) *error = "This PDF gives CMYK values another meaning (DefaultCMYK), so a spot cannot be "
                                "replaced with CMYK values.";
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
        if (rc.spotTint) {
            std::error_code removeError;
            std::filesystem::remove(std::filesystem::u8path(outPath), removeError);
            if (removeError && error) *error += "\nCould not remove: " + outPath;
        }
        return false;
    }
    if (rc.spotTint && !verifySpotTintOutput(inPath, outPath, spot, rules, cancel, error)) {
        std::error_code removeError;
        std::filesystem::remove(std::filesystem::u8path(outPath), removeError);
        if (removeError && error) *error += "\nCould not remove: " + outPath;
        return false;
    }
    if (!rc.spotTint && rc.needsOe5a && !verifyOe5aObjects(inPath, outPath, rules, cancel, error)) {
        std::error_code removeError;
        std::filesystem::remove(std::filesystem::u8path(outPath), removeError);
        if (removeError && error) *error += "\nCould not remove: " + outPath;
        return false;
    }

    std::vector<std::string> spotsLeft;
    if (!rc.explicitOnly) {
        SpotInkReport report;
        if (!verifySpotConversion(inPath, outPath, rules, cancel, error) ||
            (rc.spotToCmyk && !inspectSpotInks(outPath, &report, error, cancel))) {
            std::error_code removeError;
            std::filesystem::remove(std::filesystem::u8path(outPath), removeError);
            if (removeError && error) *error += "\nCould not remove: " + outPath;
            return false;
        }
        for (const auto& rule : rules) {
            if (!isSpotToCmykRule(rule)) continue;
            const auto ink = report.inks.find(rule.source.colorants[0]);
            if (ink == report.inks.end()) continue;
            const auto uses = describeUsesOutsideReplacement(ink->second);
            spotsLeft.push_back(ink->first + " (" + (uses.empty() ? "pattern or special artwork" : uses) + ")");
        }
    }

    if (stats) {
        stats->spotsLeft = std::move(spotsLeft);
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
#ifdef _WIN32
    const bool spot = std::any_of(rules.begin(), rules.end(), [](const ReplaceRule& rule) {
        return rule.mode == ReplaceRule::Mode::SetSpotTint;
    });
    const SourceReadGuard sourceLock(spot ? input : std::string{});
    if (spot && !sourceLock.locked()) return fail("The original PDF could not be held for verified spot tint publication.");
#endif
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
