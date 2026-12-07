#include "Preflight.h"
#include "PreflightProfile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace pdffix {
namespace {

bool isSpot(const ObjColor& c) {
    return c.kind == ColorSpaceKind::Separation || c.kind == ColorSpaceKind::DeviceN;
}

bool isWhite(const ObjColor& c) {
    if (!c.present) return false;
    const float eps = 0.002f;
    switch (c.kind) {
        case ColorSpaceKind::Cmyk:
            return c.comps.size() >= 4 && c.comps[0] < eps && c.comps[1] < eps && c.comps[2] < eps &&
                   c.comps[3] < eps;
        case ColorSpaceKind::Gray:
            return !c.comps.empty() && c.comps[0] > 1.f - eps;
        case ColorSpaceKind::Rgb:
            return c.comps.size() >= 3 && c.comps[0] > 1.f - eps && c.comps[1] > 1.f - eps &&
                   c.comps[2] > 1.f - eps;
        default:
            return false;
    }
}

/** Rich black: strong K with real amounts of the other process inks. */
bool isRichBlack(const ObjColor& c) {
    if (!c.present || c.kind != ColorSpaceKind::Cmyk || c.comps.size() < 4) return false;
    return c.comps[3] >= 0.8f && (c.comps[0] + c.comps[1] + c.comps[2]) >= 0.2f;
}

std::string fmt(const char* format, double a) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), format, a);
    return buf;
}

std::string plural(size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

}  // namespace

const char* severityName(Severity severity) {
    switch (severity) {
        case Severity::Error: return "ERROR";
        case Severity::Warning: return "WARN";
        case Severity::Info: return "INFO";
    }
    return "INFO";
}

float colorTacPercent(const ObjColor& c) {
    if (!c.present || isSpot(c)) return -1.f;
    if (c.kind == ColorSpaceKind::Cmyk && c.comps.size() >= 4) {
        return (c.comps[0] + c.comps[1] + c.comps[2] + c.comps[3]) * 100.f;
    }
    if (c.hasCmyk) return (c.cmyk[0] + c.cmyk[1] + c.cmyk[2] + c.cmyk[3]) * 100.f;
    return -1.f;
}

