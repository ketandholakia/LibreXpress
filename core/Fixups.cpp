#include "Fixups.h"
#include "Bleed.h"
#include "MupdfContext.h"
#include "SpotPlateCompare.h"
#include "TextOutline.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#endif

namespace pdffix {
namespace {
#if PDFFIX_HAVE_MUPDF
// MuPDF's recursive cleaner also visits tiling patterns and Type 3 CharProcs. They are not
// ordinary page paths: a safe document-wide hairline edit must not silently change glyphs or
// pattern cells that the page-object scanner cannot count. Conservatively leave the selected
// fix-up untouched when either unsupported stream type is present anywhere in the document.
bool unsupportedStreams(const std::string& path, bool* tiling, bool* type3,
                        std::string* error) {
    *tiling = *type3 = false;
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        if (error) *error = "Cannot create MuPDF context for stream safety check.";
        return false;
    }
    pdf_document* doc = nullptr;
    pdf_obj* obj = nullptr;
    bool ok = false;
    char message[512] = {};
    fz_var(doc); fz_var(obj);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path.c_str());
        const int count = pdf_count_objects(ctx, doc);
        for (int n = 1; n < count; ++n) {
            obj = pdf_load_object(ctx, doc, n);
            if (pdf_dict_get_int(ctx, obj, PDF_NAME(PatternType)) == 1)
                *tiling = true;
            if (pdf_name_eq(ctx, pdf_dict_get(ctx, obj, PDF_NAME(Subtype)), PDF_NAME(Type3)))
                *type3 = true;
            pdf_drop_obj(ctx, obj); obj = nullptr;
        }
        ok = true;
    }
    fz_always(ctx) {
        pdf_drop_obj(ctx, obj);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        std::snprintf(message, sizeof(message), "%s", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    if (!ok && error) *error = message[0] ? message : "Could not inspect document streams.";
    return ok;
}
bool previewSkippedOperators(const std::string& input, const PreflightProfile& profile,
                             const FixupSelection& selection, int* skippedText, int* skippedForms,
                             std::string* error);

std::string serializePdfObj(fz_context* ctx, pdf_obj* obj) {
    if (!obj) return "<null>";
    char buf[4096];
    size_t len = 0;
    char* s = pdf_sprint_obj(ctx, buf, sizeof(buf), &len, obj, 1, 0);
    if (!s) return "<err>";
    std::string out(s, len);
    if (s != buf) fz_free(ctx, s);
    return out;
}

std::string spotDefinitionFingerprint(fz_context* ctx, pdf_obj* cs) {
    if (!cs || !pdf_is_array(ctx, cs) || pdf_array_len(ctx, cs) != 4) return {};
    pdf_obj* alt = pdf_array_get(ctx, cs, 2);
    pdf_obj* fn = pdf_array_get(ctx, cs, 3);
    if (!alt || pdf_is_null(ctx, alt) || !fn || pdf_is_null(ctx, fn)) return {};
    std::string fp = serializePdfObj(ctx, alt) + "|" + serializePdfObj(ctx, fn);
    if (fn && pdf_is_stream(ctx, fn)) {
        fz_buffer* buf = pdf_load_stream(ctx, fn);
        if (buf) {
            unsigned char* data = nullptr;
            const size_t len = fz_buffer_storage(ctx, buf, &data);
            constexpr size_t kMaxTintStreamBytes = 1u << 20;
            if (len > kMaxTintStreamBytes) {
                fz_drop_buffer(ctx, buf);
                fz_throw(ctx, FZ_ERROR_LIMIT, "Spot tint-transform stream exceeds 1 MiB safety limit.");
            }
            fp += "|stream:" + std::to_string(len) + ":";
            if (data && len > 0) {
                fp.append(reinterpret_cast<const char*>(data), len);
            }
            fz_drop_buffer(ctx, buf);
        }
    }
    return fp;
}

bool checkSpotMappingConflicts(const std::string& path,
                               const std::map<std::string, std::string>& spotNames,
                               std::string* error) {
    if (spotNames.empty()) return true;
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        if (error) *error = "Cannot create MuPDF context for spot-definition check.";
        return false;
    }
    pdf_document* doc = nullptr;
    pdf_obj* obj = nullptr;
    bool ok = true;
    char message[512] = {};
    std::map<std::string, std::string> fingerprints;
    std::set<std::string> watched;
    for (const auto& [src, dst] : spotNames) {
        watched.insert(src);
        watched.insert(dst);
    }
    fz_var(doc);
    fz_var(obj);
    auto failMsg = [&](const std::string& m) {
        if (ok) {
            ok = false;
            std::snprintf(message, sizeof(message), "%s", m.c_str());
        }
    };
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path.c_str());
    }
    fz_catch(ctx) {
        failMsg(fz_caught_message(ctx));
    }
    if (ok && doc) {
        const int count = pdf_count_objects(ctx, doc);
        auto inspectCs = [&](pdf_obj* cs) {
            if (!ok || !cs || !pdf_is_array(ctx, cs) || pdf_array_len(ctx, cs) < 2) return;
            pdf_obj* kind = pdf_array_get(ctx, cs, 0);
            if (pdf_name_eq(ctx, kind, PDF_NAME(DeviceN))) {
                pdf_obj* names = pdf_array_get(ctx, cs, 1);
                if (pdf_is_array(ctx, names)) {
                    const int nlen = pdf_array_len(ctx, names);
                    for (int k = 0; k < nlen; ++k) {
                        const char* name = pdf_array_get_name(ctx, names, k);
                        if (name && watched.count(name)) {
                            failMsg(std::string("Spot '") + name +
                                    "' is used in a DeviceN colour space and cannot be mapped safely.");
                            return;
                        }
                    }
                }
                return;
            }
            if (!pdf_name_eq(ctx, kind, PDF_NAME(Separation))) return;
            const char* name = pdf_array_get_name(ctx, cs, 1);
            if (!name || !watched.count(name)) return;
            const std::string fp = spotDefinitionFingerprint(ctx, cs);
            if (fp.empty()) {
                failMsg(std::string("Malformed Separation colour-space definition for '") + name +
                        "'; cannot map safely.");
                return;
            }
            auto it = fingerprints.find(name);
            if (it == fingerprints.end()) {
                fingerprints.emplace(name, fp);
            } else if (it->second != fp) {
                failMsg(std::string("Conflicting spot-colour definitions for '") + name +
                        "' (different alternate colour space or tint transform); cannot map safely.");
            }
        };
        for (int n = 1; n < count && ok; ++n) {
            fz_try(ctx) {
                obj = pdf_load_object(ctx, doc, n);
            }
            fz_catch(ctx) {
                obj = nullptr;
                failMsg(fz_caught_message(ctx));
            }
            if (!ok) break;
            if (pdf_is_array(ctx, obj)) {
                inspectCs(obj);
            } else if (pdf_is_dict(ctx, obj)) {
                auto inspectCsDict = [&](pdf_obj* csDict) {
                    if (!ok || !pdf_is_dict(ctx, csDict)) return;
                    const int dlen = pdf_dict_len(ctx, csDict);
                    for (int k = 0; k < dlen && ok; ++k) {
                        inspectCs(pdf_dict_get_val(ctx, csDict, k));
                    }
                };
                inspectCsDict(pdf_dict_get(ctx, obj, PDF_NAME(ColorSpace)));
                pdf_obj* resDict = pdf_dict_get(ctx, obj, PDF_NAME(Resources));
                if (pdf_is_dict(ctx, resDict)) {
                    inspectCsDict(pdf_dict_get(ctx, resDict, PDF_NAME(ColorSpace)));
                }
            }
            pdf_drop_obj(ctx, obj);
            obj = nullptr;
        }
        if (ok) {
            for (const auto& [src, dst] : spotNames) {
                auto itSrc = fingerprints.find(src);
                auto itDst = fingerprints.find(dst);
                if (itSrc != fingerprints.end() && itDst != fingerprints.end() &&
                    itSrc->second != itDst->second) {
                    failMsg("Conflicting spot-colour definitions between '" + src + "' and '" + dst +
                            "'; cannot map safely.");
                    break;
                }
            }
        }
    }
    if (obj) pdf_drop_obj(ctx, obj);
    if (doc) fz_drop_document(ctx, &doc->super);
    fz_drop_context(ctx);
    if (!ok && error) *error = message[0] ? message : "Spot-colour definition conflict.";
    return ok;
}
#endif
std::string normalized(const std::string& text) {
    std::string result;
    for (unsigned char c : text)
        if (std::isalnum(c)) result.push_back(static_cast<char>(std::toupper(c)));
    if (!result.empty() && (result.back() == 'C' || result.back() == 'U' || result.back() == 'M'))
        result.pop_back();
    return result;
}
}  // namespace
bool isDielineSpot(const std::string& ink, const PreflightProfile& profile) {
    return std::any_of(profile.dielineSpotNames.begin(), profile.dielineSpotNames.end(),
                       [&](const std::string& name) { return normalized(ink) == normalized(name); });
}
namespace {
bool dieName(const ObjColor& color, const PreflightProfile& profile) {
    if (!color.present || (color.kind != ColorSpaceKind::Separation &&
                           color.kind != ColorSpaceKind::DeviceN)) return false;
    for (const auto& ink : color.colorants)
        if (isDielineSpot(ink, profile)) return true;
    return false;
}
bool black(const ObjColor& color) {
    return color.present && color.kind == ColorSpaceKind::Cmyk && color.comps.size() == 4 &&
           color.comps[0] <= .001f && color.comps[1] <= .001f &&
           color.comps[2] <= .001f && color.comps[3] >= .999f;
}
FixupCount* find(FixupReport* report, const char* key) {
    for (auto& count : report->fixes) if (count.name == key) return &count;
    return nullptr;
}
const char* findingFor(const std::string& name) {
    if (name == "hairline") return "hairline";
    if (name == "black-text-overprint") return "black-text-no-overprint";
    if (name == "dieline-overprint") return "dieline-not-overprint";
    return "spot-duplicates";
}
int occurrences(const std::vector<PreflightFinding>& findings, const char* code) {
    int result = 0;
    for (const auto& finding : findings)
        if (finding.code == code) result += static_cast<int>(finding.objectIds.size());
    return result;
}
// Overprint deliberately changes non-target ink plates wherever the overprinted art overlaps
// them: the knockout is removed, so the underlying ink stays. Requiring an exact 0% difference
// on every plate would reject a correct fix. Instead, require the target plate to be untouched
// and every difference on another plate to sit under target ink.
bool overprintPlatesIntact(const PageSeparation& a, const PageSeparation& b,
                           const std::vector<std::string>& targets, std::string* note) {
    auto fail = [&](const std::string& message) {
        if (note) *note = message;
        return false;
    };
    if (a.widthPx != b.widthPx || a.heightPx != b.heightPx || a.widthPx <= 0 ||
        a.heightPx <= 0)
        return fail("The two renders have different sizes.");
    if (a.planes.size() != b.planes.size())
        return fail("The two renders have a different number of ink plates.");
    std::vector<int> targetPlates;
    for (size_t i = 0; i < a.planes.size(); ++i) {
        if (a.planes[i].name != b.planes[i].name)
            return fail("Ink plate \"" + a.planes[i].name + "\" does not match.");
        for (const auto& target : targets)
            if (a.planes[i].name == target) targetPlates.push_back(static_cast<int>(i));
    }
    if (targetPlates.empty()) {
        // No target plate on this page: the page must be untouched.
        for (size_t i = 0; i < a.planes.size(); ++i)
            if (a.planes[i].pixels != b.planes[i].pixels)
                return fail("Ink plate \"" + a.planes[i].name +
                            "\" changed on a page with no target ink.");
        return true;
    }
    const size_t pixels = static_cast<size_t>(a.widthPx) * static_cast<size_t>(a.heightPx);
    for (int index : targetPlates) {
        if (a.planes[index].pixels != b.planes[index].pixels)
            return fail("The target ink plate \"" + a.planes[index].name + "\" changed.");
    }
    std::vector<uint8_t> covered(pixels, 0);
    size_t coveredPixels = 0;
    for (int index : targetPlates) {
        const auto& pixelsAfter = b.planes[index].pixels;
        for (size_t k = 0; k < pixels && k < pixelsAfter.size(); ++k) {
            if (pixelsAfter[k] && !covered[k]) {
                covered[k] = 1;
                ++coveredPixels;
            }
        }
    }
    if (!coveredPixels) {
        // The target ink plate exists but is blank here; nothing may change.
        for (size_t i = 0; i < a.planes.size(); ++i)
            if (a.planes[i].pixels != b.planes[i].pixels)
                return fail("Ink plate \"" + a.planes[i].name +
                            "\" changed on a page with no target ink coverage.");
        return true;
    }
    for (size_t i = 0; i < a.planes.size(); ++i) {
        bool target = false;
        for (int index : targetPlates) target = target || static_cast<int>(i) == index;
        if (target) continue;
        const auto& before = a.planes[i].pixels;
        const auto& after = b.planes[i].pixels;
        for (size_t k = 0; k < pixels && k < before.size() && k < after.size(); ++k) {
            if (before[k] == after[k]) continue;
            if (covered[k]) continue;
            const int x = static_cast<int>(k % a.widthPx);
            const int y = static_cast<int>(k / a.widthPx);
            bool nearCovered = false;
            if (std::abs(static_cast<int>(before[k]) - static_cast<int>(after[k])) <= 8) {
                for (int dy = -1; dy <= 1 && !nearCovered; ++dy) {
                    const int yy = y + dy;
                    if (yy < 0 || yy >= a.heightPx) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx;
                        if (xx < 0 || xx >= a.widthPx) continue;
                        if (covered[static_cast<size_t>(yy) * a.widthPx + xx]) {
                            nearCovered = true;
                            break;
                        }
                    }
                }
            }
            if (nearCovered) continue;
            char where[160];
            std::snprintf(where, sizeof(where), "%s changed outside the target ink at (%d, %d).",
                          a.planes[i].name.c_str(), x, y);
            return fail(where);
        }
    }
    return true;
}
}
std::string formatFixupReport(const FixupReport& report) {
    std::ostringstream out;
    out << "Document-wide fix-ups (" << report.pages << " pages)\n";
    for (const auto& fix : report.fixes) {
        if (fix.name == "bleed") {
            out << fix.name << ": will fix " << fix.willChange << " pages, fixed "
                << fix.changed << ", skipped " << fix.skipped << ". "
                << (fix.verified ? "Verified. " : "Not verified. ") << fix.verification << '\n';
        } else {
            out << fix.name << ": will change " << fix.willChange << " objects, changed "
                << fix.changed << ", skipped " << fix.skipped << ". "
                << (fix.verified ? "Verified. " : "Not verified. ") << fix.verification << '\n';
        }
        for (const auto& reason : fix.reasons) out << "  skipped: " << reason << '\n';
    }
    if (report.appearanceExpectedToChange)
        out << "Hairline thickening: appearance is expected to change.\n";
    if (report.trimContentScaledByDesign)
        out << "Bleed (scale artwork): the trim content is scaled by design.\n";
    return out.str();
}
bool previewFixups(const std::string& input, const PreflightProfile& profile,
                   const FixupSelection& selection, FixupReport* report, std::string* error) {
    if (!report) { if (error) *error = "Missing result report."; return false; }
    *report = {};
    if (selection.hairlines) report->fixes.push_back({"hairline"});
    if (selection.blackText) report->fixes.push_back({"black-text-overprint"});
    if (selection.dielines) report->fixes.push_back({"dieline-overprint"});
    if (selection.spotMapping) report->fixes.push_back({"spot-mapping"});
    if (selection.bleed) report->fixes.push_back({"bleed"});
    if (report->fixes.empty()) { if (error) *error = "No fix-up selected."; return false; }
    if (selection.spotMapping && selection.spotNames.empty()) {
        if (error) *error = "Spot mapping requires an explicit source and destination.";
        return false;
    }
    if (selection.spotMapping)
        for (const auto& [source, destination] : selection.spotNames)
            if (source.empty() || destination.empty() || source == destination) {
                if (error) *error = "Spot mapping requires distinct, nonempty source and destination names.";
                return false;
            }
#if PDFFIX_HAVE_MUPDF
    if (selection.spotMapping && !checkSpotMappingConflicts(input, selection.spotNames, error))
        return false;
#endif
    PdfSeparationEngine engine;
    if (!engine.loadDocument(input, error)) return false;
    report->pages = engine.pageCount();
    report->appearanceExpectedToChange = false;
#if PDFFIX_HAVE_MUPDF
    bool tiling = false, type3 = false;
    if (!unsupportedStreams(input, &tiling, &type3, error)) return false;
    if (tiling) {
        for (auto& fix : report->fixes) {
            ++fix.skipped;
            fix.reasons.push_back("Tiling pattern streams are not safely countable as page objects; "
                                  "this document was left unchanged for this fix-up.");
        }
        if (error) error->clear();
        return true;
    }
    if (type3 && selection.hairlines) {
        auto* fix = find(report, "hairline");
        ++fix->skipped;
        fix->reasons.push_back("Type 3 glyph strokes are not safely countable as page paths; "
                               "hairline thickening was left unchanged for this document.");
    }
#endif
    // When the bleed fix-up is the only selection, planBleed decides per page and
    // skips pages it cannot scan completely; the object-level fix-ups below still
    // require a complete scan of every page.
    const bool bleedOnly = selection.bleed && !selection.hairlines && !selection.blackText &&
                           !selection.dielines && !selection.spotMapping;
    if (!bleedOnly) {
    for (int i = 0; i < report->pages; ++i) {
        PageObjects page;
        if (!engine.scanObjects(i, &page, error) || page.truncated) {
            if (error && error->empty()) *error = "Incomplete object scan; cannot preview safely.";
            return false;
        }
        for (const auto& object : page.objects) {
            if (auto* count = find(report, "hairline"); count
#if PDFFIX_HAVE_MUPDF
                && !type3
#endif
                && object.stroke.present &&
                object.strokeWidthPt < profile.limits.minLineWidthPt) {
                if (object.kind == ObjKind::Path) ++count->willChange;
                else { ++count->skipped; count->reasons.push_back("Page " + std::to_string(i+1) +
                    ": stroke on a non-path object"); }
            }
            if (auto* count = find(report, "black-text-overprint"); count &&
                object.kind == ObjKind::Text && black(object.fill) &&
                !(object.overprint && object.opmKnown && object.opm == 1)) {
                if (object.type3Font) {
                    ++count->skipped;
                    count->reasons.push_back("Page " + std::to_string(i+1) +
                        ": Type 3 text cannot receive overprint safely");
                } else {
                    ++count->willChange;
                }
            }
            if (auto* count = find(report, "dieline-overprint"); count &&
                (dieName(object.fill, profile) || dieName(object.stroke, profile)) && !object.overprint) {
                if (object.kind == ObjKind::Path) ++count->willChange;
                else if (object.kind == ObjKind::Text) {
                    if (object.type3Font) {
                        ++count->skipped;
                        count->reasons.push_back("Page " + std::to_string(i+1) +
                            ": Type 3 text cannot receive overprint safely");
                    } else {
                        ++count->willChange;
                    }
                } else {
                    ++count->skipped;
                    count->reasons.push_back("Page " + std::to_string(i+1) +
                        ": spot used in an unsupported object");
                }
            }
            if (auto* count = find(report, "spot-mapping"); count) {
                bool match = false;
                bool supportedSpace = false;
                for (const ObjColor* color : {&object.fill, &object.stroke})
                    for (const auto& ink : color->colorants)
                        if (selection.spotNames.count(ink)) {
                            match = true;
                            if (color->kind == ColorSpaceKind::Separation) supportedSpace = true;
                        }
                if (match) {
                    if (!supportedSpace) {
                        ++count->skipped;
                        count->reasons.push_back("Page " + std::to_string(i+1) +
                            ": DeviceN or other non-Separation spot cannot be mapped safely");
                    } else if (object.kind == ObjKind::Path || object.kind == ObjKind::Text)
                        ++count->willChange;
                    else { ++count->skipped; count->reasons.push_back("Page " + std::to_string(i+1) +
                        ": spot in an image or shading"); }
                }
            }
        }
    }
    }
    if (selection.bleed) {
        BleedPlan plan;
        if (!planBleed(input, profile, selection.bleedMode, &plan, error)) return false;
        if (auto* count = find(report, "bleed")) {
            count->willChange = plan.fixCount();
            count->skipped = plan.skipCount();
            for (const auto& decision : plan.pages)
                if (!decision.fix) count->reasons.push_back(decision.reason);
        }
        const auto* bleedEntry = find(report, "bleed");
        report->trimContentScaledByDesign =
            selection.bleedMode == BleedMode::ScaleArtwork && bleedEntry &&
            bleedEntry->willChange > 0;
    }
    // The rendered-object scanner cannot see non-painting Tj/TJ operators (Tr 3/7).
    // Run the same operator filter in MuPDF's no-update mode, without writing a PDF,
    // to include those shows and their skip reasons in the read-only preview.
#if PDFFIX_HAVE_MUPDF
    for (const char* name : {"black-text-overprint", "dieline-overprint"}) {
        auto* count = find(report, name);
        if (!count) continue;
        FixupSelection one;
        one.blackText = std::strcmp(name, "black-text-overprint") == 0;
        one.dielines = !one.blackText;
        int skipped = 0;
        int skippedForms = 0;
        if (!previewSkippedOperators(input, profile, one, &skipped, &skippedForms, error)) return false;
        if (skipped > count->skipped) {
            count->skipped = skipped;
            count->reasons.push_back(std::to_string(skipped) +
                " unsupported text show(s): Type 3 font or a render mode that paints no fill.");
        }
        if (skippedForms > 0) {
            count->skipped += skippedForms;
            count->reasons.push_back(std::to_string(skippedForms) +
                " shared or unsupported Form XObject(s) left unchanged.");
        }
    }
#endif
    if (const auto* lines = find(report, "hairline"))
        report->appearanceExpectedToChange = lines->willChange > 0;
    if (error) error->clear();
    return true;
}
#if PDFFIX_HAVE_MUPDF
namespace {
struct State {
    float width;
    fz_matrix ctm;
    bool cmykFillSpace;
    bool blackFill, dieFill, dieStroke, dieFillSpace, dieStrokeSpace;
    bool fillOverprint, strokeOverprint;
    int opm;
    bool stateKnown;
    int textMode;
    bool type3;
};
struct Raw {
    const PreflightProfile* profile;
    const FixupSelection* selection;
    int hairlines;
    int text;
    int dielines;
    int spots;
    int skippedText;
    int skippedForms;
    const State* initialState;
};
enum PathOpKind { kPathM = 0, kPathL, kPathC, kPathV, kPathY, kPathH, kPathRe };
struct PathOp {
    PathOpKind kind;
    float a[6];
};
enum PendingClipKind { kClipNone = 0, kClipNonZero, kClipEvenOdd };

struct Filter {
    pdf_processor super;
    pdf_document* doc;
    Raw* raw;
    pdf_obj* resourceCopy;
    pdf_obj* resourceCopies[128];
    int resourceDepth;
    pdf_obj* gsFillOn;
    pdf_obj* gsStrokeOn;
    pdf_obj* gsBothOn;
    pdf_obj* gsRestore[8];
    char nameFillOn[32];
    char nameStrokeOn[32];
    char nameBothOn[32];
    char nameRestore[8][32];
    State state;
    State stack[128];
    int depth;
    bool insideText;
    bool inType3Glyph;
    bool textFillOverprint;
    bool textStrokeOverprint;
    int textOpm;
    PathOp* pathOps;
    size_t pathCount;
    size_t pathCap;
    PendingClipKind pendingClip;
    bool pathDirty;
};

bool is100K(float c, float m, float y, float k) {
    return c <= .001f && m <= .001f && y <= .001f && k >= .999f;
}

bool sameInheritedState(const State& a, const State& b) {
    return a.cmykFillSpace == b.cmykFillSpace &&
           a.blackFill == b.blackFill &&
           a.dieFillSpace == b.dieFillSpace &&
           a.dieFill == b.dieFill &&
           a.dieStrokeSpace == b.dieStrokeSpace &&
           a.dieStroke == b.dieStroke &&
           a.fillOverprint == b.fillOverprint &&
           a.strokeOverprint == b.strokeOverprint &&
           a.opm == b.opm;
}

bool spotName(const char* ink, const PreflightProfile* profile) {
    if (!ink) return false;
    char key[128] = {};
    size_t n = 0;
    for (const unsigned char* c = reinterpret_cast<const unsigned char*>(ink); *c && n < 127; ++c)
        if (std::isalnum(*c)) key[n++] = static_cast<char>(std::toupper(*c));
    if (n && (key[n-1] == 'C' || key[n-1] == 'U' || key[n-1] == 'M')) key[--n] = 0;
    for (const auto& candidate : profile->dielineSpotNames)
        if (normalized(candidate) == key) return true;
    return false;
}

void pushPathOp(fz_context* ctx, Filter* p, PathOpKind kind, float a0 = 0, float a1 = 0,
                float a2 = 0, float a3 = 0, float a4 = 0, float a5 = 0) {
    if (p->pathCount >= p->pathCap) {
        const size_t nextCap = p->pathCap ? p->pathCap * 2 : 64;
        p->pathOps = fz_realloc_array(ctx, p->pathOps, nextCap, PathOp);
        p->pathCap = nextCap;
    }
    PathOp& op = p->pathOps[p->pathCount++];
    op.kind = kind;
    op.a[0] = a0; op.a[1] = a1; op.a[2] = a2;
    op.a[3] = a3; op.a[4] = a4; op.a[5] = a5;
}

void flushPathOps(fz_context* ctx, Filter* p) {
    pdf_processor* chain = p->super.chain;
    for (size_t i = 0; i < p->pathCount; ++i) {
        const PathOp& op = p->pathOps[i];
        switch (op.kind) {
            case kPathM: chain->op_m(ctx, chain, op.a[0], op.a[1]); break;
            case kPathL: chain->op_l(ctx, chain, op.a[0], op.a[1]); break;
            case kPathC: chain->op_c(ctx, chain, op.a[0], op.a[1], op.a[2], op.a[3], op.a[4], op.a[5]); break;
            case kPathV: chain->op_v(ctx, chain, op.a[0], op.a[1], op.a[2], op.a[3]); break;
            case kPathY: chain->op_y(ctx, chain, op.a[0], op.a[1], op.a[2], op.a[3]); break;
            case kPathH: chain->op_h(ctx, chain); break;
            case kPathRe: chain->op_re(ctx, chain, op.a[0], op.a[1], op.a[2], op.a[3]); break;
        }
    }
    p->pathCount = 0;
    if (p->pendingClip == kClipNonZero) chain->op_W(ctx, chain);
    else if (p->pendingClip == kClipEvenOdd) chain->op_Wstar(ctx, chain);
    p->pendingClip = kClipNone;
    p->pathDirty = false;
}

void pushResources(fz_context* ctx, pdf_processor* base, pdf_obj* res) {
    auto* p = reinterpret_cast<Filter*>(base);
    if (p->resourceDepth >= 128)
        fz_throw(ctx, FZ_ERROR_LIMIT, "Fix-up resource stack exceeded");
    p->resourceCopy = res ? pdf_copy_dict(ctx, res) : pdf_new_dict(ctx, p->doc, 4);
    p->resourceCopies[p->resourceDepth++] = p->resourceCopy;
    pdf_obj* original = pdf_dict_get(ctx, p->resourceCopy, PDF_NAME(ExtGState));
    pdf_obj* gs = original ? pdf_copy_dict(ctx, original) : pdf_new_dict(ctx, p->doc, 12);
    pdf_dict_put_drop(ctx, p->resourceCopy, PDF_NAME(ExtGState), gs);
    auto uniqueName = [&](char* out, size_t cap, const char* prefix) {
        for (int i = 0;; ++i) {
            std::snprintf(out, cap, i ? "%s%d" : "%s", prefix, i);
            if (!pdf_dict_gets(ctx, gs, out)) break;
        }
    };
    uniqueName(p->nameFillOn, sizeof(p->nameFillOn), "PdffixOPfill");
    pdf_dict_puts(ctx, gs, p->nameFillOn, p->gsFillOn);
    uniqueName(p->nameStrokeOn, sizeof(p->nameStrokeOn), "PdffixOPstroke");
    pdf_dict_puts(ctx, gs, p->nameStrokeOn, p->gsStrokeOn);
    uniqueName(p->nameBothOn, sizeof(p->nameBothOn), "PdffixOPboth");
    pdf_dict_puts(ctx, gs, p->nameBothOn, p->gsBothOn);
    for (int i = 0; i < 8; ++i) {
        char prefix[32];
        std::snprintf(prefix, sizeof(prefix), "PdffixOPR%d", i);
        uniqueName(p->nameRestore[i], sizeof(p->nameRestore[i]), prefix);
        pdf_dict_puts(ctx, gs, p->nameRestore[i], p->gsRestore[i]);
    }
    pdf_processor_push_resources(ctx, base->chain, p->resourceCopy);
}
pdf_obj* popResources(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Filter*>(base);
    pdf_obj* result = pdf_processor_pop_resources(ctx, base->chain);
    if (p->resourceDepth > 0) {
        pdf_drop_obj(ctx, p->resourceCopies[--p->resourceDepth]);
        p->resourceCopies[p->resourceDepth] = nullptr;
    }
    p->resourceCopy = p->resourceDepth ? p->resourceCopies[p->resourceDepth - 1] : nullptr;
    return result;
}
void resetProcessor(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Filter*>(base);
    if (p->raw && p->raw->initialState) {
        p->state = *p->raw->initialState;
    } else {
        p->state = State{};
        p->state.width = 1.f;
        p->state.ctm = fz_identity;
        p->state.stateKnown = true;
    }
    p->depth = 0;
    p->insideText = false;
    p->inType3Glyph = false;
    p->pathCount = 0;
    p->pendingClip = kClipNone;
    p->pathDirty = false;
    if (base->chain->reset_processor) base->chain->reset_processor(ctx, base->chain);
}
void dropFilter(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Filter*>(base);
    while (p->resourceDepth > 0)
        pdf_drop_obj(ctx, p->resourceCopies[--p->resourceDepth]);
    p->resourceCopy = nullptr;
    pdf_drop_obj(ctx, p->gsFillOn);
    pdf_drop_obj(ctx, p->gsStrokeOn);
    pdf_drop_obj(ctx, p->gsBothOn);
    for (auto& gs : p->gsRestore) pdf_drop_obj(ctx, gs);
    fz_free(ctx, p->pathOps);
    p->pathOps = nullptr;
    p->pathCount = p->pathCap = 0;
}
void q(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Filter*>(base);
    if (p->pathCount > 0 || p->pendingClip != kClipNone) flushPathOps(ctx, p);
    if (p->depth >= 128) fz_throw(ctx, FZ_ERROR_LIMIT, "Fix-up graphics state stack exceeded");
    p->stack[p->depth++] = p->state;
    base->chain->op_q(ctx, base->chain);
}
void Q(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Filter*>(base);
    if (p->pathCount > 0 || p->pendingClip != kClipNone) flushPathOps(ctx, p);
    if (p->depth) p->state = p->stack[--p->depth];
    base->chain->op_Q(ctx, base->chain);
}
void width(fz_context* ctx, pdf_processor* base, float value) {
    reinterpret_cast<Filter*>(base)->state.width = value;
    base->chain->op_w(ctx, base->chain, value);
}
void cm(fz_context* ctx, pdf_processor* base, float a, float b, float c, float d, float e, float f) {
    auto* p = reinterpret_cast<Filter*>(base);
    if (p->pathCount > 0) { flushPathOps(ctx, p); p->pathDirty = true; }
    const fz_matrix m = {a, b, c, d, e, f};
    p->state.ctm = fz_concat(m, p->state.ctm);
    base->chain->op_cm(ctx, base->chain, a, b, c, d, e, f);
}
void fillK(fz_context* ctx, pdf_processor* base, float c, float m, float y, float k) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.cmykFillSpace = true;
    p->state.blackFill = is100K(c, m, y, k);
    p->state.dieFill = p->state.dieFillSpace = false;
    base->chain->op_k(ctx, base->chain, c, m, y, k);
}
void strokeK(fz_context* ctx, pdf_processor* base, float c, float m, float y, float k) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.dieStroke = p->state.dieStrokeSpace = false;
    base->chain->op_K(ctx, base->chain, c, m, y, k);
}
void fillG(fz_context* ctx, pdf_processor* base, float value) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.cmykFillSpace = p->state.blackFill = p->state.dieFill = p->state.dieFillSpace = false;
    base->chain->op_g(ctx, base->chain, value);
}
void strokeG(fz_context* ctx, pdf_processor* base, float value) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.dieStroke = p->state.dieStrokeSpace = false;
    base->chain->op_G(ctx, base->chain, value);
}
void fillRgb(fz_context* ctx, pdf_processor* base, float r, float g, float b) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.cmykFillSpace = p->state.blackFill = p->state.dieFill = p->state.dieFillSpace = false;
    base->chain->op_rg(ctx, base->chain, r, g, b);
}
void strokeRgb(fz_context* ctx, pdf_processor* base, float r, float g, float b) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.dieStroke = p->state.dieStrokeSpace = false;
    base->chain->op_RG(ctx, base->chain, r, g, b);
}
void fillCs(fz_context* ctx, pdf_processor* base, const char* name, fz_colorspace* cs) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.blackFill = false;
    p->state.cmykFillSpace = cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_CMYK &&
                             name && std::strcmp(name, "DeviceCMYK") == 0;
    p->state.dieFillSpace = cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_SEPARATION &&
                            spotName(fz_colorspace_colorant(ctx, cs, 0), p->raw->profile);
    p->state.dieFill = false;
    base->chain->op_cs(ctx, base->chain, name, cs);
}
void strokeCs(fz_context* ctx, pdf_processor* base, const char* name, fz_colorspace* cs) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.dieStrokeSpace = cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_SEPARATION &&
                              spotName(fz_colorspace_colorant(ctx, cs, 0), p->raw->profile);
    p->state.dieStroke = false;
    base->chain->op_CS(ctx, base->chain, name, cs);
}
void fillColor(fz_context* ctx, pdf_processor* base, int n, float* color) {
    auto* p = reinterpret_cast<Filter*>(base);
    if (p->state.cmykFillSpace && n == 4) {
        p->state.blackFill = is100K(color[0], color[1], color[2], color[3]);
    } else {
        p->state.blackFill = false;
    }
    p->state.dieFill = n > 0 && color[0] > 0 && p->state.dieFillSpace;
    base->chain->op_sc_color(ctx, base->chain, n, color);
}
void strokeColor(fz_context* ctx, pdf_processor* base, int n, float* color) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.dieStroke = n > 0 && color[0] > 0 && p->state.dieStrokeSpace;
    base->chain->op_SC_color(ctx, base->chain, n, color);
}
void fillPattern(fz_context* ctx, pdf_processor* base, const char* name, pdf_pattern* pat, int n, float* color) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.blackFill = p->state.dieFill = false;
    base->chain->op_sc_pattern(ctx, base->chain, name, pat, n, color);
}
void strokePattern(fz_context* ctx, pdf_processor* base, const char* name, pdf_pattern* pat, int n, float* color) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.dieStroke = false;
    base->chain->op_SC_pattern(ctx, base->chain, name, pat, n, color);
}
void fillShade(fz_context* ctx, pdf_processor* base, const char* name, fz_shade* shade) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.blackFill = p->state.dieFill = false;
    base->chain->op_sc_shade(ctx, base->chain, name, shade);
}
void strokeShade(fz_context* ctx, pdf_processor* base, const char* name, fz_shade* shade) {
    auto* p = reinterpret_cast<Filter*>(base);
    p->state.dieStroke = false;
    base->chain->op_SC_shade(ctx, base->chain, name, shade);
}
void opFill(fz_context* ctx, pdf_processor* base, int yes) {
    reinterpret_cast<Filter*>(base)->state.fillOverprint = yes != 0;
    if (base->chain->op_gs_op) base->chain->op_gs_op(ctx, base->chain, yes);
}
void opStroke(fz_context* ctx, pdf_processor* base, int yes) {
    reinterpret_cast<Filter*>(base)->state.strokeOverprint = yes != 0;
    if (base->chain->op_gs_OP) base->chain->op_gs_OP(ctx, base->chain, yes);
}
void opOpm(fz_context* ctx, pdf_processor* base, int i) {
    reinterpret_cast<Filter*>(base)->state.opm = (i != 0) ? 1 : 0;
    if (base->chain->op_gs_OPM) base->chain->op_gs_OPM(ctx, base->chain, i);
}
void mode(fz_context* ctx, pdf_processor* base, int render) {
    reinterpret_cast<Filter*>(base)->state.textMode = render;
    base->chain->op_Tr(ctx, base->chain, render);
}
void font(fz_context* ctx, pdf_processor* base, const char* name, pdf_font_desc* desc, float size) {
    reinterpret_cast<Filter*>(base)->state.type3 =
        desc && desc->font && fz_font_t3_procs(ctx, desc->font);
    base->chain->op_Tf(ctx, base->chain, name, desc, size);
}
void glyphD0(fz_context* ctx, pdf_processor* base, float wx, float wy) {
    reinterpret_cast<Filter*>(base)->inType3Glyph = true;
    if (base->chain->op_d0) base->chain->op_d0(ctx, base->chain, wx, wy);
}
void glyphD1(fz_context* ctx, pdf_processor* base, float wx, float wy, float x0, float y0,
             float x1, float y1) {
    reinterpret_cast<Filter*>(base)->inType3Glyph = true;
    if (base->chain->op_d1) base->chain->op_d1(ctx, base->chain, wx, wy, x0, y0, x1, y1);
}
void bt(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Filter*>(base);
    if (p->pathCount > 0 || p->pendingClip != kClipNone) flushPathOps(ctx, p);
    p->insideText = true;
    base->chain->op_BT(ctx, base->chain);
}
void et(fz_context* ctx, pdf_processor* base) {
    reinterpret_cast<Filter*>(base)->insideText = false;
    base->chain->op_ET(ctx, base->chain);
}
bool beforeText(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Filter*>(base);
    if (!p->insideText || !p->state.stateKnown) return false;
    const bool blackText = p->raw->selection->blackText && p->state.blackFill &&
                           !(p->state.fillOverprint && p->state.opm == 1);
    const bool dieText = p->raw->selection->dielines && p->state.dieFill &&
                         !p->state.fillOverprint;
    if (!blackText && !dieText) return false;
    if ((p->state.textMode & 1) || p->state.type3 || p->inType3Glyph) {
        ++p->raw->skippedText;
        return false;
    }
    // Combined fill+stroke text (Tr 2 or 6) with active stroke overprint and OPM 0 cannot switch
    // shared OPM to 1 for the fill without altering the stroke's overprint mode.
    if (blackText && (p->state.textMode == 2 || p->state.textMode == 6) &&
        p->state.strokeOverprint && p->state.opm == 0) {
        ++p->raw->skippedText;
        return false;
    }
    p->textFillOverprint = p->state.fillOverprint;
    p->textStrokeOverprint = p->state.strokeOverprint;
    p->textOpm = p->state.opm;
    base->chain->op_gs_begin(ctx, base->chain, p->nameFillOn, p->gsFillOn);
    base->chain->op_gs_end(ctx, base->chain);
    p->state.fillOverprint = true;
    p->state.opm = 1;
    if (blackText) ++p->raw->text;
    else ++p->raw->dielines;
    return true;
}
void afterText(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Filter*>(base);
    const int index = (p->textFillOverprint ? 4 : 0) |
                      (p->textStrokeOverprint ? 2 : 0) |
                      (p->textOpm ? 1 : 0);
    base->chain->op_gs_begin(ctx, base->chain, p->nameRestore[index], p->gsRestore[index]);
    base->chain->op_gs_end(ctx, base->chain);
    p->state.fillOverprint = p->textFillOverprint;
    p->state.strokeOverprint = p->textStrokeOverprint;
    p->state.opm = p->textOpm;
}
void show(fz_context* ctx, pdf_processor* base, char* text, size_t length) {
    const bool changed = beforeText(ctx, base);
    base->chain->op_Tj(ctx, base->chain, text, length);
    if (changed) afterText(ctx, base);
}
void showArray(fz_context* ctx, pdf_processor* base, pdf_obj* array) {
    const bool changed = beforeText(ctx, base);
    base->chain->op_TJ(ctx, base->chain, array);
    if (changed) afterText(ctx, base);
}
void showQuote(fz_context* ctx, pdf_processor* base, char* text, size_t length) {
    const bool changed = beforeText(ctx, base);
    base->chain->op_squote(ctx, base->chain, text, length);
    if (changed) afterText(ctx, base);
}
void showDquote(fz_context* ctx, pdf_processor* base, float aw, float ac, char* text, size_t length) {
    const bool changed = beforeText(ctx, base);
    base->chain->op_dquote(ctx, base->chain, aw, ac, text, length);
    if (changed) afterText(ctx, base);
}
void pathM(fz_context* ctx, pdf_processor* base, float x, float y) {
    pushPathOp(ctx, reinterpret_cast<Filter*>(base), kPathM, x, y);
}
void pathL(fz_context* ctx, pdf_processor* base, float x, float y) {
    pushPathOp(ctx, reinterpret_cast<Filter*>(base), kPathL, x, y);
}
void pathC(fz_context* ctx, pdf_processor* base, float x1, float y1, float x2, float y2, float x3, float y3) {
    pushPathOp(ctx, reinterpret_cast<Filter*>(base), kPathC, x1, y1, x2, y2, x3, y3);
}
void pathV(fz_context* ctx, pdf_processor* base, float x2, float y2, float x3, float y3) {
    pushPathOp(ctx, reinterpret_cast<Filter*>(base), kPathV, x2, y2, x3, y3);
}
void pathY(fz_context* ctx, pdf_processor* base, float x1, float y1, float x3, float y3) {
    pushPathOp(ctx, reinterpret_cast<Filter*>(base), kPathY, x1, y1, x3, y3);
}
void pathH(fz_context* ctx, pdf_processor* base) {
    pushPathOp(ctx, reinterpret_cast<Filter*>(base), kPathH);
}
void pathRe(fz_context* ctx, pdf_processor* base, float x, float y, float w, float h) {
    pushPathOp(ctx, reinterpret_cast<Filter*>(base), kPathRe, x, y, w, h);
}
void pathW(fz_context*, pdf_processor* base) {
    reinterpret_cast<Filter*>(base)->pendingClip = kClipNonZero;
}
void pathWstar(fz_context*, pdf_processor* base) {
    reinterpret_cast<Filter*>(base)->pendingClip = kClipEvenOdd;
}
void pathN(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<Filter*>(base);
    flushPathOps(ctx, p);
    base->chain->op_n(ctx, base->chain);
}
void paint(fz_context* ctx, pdf_processor* base, void (*next)(fz_context*, pdf_processor*),
           bool hasFill, bool hasStroke) {
    auto* p = reinterpret_cast<Filter*>(base);
    if (!p->state.stateKnown || p->pathDirty) {
        flushPathOps(ctx, p);
        next(ctx, base->chain);
        return;
    }
    const float expansion = fz_matrix_expansion(p->state.ctm);
    const float minimum = p->raw->profile->limits.minLineWidthPt;
    const bool line = hasStroke && !p->inType3Glyph && p->raw->selection->hairlines &&
                      expansion > 0.f && p->state.width * expansion < minimum - .0001f;
    const bool dieFill = hasFill && !p->inType3Glyph && p->raw->selection->dielines &&
                         p->state.dieFill && !p->state.fillOverprint;
    const bool dieStroke = hasStroke && !p->inType3Glyph && p->raw->selection->dielines &&
                           p->state.dieStroke && !p->state.strokeOverprint;
    const bool die = dieFill || dieStroke;
    if (!line && !die) {
        flushPathOps(ctx, p);
        next(ctx, base->chain);
        return;
    }
    const char* gsName = (dieFill && dieStroke) ? p->nameBothOn :
                         (dieFill ? p->nameFillOn : p->nameStrokeOn);
    pdf_obj* gsObj = (dieFill && dieStroke) ? p->gsBothOn :
                     (dieFill ? p->gsFillOn : p->gsStrokeOn);
    if (p->pendingClip == kClipNone) {
        base->chain->op_q(ctx, base->chain);
        if (line) {
            base->chain->op_w(ctx, base->chain, minimum / expansion);
            ++p->raw->hairlines;
        }
        if (die) {
            base->chain->op_gs_begin(ctx, base->chain, gsName, gsObj);
            base->chain->op_gs_end(ctx, base->chain);
            ++p->raw->dielines;
        }
        flushPathOps(ctx, p);
        next(ctx, base->chain);
        base->chain->op_Q(ctx, base->chain);
    } else {
        // Clipping path: emit state changes BEFORE path construction and restore AFTER paint
        // without wrapping W/W* inside q/Q, so the clipping region persists.
        if (line) {
            base->chain->op_w(ctx, base->chain, minimum / expansion);
            ++p->raw->hairlines;
        }
        if (die) {
            base->chain->op_gs_begin(ctx, base->chain, gsName, gsObj);
            base->chain->op_gs_end(ctx, base->chain);
            ++p->raw->dielines;
        }
        flushPathOps(ctx, p);
        next(ctx, base->chain);
        if (line) {
            base->chain->op_w(ctx, base->chain, p->state.width);
        }
        if (die) {
            const int restoreIdx = (p->state.fillOverprint ? 4 : 0) |
                                   (p->state.strokeOverprint ? 2 : 0) |
                                   (p->state.opm ? 1 : 0);
            base->chain->op_gs_begin(ctx, base->chain, p->nameRestore[restoreIdx], p->gsRestore[restoreIdx]);
            base->chain->op_gs_end(ctx, base->chain);
        }
    }
}
#define PAINT(name, fill, stroke) \
    void paint_##name(fz_context* ctx, pdf_processor* proc) { \
        paint(ctx, proc, proc->chain->op_##name, fill, stroke); \
    }