namespace {

std::vector<PreflightFinding> runPreflightImpl(const PageObjects& page, const PreflightLimits& limits,
                                               const PageGeometry* geometry,
                                               const std::map<std::string, PreflightRuleConfig>* rules) {
    std::vector<PreflightFinding> out;

    std::vector<int> tacIds, rgbIds, labIds, richSmallTextIds, hairlineIds, lowResIds, rgbImageIds,
        whiteOverprintIds, overprintIds;
    float maxTac = 0.f;
    float minPpi = 1e30f;
    float thinnest = 1e30f;
    std::map<std::string, std::vector<int>> spotIds;  // spot name -> objects

    for (const PageObject& o : page.objects) {
        const ObjColor* colors[2] = {&o.fill, &o.stroke};

        // --- colour checks (fills and strokes) ---
        bool tacHit = false, rgbHit = false, labHit = false;
        for (const ObjColor* c : colors) {
            if (!c->present) continue;
            const float tac = colorTacPercent(*c);
            if (tac > limits.maxTacPercent + 0.05f) {
                tacHit = true;
                maxTac = std::max(maxTac, tac);
            }
            if (c->kind == ColorSpaceKind::Rgb) rgbHit = true;
            if (c->kind == ColorSpaceKind::Lab) labHit = true;
            if (isSpot(*c)) {
                std::string name = c->colorants.empty() ? c->csName : c->colorants[0];
                if (c->kind == ColorSpaceKind::DeviceN) name = "DeviceN: " + name;
                std::vector<int>& ids = spotIds[name];
                if (ids.empty() || ids.back() != o.id) ids.push_back(o.id);
            }
        }
        if (tacHit) tacIds.push_back(o.id);
        if (rgbHit && limits.flagRgb) rgbIds.push_back(o.id);
        if (labHit) labIds.push_back(o.id);

        // --- rich black on small text ---
        if (o.kind == ObjKind::Text && o.fill.present && isRichBlack(o.fill) &&
            (o.y1 - o.y0) < limits.smallTextHeightPt) {
            richSmallTextIds.push_back(o.id);
        }

        // --- hairlines ---
        if (o.stroke.present && o.strokeWidthPt < limits.minLineWidthPt) {
            hairlineIds.push_back(o.id);
            thinnest = std::min(thinnest, o.strokeWidthPt);
        }

        // --- images ---
        if (o.kind == ObjKind::Image) {
            const float ppi = std::min(o.imagePpiX, o.imagePpiY);
            if (ppi > 0.f && ppi < limits.minImagePpi) {
                lowResIds.push_back(o.id);
                minPpi = std::min(minPpi, ppi);
            }
            if (limits.flagRgb && o.imageColorspace.find("RGB") != std::string::npos) {
                rgbImageIds.push_back(o.id);
            }
        }

        // --- overprint ---
        if (o.overprint) {
            overprintIds.push_back(o.id);
            if (o.fill.present && isWhite(o.fill)) whiteOverprintIds.push_back(o.id);
        }
    }

    auto add = [&](Severity sev, const char* code, std::string message, std::vector<int> ids) {
        if (rules) {
            const auto configured = rules->find(code);
            if (configured != rules->end()) {
                if (!configured->second.enabled) return;
                sev = configured->second.severity;
            }
        }
        PreflightFinding f;
        f.severity = sev;
        f.code = code;
        f.message = std::move(message);
        f.objectIds = std::move(ids);
        out.push_back(std::move(f));
    };

    if (!whiteOverprintIds.empty()) {
        add(Severity::Error, "white-overprint",
            plural(whiteOverprintIds.size(), "white object is", "white objects are") +
                " set to overprint and will not print",
            whiteOverprintIds);
    }
    if (!tacIds.empty()) {
        add(Severity::Warning, "tac",
            plural(tacIds.size(), "object exceeds", "objects exceed") +
                fmt(" %.0f%% total ink", limits.maxTacPercent) + fmt(" (highest %.0f%%)", maxTac),
            tacIds);
    }
    if (!rgbIds.empty()) {
        add(Severity::Warning, "rgb-color",
            plural(rgbIds.size(), "object uses", "objects use") + " RGB color", rgbIds);
    }
    if (!rgbImageIds.empty()) {
        add(Severity::Warning, "rgb-image",
            plural(rgbImageIds.size(), "RGB image", "RGB images"), rgbImageIds);
    }
    if (!labIds.empty()) {
        add(Severity::Warning, "lab-color",
            plural(labIds.size(), "object uses", "objects use") + " Lab color", labIds);
    }
    if (!lowResIds.empty()) {
        add(Severity::Warning, "low-res-image",
            plural(lowResIds.size(), "image is", "images are") +
                fmt(" below %.0f ppi", limits.minImagePpi) + fmt(" (lowest %.0f ppi)", minPpi),
            lowResIds);
    }
    if (!hairlineIds.empty()) {
        add(Severity::Warning, "hairline",
            plural(hairlineIds.size(), "stroke is", "strokes are") +
                fmt(" thinner than %.2f pt", limits.minLineWidthPt) +
                (thinnest < 1e29f ? fmt(" (thinnest %.2f pt)", thinnest) : std::string()),
            hairlineIds);
    }
    if (!richSmallTextIds.empty()) {
        add(Severity::Warning, "rich-black-text",
            plural(richSmallTextIds.size(), "small text object uses", "small text objects use") +
                " rich black (misregistration risk)",
            richSmallTextIds);
    }
    for (const auto& entry : spotIds) {
        add(Severity::Info, "spot-color",
            "Spot color \"" + entry.first + "\" on " +
                plural(entry.second.size(), "object", "objects"),
            entry.second);
    }
    if (!overprintIds.empty()) {
        add(Severity::Info, "overprint",
            plural(overprintIds.size(), "object has", "objects have") + " overprint set",
            overprintIds);
    }
    if (page.truncated) {
        add(Severity::Warning, "incomplete-scan",
            "The page has too many objects; the checks cover only part of it", {});
    }

    if (geometry && geometry->available) {
        constexpr float kPtToMm = 25.4f / 72.f;

        // Fonts
        std::string names;
        size_t missing = 0;
        for (const FontInfo& font : geometry->fonts) {
            if (font.embedded || font.type3) continue;
            if (missing < 5) names += (missing ? ", " : "") + font.name;
            ++missing;
        }
        if (missing > 0) {
            if (missing > 5) names += ", ...";
            add(Severity::Error, "font-not-embedded",
                plural(missing, "font is", "fonts are") + " not embedded: " + names, {});
        }

        // Boxes
        if (!geometry->hasTrim) {
            add(Severity::Warning, "no-trim-box", "The page has no TrimBox, so its trim size cannot be verified", {});
        } else if (!geometry->hasBleed) {
            add(Severity::Info, "no-bleed-box", "The page has a TrimBox but no BleedBox", {});
        }

        if (geometry->hasTrim && geometry->hasBleed && limits.minBleedPt > 0.f) {
            const float* t = geometry->trim;
            const float* b = geometry->bleed;
            const float extent = std::min(std::min(t[0] - b[0], t[1] - b[1]), std::min(b[2] - t[2], b[3] - t[3]));
            if (extent < limits.minBleedPt - 0.05f) {
                add(Severity::Warning, "bleed-box-small",
                    fmt("BleedBox extends only %.1f mm beyond the trim", extent * kPtToMm) +
                        fmt(" (minimum %.1f mm)", limits.minBleedPt * kPtToMm),
                    {});
            }
        }

        // Artwork that reaches a trim edge but stops before the required bleed.
        if (geometry->hasTrim && limits.minBleedPt > 0.f) {
            const float* t = geometry->trim;
            const float eps = 0.5f;
            const float need = limits.minBleedPt;
            std::vector<int> shortIds;
            for (const PageObject& o : page.objects) {
                const bool paints = (o.fill.present && !isWhite(o.fill)) || o.stroke.present ||
                                    o.kind == ObjKind::Image || o.kind == ObjKind::Shading;
                if (!paints) continue;
                const bool overlapsX = o.x1 > t[0] + eps && o.x0 < t[2] - eps;
                const bool overlapsY = o.y1 > t[1] + eps && o.y0 < t[3] - eps;
                auto shortAt = [&](float edge, float objEdge, bool lowSide) {
                    // Object touches/crosses the trim edge...
                    const bool touches = lowSide ? (objEdge <= edge + eps) : (objEdge >= edge - eps);
                    // ...but does not go `need` beyond it.
                    const float beyond = lowSide ? (edge - objEdge) : (objEdge - edge);
                    return touches && beyond < need - eps;
                };
                const bool hit = (overlapsY && (shortAt(t[0], o.x0, true) || shortAt(t[2], o.x1, false))) ||
                                 (overlapsX && (shortAt(t[1], o.y0, true) || shortAt(t[3], o.y1, false)));
                if (hit) shortIds.push_back(o.id);
            }
            if (!shortIds.empty()) {
                add(Severity::Warning, "bleed-missing",
                    plural(shortIds.size(), "object reaches", "objects reach") + " the trim edge but " +
                        (shortIds.size() == 1 ? "does" : "do") +
                        fmt(" not extend %.1f mm into the bleed", need * kPtToMm),
                    shortIds);
            }
        }
    }

    std::stable_sort(out.begin(), out.end(), [](const PreflightFinding& a, const PreflightFinding& b) {
        return static_cast<int>(a.severity) > static_cast<int>(b.severity);
    });
    return out;
}

}  // namespace