PAINT(S, false, true)
PAINT(s, false, true)
PAINT(F, true, false)
PAINT(f, true, false)
PAINT(fstar, true, false)
PAINT(B, true, true)
PAINT(Bstar, true, true)
PAINT(b, true, true)
PAINT(bstar, true, true)
#undef PAINT
pdf_processor* factory(fz_context* ctx, pdf_document* doc, pdf_processor* chain,
                       int, fz_matrix transform, pdf_filter_options*, void* data) {
    Filter* p = static_cast<Filter*>(pdf_new_processor(ctx, sizeof(Filter)));
    p->doc = doc; p->raw = static_cast<Raw*>(data);
    if (p->raw && p->raw->initialState) {
        p->state = *p->raw->initialState;
    } else {
        p->state.width = 1;
        p->state.ctm = transform;
        p->state.stateKnown = true;
    }
    p->super.chain = chain;
    p->super.reset_processor = resetProcessor;
    p->super.push_resources = pushResources;
    p->super.pop_resources = popResources;
    p->super.drop_processor = dropFilter;
    p->super.op_q = q; p->super.op_Q = Q; p->super.op_w = width;
    p->super.op_cm = cm;
    p->super.op_k = fillK; p->super.op_K = strokeK;
    p->super.op_g = fillG; p->super.op_G = strokeG;
    p->super.op_rg = fillRgb; p->super.op_RG = strokeRgb;
    p->super.op_cs = fillCs; p->super.op_CS = strokeCs;
    p->super.op_sc_color = fillColor; p->super.op_SC_color = strokeColor;
    p->super.op_sc_pattern = fillPattern; p->super.op_SC_pattern = strokePattern;
    p->super.op_sc_shade = fillShade; p->super.op_SC_shade = strokeShade;
    p->super.op_gs_op = opFill; p->super.op_gs_OP = opStroke;
    p->super.op_gs_OPM = opOpm;
    p->super.op_Tr = mode; p->super.op_Tf = font;
    p->super.op_d0 = glyphD0; p->super.op_d1 = glyphD1;
    p->super.op_BT = bt; p->super.op_ET = et;
    p->super.op_Tj = show; p->super.op_TJ = showArray;
    p->super.op_squote = showQuote; p->super.op_dquote = showDquote;
    p->super.op_m = pathM; p->super.op_l = pathL; p->super.op_c = pathC;
    p->super.op_v = pathV; p->super.op_y = pathY; p->super.op_h = pathH;
    p->super.op_re = pathRe;
    p->super.op_W = pathW; p->super.op_Wstar = pathWstar; p->super.op_n = pathN;
    p->super.op_S = paint_S; p->super.op_s = paint_s;
    p->super.op_F = paint_F; p->super.op_f = paint_f;
    p->super.op_fstar = paint_fstar; p->super.op_B = paint_B;
    p->super.op_Bstar = paint_Bstar; p->super.op_b = paint_b;
    p->super.op_bstar = paint_bstar;

    p->gsFillOn = pdf_new_dict(ctx, doc, 2);
    pdf_dict_put_bool(ctx, p->gsFillOn, PDF_NAME(op), 1);
    pdf_dict_put_int(ctx, p->gsFillOn, PDF_NAME(OPM), 1);

    p->gsStrokeOn = pdf_new_dict(ctx, doc, 1);
    pdf_dict_put_bool(ctx, p->gsStrokeOn, PDF_NAME(OP), 1);

    p->gsBothOn = pdf_new_dict(ctx, doc, 3);
    pdf_dict_put_bool(ctx, p->gsBothOn, PDF_NAME(OP), 1);
    pdf_dict_put_bool(ctx, p->gsBothOn, PDF_NAME(op), 1);
    pdf_dict_put_int(ctx, p->gsBothOn, PDF_NAME(OPM), 1);

    for (int i = 0; i < 8; ++i) {
        p->gsRestore[i] = pdf_new_dict(ctx, doc, 3);
        pdf_dict_put_bool(ctx, p->gsRestore[i], PDF_NAME(op), (i & 4) != 0);
        pdf_dict_put_bool(ctx, p->gsRestore[i], PDF_NAME(OP), (i & 2) != 0);
        pdf_dict_put_int(ctx, p->gsRestore[i], PDF_NAME(OPM), (i & 1) != 0);
    }
    std::snprintf(p->nameFillOn, sizeof(p->nameFillOn), "PdffixOPfill");
    std::snprintf(p->nameStrokeOn, sizeof(p->nameStrokeOn), "PdffixOPstroke");
    std::snprintf(p->nameBothOn, sizeof(p->nameBothOn), "PdffixOPboth");
    for (int i = 0; i < 8; ++i)
        std::snprintf(p->nameRestore[i], sizeof(p->nameRestore[i]), "PdffixOPR%d", i);
    return &p->super;
}

struct FormInfo {
    int num = 0;
    int pageIndex = 0;
    int invocations = 0;
    bool conflicting = false;
    bool unsupported = false;
    State inherited{};
};

struct FormScanCtx {
    pdf_document* doc = nullptr;
    const PreflightProfile* profile = nullptr;
    int pageIndex = 0;
    std::map<int, FormInfo>* forms = nullptr;
    std::vector<int>* activeStack = nullptr;
    bool* scanIncomplete = nullptr;
};

struct FormScanProc {
    pdf_processor super;
    FormScanCtx* scanCtx;
    State state;
    State stack[128];
    int depth;
};

void fs_q(fz_context* ctx, pdf_processor* base) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    if (p->depth >= 128) fz_throw(ctx, FZ_ERROR_LIMIT, "Form scan stack exceeded");
    p->stack[p->depth++] = p->state;
}
void fs_Q(fz_context*, pdf_processor* base) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    if (p->depth) p->state = p->stack[--p->depth];
}
void fs_w(fz_context*, pdf_processor* base, float v) { reinterpret_cast<FormScanProc*>(base)->state.width = v; }
void fs_cm(fz_context*, pdf_processor* base, float a, float b, float c, float d, float e, float f) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    const fz_matrix m = {a, b, c, d, e, f};
    p->state.ctm = fz_concat(m, p->state.ctm);
}
void fs_k(fz_context*, pdf_processor* base, float c, float m, float y, float k) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.cmykFillSpace = true;
    p->state.blackFill = is100K(c, m, y, k);
    p->state.dieFill = p->state.dieFillSpace = false;
}
void fs_K(fz_context*, pdf_processor* base, float, float, float, float) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.dieStroke = p->state.dieStrokeSpace = false;
}
void fs_g(fz_context*, pdf_processor* base, float) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.cmykFillSpace = p->state.blackFill = p->state.dieFill = p->state.dieFillSpace = false;
}
void fs_G(fz_context*, pdf_processor* base, float) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.dieStroke = p->state.dieStrokeSpace = false;
}
void fs_rg(fz_context*, pdf_processor* base, float, float, float) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.cmykFillSpace = p->state.blackFill = p->state.dieFill = p->state.dieFillSpace = false;
}
void fs_RG(fz_context*, pdf_processor* base, float, float, float) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.dieStroke = p->state.dieStrokeSpace = false;
}
void fs_cs(fz_context* ctx, pdf_processor* base, const char* name, fz_colorspace* cs) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.blackFill = false;
    p->state.cmykFillSpace = cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_CMYK &&
                             name && std::strcmp(name, "DeviceCMYK") == 0;
    p->state.dieFillSpace = cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_SEPARATION &&
                            spotName(fz_colorspace_colorant(ctx, cs, 0), p->scanCtx->profile);
    p->state.dieFill = false;
}
void fs_CS(fz_context* ctx, pdf_processor* base, const char* name, fz_colorspace* cs) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.dieStrokeSpace = cs && fz_colorspace_type(ctx, cs) == FZ_COLORSPACE_SEPARATION &&
                              spotName(fz_colorspace_colorant(ctx, cs, 0), p->scanCtx->profile);
    p->state.dieStroke = false;
}
void fs_sc(fz_context*, pdf_processor* base, int n, float* color) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.blackFill = (p->state.cmykFillSpace && n == 4) ? is100K(color[0], color[1], color[2], color[3]) : false;
    p->state.dieFill = n > 0 && color[0] > 0 && p->state.dieFillSpace;
}
void fs_SC(fz_context*, pdf_processor* base, int n, float* color) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.dieStroke = n > 0 && color[0] > 0 && p->state.dieStrokeSpace;
}
void fs_sc_pat(fz_context*, pdf_processor* base, const char*, pdf_pattern*, int, float*) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.blackFill = p->state.dieFill = false;
}
void fs_SC_pat(fz_context*, pdf_processor* base, const char*, pdf_pattern*, int, float*) {
    reinterpret_cast<FormScanProc*>(base)->state.dieStroke = false;
}
void fs_sc_sh(fz_context*, pdf_processor* base, const char*, fz_shade*) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    p->state.blackFill = p->state.dieFill = false;
}
void fs_SC_sh(fz_context*, pdf_processor* base, const char*, fz_shade*) {
    reinterpret_cast<FormScanProc*>(base)->state.dieStroke = false;
}
void fs_op(fz_context*, pdf_processor* base, int yes) { reinterpret_cast<FormScanProc*>(base)->state.fillOverprint = yes != 0; }
void fs_OP(fz_context*, pdf_processor* base, int yes) { reinterpret_cast<FormScanProc*>(base)->state.strokeOverprint = yes != 0; }
void fs_OPM(fz_context*, pdf_processor* base, int i) { reinterpret_cast<FormScanProc*>(base)->state.opm = (i != 0) ? 1 : 0; }