std::vector<PreflightFinding> runPreflight(const PageObjects& page, const PreflightLimits& limits,
                                           const PageGeometry* geometry) {
    return runPreflightImpl(page, limits, geometry, nullptr);
}

std::vector<PreflightFinding> runPreflight(const PageObjects& page, const PreflightProfile& profile,
                                           const PageGeometry* geometry) {
    return runPreflightImpl(page, profile.limits, geometry, &profile.rules);
}

std::string formatReport(const std::vector<PreflightFinding>& findings) {
    if (findings.empty()) return "No problems found on this page.\n";
    std::string text;
    for (const PreflightFinding& f : findings) {
        text += std::string("[") + severityName(f.severity) + "] " + f.message + "\n";
    }
    return text;
}

std::vector<PageReport> preflightDocument(PdfSeparationEngine& engine, const PreflightLimits& limits,
                                          const std::atomic<bool>* cancel,
                                          const std::function<void(int, int)>& progress) {
    std::vector<PageReport> reports;
    const int total = engine.pageCount();
    for (int i = 0; i < total; ++i) {
        if (cancel && cancel->load()) break;
        PageReport report;
        report.pageIndex = i;
        PageObjects objects;
        report.scanned = engine.scanObjects(i, &objects, &report.error);
        if (report.scanned) {
            PageGeometry geometry;
            std::string ignored;
            const bool haveGeometry = engine.pageGeometry(i, &geometry, &ignored);
            report.findings = runPreflight(objects, limits, haveGeometry ? &geometry : nullptr);
        }
        reports.push_back(std::move(report));
        if (progress) progress(i + 1, total);
    }
    return reports;
}

std::vector<PageReport> preflightDocument(PdfSeparationEngine& engine, const PreflightProfile& profile,
                                          const std::atomic<bool>* cancel,
                                          const std::function<void(int, int)>& progress) {
    std::vector<PageReport> reports;
    const int total = engine.pageCount();
    for (int i = 0; i < total; ++i) {
        if (cancel && cancel->load()) break;
        PageReport report;
        report.pageIndex = i;
        PageObjects objects;
        report.scanned = engine.scanObjects(i, &objects, &report.error);
        if (report.scanned) {
            PageGeometry geometry;
            std::string ignored;
            const bool haveGeometry = engine.pageGeometry(i, &geometry, &ignored);
            report.findings = runPreflight(objects, profile, haveGeometry ? &geometry : nullptr);
        }
        reports.push_back(std::move(report));
        if (progress) progress(i + 1, total);
    }
    return reports;
}

std::string formatDocumentReport(const std::vector<PageReport>& pages) {
    std::string text;
    int cleanPages = 0;
    for (const PageReport& p : pages) {
        if (!p.scanned) {
            text += "Page " + std::to_string(p.pageIndex + 1) + ": could not be checked (" + p.error + ")\n";
            continue;
        }
        bool significant = false;
        for (const PreflightFinding& f : p.findings) {
            if (f.severity != Severity::Info) significant = true;
        }
        if (!significant && p.findings.empty()) {
            ++cleanPages;
            continue;
        }
        text += "Page " + std::to_string(p.pageIndex + 1) + "\n";
        for (const PreflightFinding& f : p.findings) {
            text += std::string("  [") + severityName(f.severity) + "] " + f.message + "\n";
        }
    }
    if (cleanPages > 0) text += std::to_string(cleanPages) + " page(s) without findings.\n";
    if (text.empty()) text = "No pages were checked.\n";
    return text;
}

}  // namespace pdffix