void fs_Do_form(fz_context* ctx, pdf_processor* base, const char*, pdf_obj* form) {
    auto* p = reinterpret_cast<FormScanProc*>(base);
    if (!form) return;
    const int num = pdf_to_num(ctx, form);
    if (num <= 0) return;
    auto& stack = *p->scanCtx->activeStack;
    if (std::find(stack.begin(), stack.end(), num) != stack.end() || stack.size() >= 32) {
        auto& entry = (*p->scanCtx->forms)[num];
        entry.num = num;
        entry.unsupported = true;
        if (p->scanCtx->scanIncomplete) *p->scanCtx->scanIncomplete = true;
        return;
    }
    auto& entry = (*p->scanCtx->forms)[num];
    entry.num = num;
    if (entry.invocations == 0) {
        entry.pageIndex = p->scanCtx->pageIndex;
        entry.inherited = p->state;
        entry.inherited.stateKnown = true;
        entry.inherited.textMode = 0;
        entry.inherited.type3 = false;
    } else {
        if (!sameInheritedState(entry.inherited, p->state)) {
            entry.conflicting = true;
        }
        if (std::memcmp(&entry.inherited.ctm, &p->state.ctm, sizeof(fz_matrix)) != 0) {
            entry.inherited.ctm = fz_identity;
        }
    }
    ++entry.invocations;

    stack.push_back(num);
    pdf_processor* sub = nullptr;
    fz_var(sub);
    fz_try(ctx) {
        FormScanProc* sp = static_cast<FormScanProc*>(pdf_new_processor(ctx, sizeof(FormScanProc)));
        sub = &sp->super;
        sp->scanCtx = p->scanCtx;
        sp->state = p->state;
        sp->state.ctm = fz_concat(pdf_dict_get_matrix(ctx, form, PDF_NAME(Matrix)), p->state.ctm);
        sp->super.op_q = fs_q; sp->super.op_Q = fs_Q; sp->super.op_w = fs_w; sp->super.op_cm = fs_cm;
        sp->super.op_k = fs_k; sp->super.op_K = fs_K; sp->super.op_g = fs_g; sp->super.op_G = fs_G;
        sp->super.op_rg = fs_rg; sp->super.op_RG = fs_RG; sp->super.op_cs = fs_cs; sp->super.op_CS = fs_CS;
        sp->super.op_sc_color = fs_sc; sp->super.op_SC_color = fs_SC;
        sp->super.op_sc_pattern = fs_sc_pat; sp->super.op_SC_pattern = fs_SC_pat;
        sp->super.op_sc_shade = fs_sc_sh; sp->super.op_SC_shade = fs_SC_sh;
        sp->super.op_gs_op = fs_op; sp->super.op_gs_OP = fs_OP; sp->super.op_gs_OPM = fs_OPM;
        sp->super.op_Do_form = fs_Do_form;
        pdf_process_contents(ctx, sub, p->scanCtx->doc, pdf_dict_get(ctx, form, PDF_NAME(Resources)), form, nullptr, nullptr);
        pdf_close_processor(ctx, sub);
    }
    fz_always(ctx) {
        pdf_drop_processor(ctx, sub);
        stack.pop_back();
    }
    fz_catch(ctx) {
        entry.unsupported = true;
        if (p->scanCtx->scanIncomplete) *p->scanCtx->scanIncomplete = true;
    }
}

void scanPageForms(fz_context* ctx, pdf_document* doc, pdf_page* page, int pageIndex,
                   const PreflightProfile* profile, std::map<int, FormInfo>* forms,
                   bool* scanIncomplete) {
    std::vector<int> activeStack;
    FormScanCtx scanCtx{doc, profile, pageIndex, forms, &activeStack, scanIncomplete};
    pdf_processor* proc = nullptr;
    fz_var(proc);
    fz_try(ctx) {
        FormScanProc* sp = static_cast<FormScanProc*>(pdf_new_processor(ctx, sizeof(FormScanProc)));
        proc = &sp->super;
        sp->scanCtx = &scanCtx;
        sp->state = State{};
        sp->state.width = 1.f;
        sp->state.ctm = fz_identity;
        sp->state.stateKnown = true;
        sp->super.op_q = fs_q; sp->super.op_Q = fs_Q; sp->super.op_w = fs_w; sp->super.op_cm = fs_cm;
        sp->super.op_k = fs_k; sp->super.op_K = fs_K; sp->super.op_g = fs_g; sp->super.op_G = fs_G;
        sp->super.op_rg = fs_rg; sp->super.op_RG = fs_RG; sp->super.op_cs = fs_cs; sp->super.op_CS = fs_CS;
        sp->super.op_sc_color = fs_sc; sp->super.op_SC_color = fs_SC;
        sp->super.op_sc_pattern = fs_sc_pat; sp->super.op_SC_pattern = fs_SC_pat;
        sp->super.op_sc_shade = fs_sc_sh; sp->super.op_SC_shade = fs_SC_sh;
        sp->super.op_gs_op = fs_op; sp->super.op_gs_OP = fs_OP; sp->super.op_gs_OPM = fs_OPM;
        sp->super.op_Do_form = fs_Do_form;
        pdf_obj* contents = pdf_dict_get(ctx, page->obj, PDF_NAME(Contents));
        pdf_obj* res = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(Resources));
        if (contents) pdf_process_contents(ctx, proc, doc, res, contents, nullptr, nullptr);
        pdf_close_processor(ctx, proc);
    }
    fz_always(ctx) {
        pdf_drop_processor(ctx, proc);
    }
    fz_catch(ctx) {
        if (scanIncomplete) *scanIncomplete = true;
    }
}

// Any Form XObject referenced from an annotation appearance, Pattern, or ExtGState SMask
// cannot be safely rewritten in place based solely on page-content Do invocations.
void markNonPageFormRefs(fz_context* ctx, pdf_document* doc, std::map<int, FormInfo>* forms) {
    const int objCount = pdf_count_objects(ctx, doc);
    auto markRef = [&](pdf_obj* obj) {
        const int num = pdf_to_num(ctx, obj);
        if (num > 0) {
            auto it = forms->find(num);
            if (it != forms->end()) it->second.unsupported = true;
        }
    };
    std::function<void(pdf_obj*, int)> walk = [&](pdf_obj* node, int depth) {
        if (!node || depth > 16) return;
        markRef(node);
        if (pdf_is_array(ctx, node)) {
            const int n = pdf_array_len(ctx, node);
            for (int i = 0; i < n; ++i) walk(pdf_array_get(ctx, node, i), depth + 1);
        } else if (pdf_is_dict(ctx, node)) {
            const int n = pdf_dict_len(ctx, node);
            for (int i = 0; i < n; ++i) walk(pdf_dict_get_val(ctx, node, i), depth + 1);
        }
    };
    for (int n = 1; n < objCount; ++n) {
        pdf_obj* obj = pdf_load_object(ctx, doc, n);
        if (!obj) continue;
        fz_try(ctx) {
            if (pdf_is_dict(ctx, obj)) {
                if (pdf_dict_get(ctx, obj, PDF_NAME(AP))) walk(pdf_dict_get(ctx, obj, PDF_NAME(AP)), 0);
                if (pdf_dict_get(ctx, obj, PDF_NAME(SMask))) walk(pdf_dict_get(ctx, obj, PDF_NAME(SMask)), 0);
                if (pdf_dict_get_int(ctx, obj, PDF_NAME(PatternType)) == 1) {
                    walk(pdf_dict_get(ctx, obj, PDF_NAME(Resources)), 0);
                }
            }
        }
        fz_always(ctx) {
            pdf_drop_obj(ctx, obj);
        }
        fz_catch(ctx) {}
    }
}

struct SpotContext { const std::map<std::string, std::string>* names; int* changed; };
void recolor(fz_context* ctx, void* data, pdf_obj** cs, int*, float[FZ_MAX_COLORS]) {
    if (!cs || !*cs || !pdf_is_array(ctx, *cs) ||
        !pdf_name_eq(ctx, pdf_array_get(ctx, *cs, 0), PDF_NAME(Separation))) return;
    const char* name = pdf_array_get_name(ctx, *cs, 1);
    if (!name) return;
    auto* context = static_cast<SpotContext*>(data);
    for (const auto& item : *context->names)
        if (item.first == name && item.second != name) {
            pdf_obj* copy = pdf_copy_array(ctx, *cs);
            pdf_array_put_drop(ctx, copy, 1, pdf_new_name(ctx, item.second.c_str()));
            pdf_drop_obj(ctx, *cs);
            *cs = copy;
            ++*context->changed;
            break;
        }
}

bool filterSingleFormInPlace(fz_context* ctx, pdf_document* doc, pdf_obj* formRef,
                             pdf_obj* fallbackRes, pdf_filter_options* formOpts) {
    pdf_obj* newXobj = nullptr;
    fz_buffer* buf = nullptr;
    bool ok = false;
    fz_var(newXobj);
    fz_var(buf);
    fz_try(ctx) {
        pdf_obj* formRes = pdf_dict_get(ctx, formRef, PDF_NAME(Resources));
        if (!formRes) formRes = fallbackRes;
        newXobj = pdf_filter_xobject_instance(ctx, formRef, formRes, fz_identity, formOpts, nullptr);
        if (newXobj && pdf_to_num(ctx, newXobj) != pdf_to_num(ctx, formRef)) {
            buf = pdf_load_stream(ctx, newXobj);
            if (buf) pdf_update_stream(ctx, doc, formRef, buf, 0);
            pdf_obj* newRes = pdf_dict_get(ctx, newXobj, PDF_NAME(Resources));
            if (newRes) pdf_dict_put(ctx, formRef, PDF_NAME(Resources), newRes);
        }
        ok = true;
    }
    fz_always(ctx) {
        if (buf) fz_drop_buffer(ctx, buf);
        if (newXobj) pdf_drop_obj(ctx, newXobj);
    }
    fz_catch(ctx) {
        ok = false;
    }
    return ok;
}

bool rewrite(const char* input, const char* output, Raw* raw, char* error, size_t cap,
             bool dryRun = false) {
    if (raw->selection->spotMapping) {
        std::string conflictErr;
        if (!checkSpotMappingConflicts(input, raw->selection->spotNames, &conflictErr)) {
            std::snprintf(error, cap, "%s", conflictErr.c_str());
            return false;
        }
    }
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) { std::snprintf(error, cap, "Cannot create MuPDF context."); return false; }
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    bool ok = false;
    std::map<int, FormInfo> forms;
    bool scanIncomplete = false;
    fz_var(doc); fz_var(page);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, input);
        if (pdf_needs_password(ctx, doc))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Password-protected documents are not supported.");
        const int pages = pdf_count_pages(ctx, doc);
        for (int i = 0; i < pages; ++i) {
            page = pdf_load_page(ctx, doc, i);
            scanPageForms(ctx, doc, page, i, raw->profile, &forms, &scanIncomplete);
            fz_drop_page(ctx, &page->super); page = nullptr;
        }
        markNonPageFormRefs(ctx, doc, &forms);
        if (scanIncomplete) {
            for (auto& kv : forms) kv.second.unsupported = true;
        }

        pdf_color_filter_options color = {};
        SpotContext spot = {&raw->selection->spotNames, &raw->spots};
        color.opaque = &spot; color.color_rewrite = recolor;
        pdf_filter_factory filters[3] = {{factory, raw}, {nullptr, nullptr}, {nullptr, nullptr}};
        if (raw->selection->spotMapping) {
            filters[1].filter = pdf_new_color_filter;
            filters[1].options = &color;
        }
        pdf_filter_options options = {};
        options.recurse = raw->selection->spotMapping ? 1 : 0;
        options.no_update = dryRun ? 1 : 0;
        options.filters = filters;
        raw->initialState = nullptr;
        for (int i = 0; i < pages; ++i) {
            page = pdf_load_page(ctx, doc, i);
            pdf_filter_page_contents(ctx, doc, page, &options);
            fz_drop_page(ctx, &page->super); page = nullptr;
        }

        if (!raw->selection->spotMapping) {
            pdf_filter_options formOpts = {};
            formOpts.recurse = 0;
            formOpts.no_update = dryRun ? 1 : 0;
            formOpts.filters = filters;
            for (const auto& [num, info] : forms) {
                if (info.invocations == 0) continue;
                if (info.conflicting || info.unsupported) {
                    ++raw->skippedForms;
                    continue;
                }
                pdf_obj* formRef = pdf_new_indirect(ctx, doc, num, 0);
                if (formRef) {
                    pdf_page* formPage = pdf_load_page(ctx, doc, info.pageIndex);
                    pdf_obj* fallbackRes = formPage ? pdf_dict_get_inheritable(ctx, formPage->obj, PDF_NAME(Resources)) : nullptr;
                    raw->initialState = &info.inherited;
                    filterSingleFormInPlace(ctx, doc, formRef, fallbackRes, &formOpts);
                    if (formPage) fz_drop_page(ctx, &formPage->super);
                    pdf_drop_obj(ctx, formRef);
                }
            }
            raw->initialState = nullptr;
        }

        if (!dryRun) {
            pdf_write_options save = pdf_default_write_options;
            save.do_garbage = 1;
            pdf_save_document(ctx, doc, output, &save);
        }
        ok = true;
    }
    fz_always(ctx) {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        std::snprintf(error, cap, "%s", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    return ok;
}
bool previewSkippedOperators(const std::string& input, const PreflightProfile& profile,
                             const FixupSelection& selection, int* skippedText, int* skippedForms,
                             std::string* error) {
    Raw raw = {&profile, &selection, 0, 0, 0, 0, 0, 0, nullptr};
    char message[512] = {};
    if (!rewrite(input.c_str(), nullptr, &raw, message, sizeof(message), true)) {
        if (error) *error = message[0] ? message : "Could not inspect text operators.";
        return false;
    }
    if (skippedText) *skippedText = raw.skippedText;
    if (skippedForms) *skippedForms = raw.skippedForms;
    return true;
}
}
#endif

bool applyFixups(const std::string& input, const std::string& output,
                 const PreflightProfile& profile, const FixupSelection& selection,
                 FixupReport* report, std::string* error) {
    return applyFixups(input, output, profile, selection, {}, nullptr, nullptr, report, nullptr, error);
}

bool applyFixups(const std::string& input, const std::string& output,
                 const PreflightProfile& profile, const FixupSelection& selection,
                 const CancellationToken& cancel,
                 const std::shared_ptr<pexport::IFileOps>& ops,
                 const pexport::FileStat* expectedSource,
                 FixupReport* report,
                 PdfPublishResult* publishResult,
                 std::string* error) {
#if !PDFFIX_HAVE_MUPDF
    (void)input; (void)output; (void)profile; (void)selection; (void)cancel;
    (void)ops; (void)expectedSource; (void)report;
    if (publishResult) {
        publishResult->status = PdfPublishStatus::Failed;
        publishResult->committed = false;
        publishResult->error = "Fix-ups require MuPDF.";
    }
    if (error) *error = "Fix-ups require MuPDF.";
    return false;
#else
    namespace fs = std::filesystem;
    if (publishResult) *publishResult = PdfPublishResult();
    if (input.empty() || output.empty()) {
        if (publishResult) {
            publishResult->status = PdfPublishStatus::InvalidInput;
            publishResult->error = "Input and output are required.";
        }
        if (error) *error = "Input and output are required.";
        return false;
    }

    FixupReport preview;
    auto generateFn = [&](const std::string& stagedPath, std::string* genError) -> bool {
        auto fail = [&](const std::string& message) {
            if (genError) *genError = message;
            return false;
        };
        if (!previewFixups(input, profile, selection, &preview, genError)) return false;

        // Each selected fix gets its own input/output and verification. In particular,
        // expected hairline appearance changes cannot mask an overprint/spot difference.
        std::string previous = input;
        std::vector<fs::path> temporaries;
        // On Windows the verification engines may still have a temporary PDF open when an
        // early return first attempts cleanup. Retry after those engines have destructed.
        struct RemoveTemporaryFiles {
            const std::vector<fs::path>& paths;
            ~RemoveTemporaryFiles() {
                for (const auto& path : paths) {
                    std::error_code ignored;
                    fs::remove(path, ignored);
                }
            }
        } removeTemporaryFiles{temporaries};
        std::error_code ec;
        auto cleanup = [&]() {
            for (const auto& path : temporaries) fs::remove(path, ec);
        };
        const auto selected = [&](const std::string& name) {
            FixupSelection one;
            if (name == "hairline") one.hairlines = true;
            else if (name == "black-text-overprint") one.blackText = true;
            else if (name == "dieline-overprint") one.dielines = true;
            else if (name == "spot-mapping") {
                one.spotMapping = true;
                one.spotNames = selection.spotNames;
            }
            return one;
        };
        for (size_t index = 0; index < preview.fixes.size(); ++index) {
            if (cancel.isCancellationRequested()) {
                cleanup();
                return fail("Fix-ups cancelled.");
            }
            FixupCount& entry = preview.fixes[index];
            if (entry.willChange == 0) {
                entry.changed = 0;
                entry.verified = true;
                entry.verification = entry.skipped
                    ? "No supported objects to change; unsupported content was left unchanged."
                    : "No matching objects; the document was left unchanged.";
                continue;
            }
            if (entry.name == "bleed") {
                const fs::path temporary =
                    fs::u8path(stagedPath + ".step-" + std::to_string(index) + ".tmp");
                temporaries.push_back(temporary);
                BleedPlan plan;
                std::string bleedProblem;
                if (!planBleed(previous, profile, selection.bleedMode, &plan, &bleedProblem)) {
                    cleanup();
                    return fail(bleedProblem.empty() ? "Cannot plan the bleed fix-up." : bleedProblem);
                }
                if (plan.fixCount() == 0) {
                    temporaries.pop_back();
                    entry.changed = 0;
                    entry.verified = true;
                    entry.verification = "No page needs bleed on the current content.";
                    continue;
                }
                if (!writeBleed(previous, temporary.u8string(), plan, &bleedProblem)) {
                    cleanup();
                    return fail(bleedProblem.empty() ? "The bleed rewrite failed." : bleedProblem);
                }
                if (!verifyBleedOutput(previous, temporary.u8string(), profile, plan,
                                       &bleedProblem)) {
                    cleanup();
                    return fail(bleedProblem.empty() ? "The bleed verification failed." : bleedProblem);
                }
                entry.changed = plan.fixCount();
                entry.verified = true;
                entry.verification = bleedVerificationNote(selection.bleedMode);
                previous = temporary.u8string();
                continue;
            }
            const FixupSelection one = selected(entry.name);
            const fs::path temporary = fs::u8path(stagedPath + ".step-" + std::to_string(index) + ".tmp");
            temporaries.push_back(temporary);
            Raw raw = {&profile, &one, 0, 0, 0, 0, 0, 0, nullptr};
            char message[512] = {};
            if (!rewrite(previous.c_str(), temporary.u8string().c_str(), &raw, message, sizeof(message))) {
                cleanup();
                return fail(message[0] ? message : "The fix-up filter failed.");
            }
        PdfSeparationEngine before, after;
        std::string problem;
        if (!before.loadDocument(previous, &problem) ||
            !after.loadDocument(temporary.u8string(), &problem) ||
            before.pageCount() != after.pageCount()) {
            cleanup();
            return fail(problem.empty() ? "Cannot re-open or re-check saved PDF." : problem);
        }
        int beforeFindings = 0, afterFindings = 0;
        int mappedBefore = 0, mappedAfter = 0;
        const auto mappedObjects = [&](const PageObjects& page) {
            int count = 0;
            for (const auto& object : page.objects) {
                if (object.kind != ObjKind::Path && object.kind != ObjKind::Text) continue;
                bool match = false;
                for (const ObjColor* color : {&object.fill, &object.stroke})
                    if (color->kind == ColorSpaceKind::Separation)
                    for (const auto& ink : color->colorants) {
                        auto it = one.spotNames.find(ink);
                        if (it != one.spotNames.end() && it->second != it->first) match = true;
                    }
                if (match) ++count;
            }
            return count;
        };
        for (int page = 0; page < before.pageCount(); ++page) {
            // Geometry observations accompany every verification scan: the approved worst-direction
            // evaluation (decision D2) then applies EQUALLY to the before and after sides, so the
            // comparison stays consistent while using the production preflight semantics.
            PageObjects oldObjects, newObjects;
            PageImageScan oldImages, newImages;
            ScanOptions scanOptions;
            scanOptions.imageDetail = ImageDetail::Geometry;
            if (!before.scanObjects(page, scanOptions, &oldObjects, &oldImages, &problem) ||
                !after.scanObjects(page, scanOptions, &newObjects, &newImages, &problem) ||
                oldObjects.truncated || newObjects.truncated) {
                cleanup();
                return fail(problem.empty() ? "Object scan incomplete after Save As." : problem);
            }
            if (one.spotMapping) {
                mappedBefore += mappedObjects(oldObjects);
                mappedAfter += mappedObjects(newObjects);
            } else {
                beforeFindings += occurrences(runPreflight(oldObjects, profile, nullptr, nullptr, &oldImages), findingFor(entry.name));
                afterFindings += occurrences(runPreflight(newObjects, profile, nullptr, nullptr, &newImages), findingFor(entry.name));
            }
            if (one.hairlines) {
                std::vector<float> allowed;
                for (const auto& object : oldObjects.objects)
                    if (object.kind == ObjKind::Path && object.stroke.present &&
                        object.strokeWidthPt >= profile.limits.minLineWidthPt - .001f)
                        allowed.push_back(object.strokeWidthPt);
                const auto consume = [&](float width) {
                    for (size_t i = 0; i < allowed.size(); ++i)
                        if (std::fabs(allowed[i] - width) <= .01f) {
                            allowed.erase(allowed.begin() + static_cast<std::ptrdiff_t>(i));
                            return true;
                        }
                    return false;
                };
                for (const auto& object : newObjects.objects) {
                    if (object.kind != ObjKind::Path || !object.stroke.present) continue;
                    if (object.strokeWidthPt < profile.limits.minLineWidthPt - .001f) {
                        cleanup();
                        return fail("A path stroke remains below the minimum width.");
                    }
                    // A stroke that was already wide enough must keep its exact effective width.
                    // A width the filter cannot explain means it was scaled by a form usage it
                    // could not see, so the result would be a guess.
                    if (std::fabs(object.strokeWidthPt - profile.limits.minLineWidthPt) <= .01f)
                        continue;
                    if (!consume(object.strokeWidthPt)) {
                        cleanup();
                        return fail("A stroke that was already above the minimum changed width; "
                                    "a scaled Form XObject cannot be thickened safely. "
                                    "Unshare the form or correct each scaled use in the source PDF, "
                                    "then preview and Save As again.");
                    }
                }
            } else {
                PageSeparation a, b;
                if (!before.extractPage(page, 1200, &a, &problem) ||
                    !after.extractPage(page, 1200, &b, &problem)) {
                    cleanup();
                    return fail(problem.empty() ? "Could not compare ink plates." : problem);
                }
                if (one.spotMapping) {
                    std::map<std::string, std::string> mapping;
                    for (const auto& oldPlate : a.planes) {
                        auto it = one.spotNames.find(oldPlate.name);
                        if (it != one.spotNames.end()) mapping[it->first] = it->second;
                    }
                    const PlaneComparison compared = compareMappedPlates(a, b, mapping, 0);
                    if (!compared.comparable || compared.worstDiffPercent != 0.f) {
                        cleanup();
                        return fail("Ink plate comparison failed on page " +
                                    std::to_string(page+1) + " (" + compared.worstPlane + ", " +
                                    std::to_string(compared.worstDiffPercent) + "%): " +
                                    compared.note);
                    }
                } else {
                    std::vector<std::string> targets;
                    if (one.blackText) targets.push_back("Black");
                    if (one.dielines) {
                        for (const auto& plane : a.planes) {
                            if (plane.kind != kInkSpot) continue;
                            for (const auto& name : profile.dielineSpotNames)
                                if (normalized(plane.name) == normalized(name)) {
                                    targets.push_back(plane.name);
                                    break;
                                }
                        }
                    }
                    std::string note;
                    if (!overprintPlatesIntact(a, b, targets, &note)) {
                        cleanup();
                        return fail("Overprint verification failed on page " +
                                    std::to_string(page+1) + ": " + note);
                    }
                }
            }
        }
        if (one.spotMapping) {
            if (mappedBefore > 0 && raw.spots == 0) {
                cleanup();
                return fail("The filter did not rewrite any spot color space.");
            }
            if (mappedAfter > 0) {
                cleanup();
                return fail("A mapped spot color remains in text or path content after Save As.");
            }
            entry.changed = mappedBefore;
        } else {
            const int operatorChanges = one.hairlines ? raw.hairlines :
                one.blackText ? raw.text : raw.dielines;
            if (beforeFindings > afterFindings && operatorChanges == 0) {
                cleanup();
                return fail("The filter did not change any selected operator.");
            }
            if (afterFindings > beforeFindings) {
                cleanup();
                return fail("Re-run preflight found new occurrences of the targeted finding.");
            }
            entry.changed = beforeFindings - afterFindings;
            if (raw.skippedText > 0 && entry.skipped == 0) {
                entry.skipped = raw.skippedText;
                entry.reasons.push_back(std::to_string(raw.skippedText) +
                    " unsupported text show(s): Type 3 font or a render mode that paints no fill.");
            }
            if (raw.skippedForms > 0) {
                entry.skipped += raw.skippedForms;
                entry.reasons.push_back(std::to_string(raw.skippedForms) +
                    " shared or unsupported Form XObject(s) left unchanged.");
            }
        }
        entry.verified = true;
        entry.verification = one.hairlines
            ? "Re-scanned path widths and preflight; appearance is expected to change."
            : one.spotMapping
                ? "Re-scanned every page and compared the mapped ink plates (0% difference)."
                : "Re-scanned every page and checked the target plate plus overprint footprint.";
        previous = temporary.u8string();
    }
        if (temporaries.empty()) {
            fs::copy_file(fs::u8path(input), fs::u8path(stagedPath), fs::copy_options::overwrite_existing, ec);
            if (ec) return fail("Could not stage the output PDF.");
            return true;
        }
        fs::rename(temporaries.back(), fs::u8path(stagedPath), ec);
        if (ec) {
            cleanup();
            return fail("Could not stage the verified PDF.");
        }
        temporaries.pop_back();
        cleanup();
        return true;
    };

    auto verifyFn = [&](const std::string& stagedPath, std::string* verifyError) -> bool {
        PdfSeparationEngine check;
        std::string problem;
        if (!check.loadDocument(stagedPath, &problem) || check.pageCount() != preview.pages) {
            if (verifyError) {
                *verifyError = problem.empty() ? "The staged output could not be re-opened." : problem;
            }
            return false;
        }
        return true;
    };

    const bool ok = publishVerifiedPdf(input, output, "fixups", expectedSource, cancel, ops,
                                       generateFn, verifyFn, publishResult, error);
    if (ok && report) *report = std::move(preview);
    return ok;
#endif
}
}
