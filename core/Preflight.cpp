#include "Preflight.h"
#include "PreflightProfile.h"
#include <chrono>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <unordered_set>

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

bool isLight(const ObjColor& c) {
    constexpr float light = 0.9f;
    if (!c.present) return false;
    if (c.kind == ColorSpaceKind::Gray) return !c.comps.empty() && c.comps[0] >= light;
    if (c.kind == ColorSpaceKind::Rgb)
        return c.comps.size() >= 3 && c.comps[0] >= light && c.comps[1] >= light && c.comps[2] >= light;
    if (c.kind == ColorSpaceKind::Cmyk)
        return c.comps.size() >= 4 && c.comps[0] <= 0.02f && c.comps[1] <= 0.02f &&
               c.comps[2] <= 0.02f && c.comps[3] <= 0.02f;
    return false;
}

bool isBlackOnly(const ObjColor& c) {
    return c.present && c.kind == ColorSpaceKind::Cmyk && c.comps.size() >= 4 &&
           c.comps[0] <= 0.001f && c.comps[1] <= 0.001f && c.comps[2] <= 0.001f &&
           c.comps[3] >= 0.999f;
}

/** Black text in a gray space. Overprint mode 1 only spares zero components of DeviceCMYK, so
 *  this text knocks out the inks below it even when overprint is set. */
bool isGrayBlack(const ObjColor& c) {
    return c.present && c.kind == ColorSpaceKind::Gray && !c.comps.empty() && c.comps[0] <= 0.001f;
}

/** Process or no-ink colorants of a DeviceN space; everything else in it is a spot plate. */
bool isProcessColorant(const std::string& name) {
    return name == "Cyan" || name == "Magenta" || name == "Yellow" || name == "Black" || name == "None";
}

/** A gradient has no single colour: only its space and colorants are known. */
ObjColor shadingColor(const PageObject& o) {
    ObjColor c;
    if (o.kind != ObjKind::Shading || o.shadingSpaceKind == ColorSpaceKind::None) return c;
    c.present = true;
    c.kind = o.shadingSpaceKind;
    c.colorants = o.shadingColorants;
    return c;
}

std::string normalizeSpot(const std::string& input) {
    std::string out;
    for (unsigned char c : input) {
        if (std::isalnum(c)) out.push_back(static_cast<char>(std::toupper(c)));
    }
    if (!out.empty() && (out.back() == 'C' || out.back() == 'U' || out.back() == 'M')) out.pop_back();
    return out;
}

bool registrationName(const ObjColor& c) {
    if (!isSpot(c)) return false;
    for (const std::string& name : c.colorants) {
        std::string n;
        for (unsigned char ch : name) if (std::isalnum(ch)) n.push_back(static_cast<char>(std::toupper(ch)));
        if (n == "ALL" || n == "REGISTRATION" || n == "REGISTRATIONCOLOR") return true;
    }
    return false;
}

bool spotMatches(const ObjColor& c, const std::vector<std::string>& names) {
    if (!isSpot(c)) return false;
    const std::string key = normalizeSpot(c.colorants.empty() ? c.csName : c.colorants.front());
    for (const std::string& name : names)
        if (!key.empty() && key == normalizeSpot(name)) return true;
    return false;
}

float textSize(const PageObject& o) {
    return o.fontSizePt > 0.f ? o.fontSizePt : std::max(0.f, o.y1 - o.y0);
}

bool isDarkBackground(const PageObject& o, const PageObjects& objects, const PageSeparation* raster) {
    (void)objects;
    if (!raster || raster->widthPx <= 0 || raster->heightPx <= 0 || raster->pageWidthPt <= 0.f ||
        raster->pageHeightPt <= 0.f || raster->planes.empty()) return false;
    if (!std::isfinite(raster->pageWidthPt) || !std::isfinite(raster->pageHeightPt) ||
        !std::isfinite(o.x0) || !std::isfinite(o.x1) ||
        !std::isfinite(o.y0) || !std::isfinite(o.y1)) return false;
    // Clamp in floating point BEFORE converting to int. Huge finite object
    // bounds may overflow the intermediate float product, but not the cast.
    const int x0 = static_cast<int>(std::clamp<double>(
        std::floor(o.x0 * raster->widthPx / raster->pageWidthPt), 0, raster->widthPx - 1));
    const int x1 = static_cast<int>(std::clamp<double>(
        std::ceil(o.x1 * raster->widthPx / raster->pageWidthPt), x0 + 1, raster->widthPx));
    const int y0 = static_cast<int>(std::clamp<double>(
        std::floor(o.y0 * raster->heightPx / raster->pageHeightPt), 0, raster->heightPx - 1));
    const int y1 = static_cast<int>(std::clamp<double>(
        std::ceil(o.y1 * raster->heightPx / raster->pageHeightPt), y0 + 1, raster->heightPx));
    size_t sampled = 0, dark = 0;
    const int sx = std::max(1, (x1 - x0) / 64);
    const int sy = std::max(1, (y1 - y0) / 64);
    for (int y = y0; y < y1; y += sy) for (int x = x0; x < x1; x += sx) {
        int total = 0;
        for (const InkPlane& plane : raster->planes) {
            const size_t at = static_cast<size_t>(y) * raster->widthPx + x;
            if (at < plane.pixels.size()) total += plane.pixels[at];
        }
        ++sampled;
        if (total >= 128) ++dark;
    }
    return sampled > 0 && static_cast<float>(dark) / sampled >= 0.5f;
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

namespace preflight_testing {
namespace {
std::atomic<bool>& legacyPerAxisFlag() {
    static std::atomic<bool> flag{false};
    return flag;
}
}  // namespace
void setLegacyPerAxisPpi(bool on) { legacyPerAxisFlag().store(on, std::memory_order_release); }
bool legacyPerAxisPpi() { return legacyPerAxisFlag().load(std::memory_order_acquire); }
}  // namespace preflight_testing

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
        for (int i = 0; i < 4; ++i)
            if (!std::isfinite(c.comps[static_cast<size_t>(i)])) return -1.f;
        return (c.comps[0] + c.comps[1] + c.comps[2] + c.comps[3]) * 100.f;
    }
    if (c.hasCmyk) {
        for (int i = 0; i < 4; ++i)
            if (!std::isfinite(c.cmyk[i])) return -1.f;
        return (c.cmyk[0] + c.cmyk[1] + c.cmyk[2] + c.cmyk[3]) * 100.f;
    }
    return -1.f;
}

TacMeasurement measureRenderedProcessTac(const PageSeparation& raster) {
    TacMeasurement m;
    if (raster.widthPx <= 0 || raster.heightPx <= 0 || raster.planes.empty()) {
        m.limitation = "Page separation raster is unavailable.";
        return m;
    }
    constexpr std::uint64_t kMaxTacPixels = 64000000ULL;
    const std::uint64_t pixels = static_cast<std::uint64_t>(raster.widthPx) *
                                 static_cast<std::uint64_t>(raster.heightPx);
    if (pixels == 0 || pixels > kMaxTacPixels) {
        m.budgetExceeded = true;
        m.limitation = "Page raster exceeds the TAC analysis pixel budget.";
        return m;
    }
    m.widthPx = raster.widthPx;
    m.heightPx = raster.heightPx;
    std::vector<const InkPlane*> processPlanes;
    for (const InkPlane& plane : raster.planes) {
        if (plane.kind == kInkCyan || plane.kind == kInkMagenta ||
            plane.kind == kInkYellow || plane.kind == kInkBlack) {
            if (plane.pixels.size() >= pixels) processPlanes.push_back(&plane);
        }
    }
    m.available = true;
    m.rasterSampled = true;
    if (processPlanes.empty()) {
        m.limitation = "No process ink planes; spot inks are not converted to process TAC.";
        return m;
    }
    int maxSum = 0;
    std::uint64_t peak = 0;
    for (std::uint64_t i = 0; i < pixels; ++i) {
        int sum = 0;
        for (const InkPlane* p : processPlanes) sum += p->pixels[i];
        if (sum > maxSum) {
            maxSum = sum;
            peak = i;
        }
    }
    if (maxSum > 0) {
        const auto width = static_cast<std::uint64_t>(raster.widthPx);
        m.peakXPt = (static_cast<float>(peak % width) + 0.5f) * raster.pageWidthPt / raster.widthPx;
        m.peakYPt = (static_cast<float>(peak / width) + 0.5f) * raster.pageHeightPt / raster.heightPx;
    }
    m.maxRenderedProcessTacPercent = static_cast<float>(maxSum) * (100.f / 255.f);
    m.limitation = "Sampled from rendered process plates at " +
                   std::to_string(raster.widthPx) + "x" + std::to_string(raster.heightPx) + " px.";
    return m;
}

TacMeasurement measurePageProcessTac(PdfSeparationEngine& engine, int pageIndex, float pageWidthPt,
                                     float pageHeightPt, RenderUsage usage, const std::atomic<bool>* cancel,
                                     std::string* error, double maxPagePixels) {
    constexpr double kMinWidthPx = 600.0;        // small labels keep at least this much detail
    constexpr double kFineDetailPixels = 16e6;   // ... within this many pixels (very tall, narrow pages)
    constexpr int kTilePx = 1900;                // about 110 MiB per tile at MuPDF's limit of 32 inks
    TacMeasurement m;
    if (error) error->clear();
    if (!std::isfinite(pageWidthPt) || !std::isfinite(pageHeightPt) || pageWidthPt <= 0.f ||
        pageHeightPt <= 0.f || !(maxPagePixels >= 1.0)) {
        m.limitation = "Page size is unavailable.";
        if (error) *error = m.limitation;
        return m;
    }
    const double area = static_cast<double>(pageWidthPt) * pageHeightPt;
    double scale = std::max<double>(kTacMinPpi / 72.0,
                                    std::min(kMinWidthPx / pageWidthPt, std::sqrt(kFineDetailPixels / area)));
    if (area * scale * scale > maxPagePixels) {
        scale = std::sqrt(maxPagePixels / area);
        if (scale < kTacMinPpi / 72.0) m.unreliableBelowPt = static_cast<float>(2.0 / scale);
    }
    const int width = std::max(1, static_cast<int>(std::lround(pageWidthPt * scale)));
    const int height = std::max(1, static_cast<int>(std::lround(pageHeightPt * scale)));
    const int columns = (width - 1) / kTilePx + 1;
    const int rows = (height - 1) / kTilePx + 1;
    // Tile edges sit on whole pixels of one page-wide grid.
    const auto edge = [](int index, int count, int pixels, float lengthPt) {
        const auto px = static_cast<long long>(pixels) * index / count;
        return static_cast<float>(static_cast<double>(px) * lengthPt / pixels);
    };
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            if (cancel && cancel->load()) {
                m.limitation = "Cancelled.";
                if (error) *error = m.limitation;
                return m;
            }
            const float x0 = edge(column, columns, width, pageWidthPt);
            const float y0 = edge(row, rows, height, pageHeightPt);
            const float x1 = edge(column + 1, columns, width, pageWidthPt);
            const float y1 = edge(row + 1, rows, height, pageHeightPt);
            PageSeparation tile;
            std::string tileError;
            if (!engine.extractRegion(pageIndex, x0, y0, x1, y1, static_cast<float>(scale), &tile, &tileError,
                                      usage, false)) {
                m.limitation = tileError.empty() ? "Page could not be rendered." : tileError;
                if (error) *error = m.limitation;
                return m;
            }
            tile.pageWidthPt = x1 - x0;  // a region reports the whole page's size; the peak is per tile
            tile.pageHeightPt = y1 - y0;
            const TacMeasurement part = measureRenderedProcessTac(tile);
            if (!part.available) {
                m.limitation = part.limitation;
                if (error) *error = m.limitation;
                return m;
            }
            if (part.maxRenderedProcessTacPercent > m.maxRenderedProcessTacPercent) {
                m.maxRenderedProcessTacPercent = part.maxRenderedProcessTacPercent;
                m.peakXPt = x0 + part.peakXPt;
                m.peakYPt = y0 + part.peakYPt;
            }
        }
    }
    m.available = true;
    m.rasterSampled = true;
    m.widthPx = width;
    m.heightPx = height;
    m.limitation = "Sampled from rendered process plates at " + std::to_string(width) + "x" +
                   std::to_string(height) + " px.";
    return m;
}

namespace {

// Phase 7.5 optional rules (decisions D3/D4, plan section 7). Unlike the established rules, a
// rule listed here is DISABLED unless the profile map explicitly enables it: built-in profiles
// seed it disabled, legacy JSON without the keys resolves to disabled, and the legacy
// single-threshold limits mode never runs it.
constexpr const char* kOptionalImageRules[] = {"image-nonuniform-scale", "image-16bit", "image-mask-low-res"};

bool isOptionalImageRule(const char* code) {
    for (const char* optional : kOptionalImageRules)
        if (std::strcmp(code, optional) == 0) return true;
    return false;
}

std::vector<PreflightFinding> runPreflightImpl(const PageObjects& page, const PreflightLimits& limits,
                                               const PageGeometry* geometry,
                                               const std::map<std::string, PreflightRuleConfig>* rules,
                                               const std::vector<std::string>* dielineNames,
                                               const PageSeparation* raster,
                                               const PageImageScan* images,
                                               const TacMeasurement* tac) {
    constexpr float kPtToMm = 25.4f / 72.f;
    std::vector<PreflightFinding> out;
    const auto enabled = [&](const char* code) {
        if (isOptionalImageRule(code)) {
            if (!rules) return false;
            const auto found = rules->find(code);
            return found != rules->end() && found->second.enabled;
        }
        if (!rules) return true;
        const auto found = rules->find(code);
        return found == rules->end() || found->second.enabled;
    };
    const bool reverseEnabled = enabled("reverse-text-small");
    const bool hairlineEnabled = enabled("hairline");

    std::vector<int> tacIds, rgbIds, labIds, richSmallTextIds, hairlineIds, lowResIds, lowResColorIds,
        lowResGrayIds, lowResBitmapIds, rgbImageIds, whiteOverprintIds, overprintIds, smallTextIds,
        reverseTextIds, blackKnockoutIds, grayBlackTextIds, registrationIds, indexedIccIds, outsideTrimIds, safeMarginIds,
        nonUniformIds, image16BitIds, maskLowResIds;
    int maskUnchecked = 0;
    float worstAnisotropy = 0.f;
    float worstSkew = 0.f;
    float maxTac = 0.f;
    float minPpi = 1e30f;
    float minColorPpi = 1e30f, minGrayPpi = 1e30f, minBitmapPpi = 1e30f, minMaskPpi = 1e30f;
    float thinnest = 1e30f;
    std::map<std::string, std::vector<int>> spotIds;  // spot name -> objects
    std::map<std::string, std::map<std::string, std::vector<int>>> normalizedSpots;
    std::map<std::string, std::vector<std::string>> duplicateNames;
    std::vector<int> dielineIds;
    std::unordered_set<int> dielineIdSet, registrationIdSet;
    bool dielineFill = false;
    std::set<std::string> paintedSpotKeys;  // normalized colorant names painted by any object
    bool imageSpotSpace = false;            // a Separation/DeviceN image: its colorant is not attributable

    // Phase 7.5: verified placement geometry per recorded image object (only when the caller
    // supplied the page's image observations). One PageObject backs exactly one Selectable
    // observation, so the map is unambiguous (enforced by validateInventory and the equivalence
    // tests).
    std::map<int, const PlacementGeometry*> geomById;
    // Decision D2, APPROVED 2026-12-10 (finding-difference review recorded in
    // spikes/evidence/phase7_5/finding_difference_report.md): worst-direction evaluation is
    // the production behaviour whenever the caller supplies the page's image observations.
    // The retired per-axis behaviour remains available ONLY through the test control, and
    // applies naturally to callers that pass no observations (their per-axis fields are the
    // only data available; no fictional resolution is invented for them).
    const bool useWorstDirection = images != nullptr && !preflight_testing::legacyPerAxisPpi();
    std::map<std::string, const ImageResource*> resByKey;
    if (images) {
        for (const ImageObservation& o : images->observations)
            if (o.objectId) geomById[*o.objectId] = &o.placement.geometry;
        for (const ImageResource& r : images->resources) resByKey[r.key] = &r;
    }
    const bool maskRuleEnabled = enabled("image-mask-low-res");
    const bool nonUniformEnabled = enabled("image-nonuniform-scale");
    const bool rule16Enabled = enabled("image-16bit");

    auto addSpot = [&](const ObjColor& c, const PageObject& o, bool isFill) {
        if (!isSpot(c)) return;
        // Every colorant is its own plate: a DeviceN colour can carry several spots.
        std::vector<std::string> names;
        if (c.colorants.empty()) names.push_back(c.csName);
        for (const std::string& colorant : c.colorants)
            if (c.kind != ColorSpaceKind::DeviceN || !isProcessColorant(colorant)) names.push_back(colorant);
        for (const std::string& name : names) {
            auto& ids = spotIds[name];
            if (ids.empty() || ids.back() != o.id) ids.push_back(o.id);
            normalizedSpots[normalizeSpot(name)][name].push_back(o.id);
        }
        for (const std::string& colorant : c.colorants) paintedSpotKeys.insert(normalizeSpot(colorant));
        if (c.colorants.empty()) paintedSpotKeys.insert(normalizeSpot(c.csName));
        // Gradients are left out: the die-line fix-up cannot rewrite them.
        if (dielineNames && o.kind != ObjKind::Shading && spotMatches(c, *dielineNames)) {
            if (!o.overprint) {
                if (isFill) dielineFill = true;
                if (dielineIdSet.insert(o.id).second) dielineIds.push_back(o.id);
            }
        }
        if (registrationName(c) && registrationIdSet.insert(o.id).second)
            registrationIds.push_back(o.id);
    };

    for (const PageObject& o : page.objects) {
        const ObjColor shading = shadingColor(o);
        const ObjColor* colors[3] = {&o.fill, &o.stroke, &shading};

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
                addSpot(*c, o, c != &o.stroke);
            }
            if (c->kind == ColorSpaceKind::Cmyk && c->comps.size() >= 4 &&
                c->comps[0] >= 0.99f && c->comps[1] >= 0.99f && c->comps[2] >= 0.99f &&
                c->comps[3] >= 0.99f && registrationIdSet.insert(o.id).second)
                registrationIds.push_back(o.id);
        }
        if (tacHit) tacIds.push_back(o.id);
        if (rgbHit && limits.flagRgb) rgbIds.push_back(o.id);
        if (labHit) labIds.push_back(o.id);

        // --- rich black on small text ---
        if (o.kind == ObjKind::Text && o.fill.present && isRichBlack(o.fill) &&
            (o.y1 - o.y0) < limits.smallTextHeightPt) {
            richSmallTextIds.push_back(o.id);
        }
        if (o.kind == ObjKind::Text && o.fill.present) {
            const float size = textSize(o);
            if (!isLight(o.fill) && size > 0.f && size < limits.minPositiveTextPt)
                smallTextIds.push_back(o.id);
            if (reverseEnabled && isLight(o.fill) &&
                size > 0.f && size < limits.minReverseTextPt &&
                isDarkBackground(o, page, raster))
                reverseTextIds.push_back(o.id);
            if (isBlackOnly(o.fill) && !(o.overprint && o.opmKnown && o.opm == 1))
                blackKnockoutIds.push_back(o.id);
            if (isGrayBlack(o.fill)) grayBlackTextIds.push_back(o.id);
        }

        // --- hairlines ---
        if (hairlineEnabled && o.stroke.present &&
            (o.isHairlineOperator || (o.strokeWidthKnown && o.strokeWidthPt < limits.minLineWidthPt))) {
            hairlineIds.push_back(o.id);
            if (o.strokeWidthKnown) thinnest = std::min(thinnest, o.strokeWidthPt);
        }

        // --- images ---
        if (o.kind == ObjKind::Image || o.kind == ObjKind::ImageMask) {
            float ppi = std::min(o.imagePpiX, o.imagePpiY);
            if (useWorstDirection) {
                // Decision D2 (pending signed-off finding-difference review; the seam above is the
                // default-off gate). Worst-direction resolution from the verified placement
                // geometry. Orthogonal placements reproduce min(ppiU, ppiV) exactly (bit-for-bit
                // at threshold boundaries), so only genuinely sheared placements can differ.
                // Collapsed placements still report ppiMin; Invalid placements have none and keep
                // today's per-axis fallback (no fictional resolution is ever invented; an absent
                // value is never treated as 0 ppi).
                const auto found = geomById.find(o.id);
                if (found != geomById.end() && found->second->hasResolution())
                    ppi = static_cast<float>(*found->second->ppiMin);
            }
            const bool bitmap = o.imageBitsPerComponent == 1;
            const bool gray = !bitmap && (o.imageColorSpaceKind == ColorSpaceKind::Gray ||
                                          o.imageColorspace.find("Gray") != std::string::npos);
            const float threshold = bitmap ? limits.minBitmapImagePpi
                                  : gray ? limits.minGrayImagePpi : limits.minColorImagePpi;
            if (ppi > 0.f && ppi < (rules ? threshold : limits.minImagePpi)) {
                lowResIds.push_back(o.id);
                minPpi = std::min(minPpi, ppi);
                if (bitmap) { lowResBitmapIds.push_back(o.id); minBitmapPpi = std::min(minBitmapPpi, ppi); }
                else if (gray) { lowResGrayIds.push_back(o.id); minGrayPpi = std::min(minGrayPpi, ppi); }
                else { lowResColorIds.push_back(o.id); minColorPpi = std::min(minColorPpi, ppi); }
            }
            if (limits.flagRgb && o.imageColorspace.find("RGB") != std::string::npos) {
                rgbImageIds.push_back(o.id);
            }
            if (o.imageColorSpaceKind == ColorSpaceKind::Separation ||
                o.imageColorSpaceKind == ColorSpaceKind::DeviceN)
                imageSpotSpace = true;
            if (o.imageIndexed || o.imageColorSpaceKind == ColorSpaceKind::Indexed ||
                (o.imageIccBased && (o.imageColorSpaceKind == ColorSpaceKind::Rgb ||
                                     o.imageColorSpaceKind == ColorSpaceKind::Lab)))
                indexedIccIds.push_back(o.id);

            // --- Phase 7.5 optional rules (all disabled by default; decisions D3/D4) ---
            if (rule16Enabled && o.imageBitsPerComponent == 16) image16BitIds.push_back(o.id);
            const auto observed = images ? geomById.find(o.id) : geomById.end();
            if (nonUniformEnabled && observed != geomById.end()) {
                const PlacementGeometry& pg = *observed->second;
                // Plan section 7 thresholds: anisotropy > 1.02 or |skew| > 0.5 degrees.
                // Invalid/Collapsed placements carry no axisRatio/skew and are never reported.
                const bool skewed = pg.skewDeg && std::fabs(*pg.skewDeg) > 0.5;
                const bool stretched = pg.axisRatio && *pg.axisRatio > 1.02;
                if (skewed || stretched) {
                    nonUniformIds.push_back(o.id);
                    if (pg.axisRatio)
                        worstAnisotropy = std::max(worstAnisotropy, static_cast<float>(*pg.axisRatio));
                    if (pg.skewDeg) worstSkew = std::max(worstSkew, static_cast<float>(std::fabs(*pg.skewDeg)));
                }
            }
            if (maskRuleEnabled && observed != geomById.end()) {
                // D4: separately sampled soft/explicit masks are checked against the BASE
                // image's threshold, from the verified mask pixel dimensions and the base
                // placement's transform (computePlacementGeometry with the mask dimensions:
                // the same verified method, no second implementation). Colour-key masks are
                // not sampled bitmaps; stencils ARE the image and are covered by the 1-bit
                // rule; JPX SMaskInData alpha lives in the codestream (Unsupported).
                // Unknown/unavailable dimensions produce NO finding (never a fictional
                // low-resolution value); XObject placements whose metadata is unavailable
                // are counted for the single diagnostic emitted below.
                const auto foundObs = std::find_if(
                    images->observations.begin(), images->observations.end(),
                    [&](const ImageObservation& cand) { return cand.objectId && *cand.objectId == o.id; });
                if (foundObs != images->observations.end() && foundObs->resourceKey &&
                    foundObs->resourceKey->rfind("x", 0) == 0) {
                    const auto res = resByKey.find(*foundObs->resourceKey);
                    if (res != resByKey.end()) {
                        const ImageResource& r = *res->second;
                        const bool sampledMask = r.mask.isKnown() &&
                                                 (r.mask.value() == MaskKind::SoftMask || r.mask.value() == MaskKind::ExplicitMask);
                        const bool maskDimsKnown = sampledMask && r.maskWidthPx.isKnown() &&
                                                   r.maskHeightPx.isKnown();
                        if (maskDimsKnown) {
                            const PlacementGeometry maskGeom = computePlacementGeometry(
                                foundObs->placement.geometry.ctm, r.maskWidthPx.value(), r.maskHeightPx.value());
                            const float threshold = o.imageBitsPerComponent == 1 ? limits.minBitmapImagePpi
                                                  : gray ? limits.minGrayImagePpi
                                                         : limits.minColorImagePpi;
                            if (maskGeom.ppiMin && *maskGeom.ppiMin < static_cast<double>(threshold)) {
                                maskLowResIds.push_back(o.id);
                                minMaskPpi = std::min(minMaskPpi, static_cast<float>(*maskGeom.ppiMin));
                            }
                        } else if ((r.mask.isKnown() &&
                                    (r.mask.value() == MaskKind::SoftMask || r.mask.value() == MaskKind::ExplicitMask)) ||
                                   r.mask.state() == MetaState::Unavailable) {
                            // A sampled mask whose dimensions could not be read, or metadata
                            // that is unavailable outright. Deliberately NOT counted: colour
                            // keys (not bitmaps), stencils (checked as the image itself),
                            // SMaskInData (Unsupported), ConfirmedAbsent (no mask).
                            ++maskUnchecked;
                        }
                    }
                }
            }
        }

        // --- overprint ---
        if (o.overprint) {
            overprintIds.push_back(o.id);
            if (o.fill.present && isWhite(o.fill)) whiteOverprintIds.push_back(o.id);
        }
    }

    // Tiling-pattern artwork has no page position, so only its colours are checked. It cannot be
    // selected; its findings carry no object ids.
    size_t patternRgb = 0, patternRgbImages = 0, patternLab = 0, patternRegistration = 0, patternTac = 0;
    float patternMaxTac = 0.f;
    std::map<std::string, size_t> patternSpots;
    for (const PageObject& o : page.patternArtwork) {
        const ObjColor shading = shadingColor(o);
        bool rgb = false, lab = false, registration = false, tacHit = false;
        std::set<std::string> names;
        for (const ObjColor* c : {&o.fill, &o.stroke, &shading}) {
            if (!c->present) continue;
            rgb = rgb || c->kind == ColorSpaceKind::Rgb;
            lab = lab || c->kind == ColorSpaceKind::Lab;
            registration = registration || registrationName(*c) ||
                           (c->kind == ColorSpaceKind::Cmyk && c->comps.size() >= 4 && c->comps[0] >= 0.99f &&
                            c->comps[1] >= 0.99f && c->comps[2] >= 0.99f && c->comps[3] >= 0.99f);
            const float tac = colorTacPercent(*c);
            if (tac > limits.maxTacPercent + 0.05f) {
                tacHit = true;
                patternMaxTac = std::max(patternMaxTac, tac);
            }
            if (!isSpot(*c)) continue;
            if (c->colorants.empty()) names.insert(c->csName);
            for (const std::string& colorant : c->colorants) {
                paintedSpotKeys.insert(normalizeSpot(colorant));
                if (c->kind != ColorSpaceKind::DeviceN || !isProcessColorant(colorant)) names.insert(colorant);
            }
        }
        const bool image = o.kind == ObjKind::Image || o.kind == ObjKind::ImageMask;
        if (image && o.imageColorspace.find("RGB") != std::string::npos) ++patternRgbImages;
        if (o.imageColorSpaceKind == ColorSpaceKind::Separation || o.imageColorSpaceKind == ColorSpaceKind::DeviceN)
            imageSpotSpace = true;
        patternRgb += rgb;
        patternLab += lab;
        patternRegistration += registration;
        patternTac += tacHit;
        for (const std::string& name : names) ++patternSpots[name];
    }

    for (const auto& normalized : normalizedSpots) {
        if (normalized.first.empty() || normalized.second.size() < 2) continue;
        std::vector<std::string> names;
        std::vector<int> ids;
        for (const auto& entry : normalized.second) {
            names.push_back(entry.first);
            ids.insert(ids.end(), entry.second.begin(), entry.second.end());
        }
        if (names.size() > 1) {
            duplicateNames[normalized.first] = std::move(names);
            std::sort(ids.begin(), ids.end());
            ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
            // Attach the deduplicated object ids to the primary group below.
            normalizedSpots[normalized.first]["\x01ids"] = std::move(ids);
        }
    }

    if (geometry && geometry->available && geometry->hasTrim) {
        const float* t = geometry->trim;
        for (const PageObject& o : page.objects) {
            if (o.x1 <= t[0] || o.x0 >= t[2] || o.y1 <= t[1] || o.y0 >= t[3])
                outsideTrimIds.push_back(o.id);
        }
        const float margin = limits.minSafeMarginPt;
        if (margin > 0.f) for (const PageObject& o : page.objects) {
            const bool text = o.kind == ObjKind::Text;
            const float w = o.x1 - o.x0, h = o.y1 - o.y0;
            const bool barcode = (o.kind == ObjKind::Image || o.kind == ObjKind::ImageMask) &&
                                 w > 0.f && h > 0.f &&
                                 (w / h > 2.5f || h / w > 2.5f);
            if (!text && !barcode) continue;
            if ((o.x0 <= t[0] && o.y0 <= t[1] && o.x1 >= t[2] && o.y1 >= t[3]) ||
                spotMatches(o.fill, dielineNames ? *dielineNames : std::vector<std::string>{}) ||
                spotMatches(o.stroke, dielineNames ? *dielineNames : std::vector<std::string>{})) continue;
            const float left = o.x0 - t[0], top = o.y0 - t[1];
            const float right = t[2] - o.x1, bottom = t[3] - o.y1;
            if (std::min(std::min(left, right), std::min(top, bottom)) < margin)
                safeMarginIds.push_back(o.id);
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
    const TacMeasurement renderedTac =
        tac ? *tac : raster ? measureRenderedProcessTac(*raster) : TacMeasurement{};
    const bool renderedTacExceeded =
        renderedTac.available && renderedTac.maxRenderedProcessTacPercent > limits.maxTacPercent + 0.05f;
    if (!tacIds.empty() || renderedTacExceeded) {
        std::string msg;
        if (renderedTacExceeded) {
            msg = fmt("Rendered process TAC reaches %.0f%%", renderedTac.maxRenderedProcessTacPercent) +
                  fmt(" (limit %.0f%%, ", limits.maxTacPercent) +
                  std::to_string(renderedTac.widthPx) + "x" + std::to_string(renderedTac.heightPx) + " px)";
            if (renderedTac.peakXPt >= 0.f && renderedTac.peakYPt >= 0.f)
                msg += fmt(" at x %.1f mm", renderedTac.peakXPt * kPtToMm) +
                       fmt(", y %.1f mm from the top left", renderedTac.peakYPt * kPtToMm);
            if (!tacIds.empty()) {
                msg += "; " + plural(tacIds.size(), "object nominal sum exceeds",
                                     "objects nominal sums exceed") +
                       fmt(" %.0f%%", maxTac);
            }
        } else {
            msg = plural(tacIds.size(), "object nominal process sum exceeds",
                         "objects nominal process sums exceed") +
                  fmt(" %.0f%%", limits.maxTacPercent) + fmt(" (highest %.0f%%", maxTac) +
                  (renderedTac.available ? "; rendered process TAC within limit)" : "; vector-only, page raster unavailable)");
        }
        add(Severity::Warning, "tac", msg, tacIds);
    }
    if (!rgbIds.empty()) {
        add(Severity::Warning, "rgb-color",
            plural(rgbIds.size(), "object uses", "objects use") + " RGB color", rgbIds);
    }
    if (!rgbImageIds.empty()) {
        add(Severity::Warning, "rgb-image",
            plural(rgbImageIds.size(), "RGB image", "RGB images"), rgbImageIds);
    }
    if (patternTac > 0)
        add(Severity::Warning, "tac",
            plural(patternTac, "tiling-pattern object exceeds", "tiling-pattern objects exceed") +
                fmt(" %.0f%%", limits.maxTacPercent) + fmt(" nominal process ink (highest %.0f%%)", patternMaxTac), {});
    if (patternRgb > 0 && limits.flagRgb)
        add(Severity::Warning, "rgb-color",
            plural(patternRgb, "tiling-pattern object uses", "tiling-pattern objects use") + " RGB color", {});
    if (patternRgbImages > 0 && limits.flagRgb)
        add(Severity::Warning, "rgb-image",
            plural(patternRgbImages, "RGB image", "RGB images") + " inside a tiling pattern", {});
    if (patternLab > 0)
        add(Severity::Warning, "lab-color",
            plural(patternLab, "tiling-pattern object uses", "tiling-pattern objects use") + " Lab color", {});
    if (patternRegistration > 0)
        add(Severity::Error, "registration-color",
            plural(patternRegistration, "tiling-pattern object uses", "tiling-pattern objects use") +
                " registration color", {});
    if (!labIds.empty()) {
        add(Severity::Warning, "lab-color",
            plural(labIds.size(), "object uses", "objects use") + " Lab color", labIds);
    }
    if (!rules && !lowResIds.empty()) {
        add(Severity::Warning, "low-res-image",
            plural(lowResIds.size(), "image is", "images are") +
                fmt(" below %.0f ppi", limits.minImagePpi) + fmt(" (lowest %.0f ppi)", minPpi),
            lowResIds);
    }
    if (rules && !lowResColorIds.empty())
        add(Severity::Warning, "low-res-image",
            plural(lowResColorIds.size(), "color image is", "color images are") +
                fmt(" below %.0f ppi", limits.minColorImagePpi) + fmt(" (lowest %.0f ppi)", minColorPpi),
            lowResColorIds);
    if (rules && !lowResGrayIds.empty())
        add(Severity::Warning, "low-res-image-gray",
            plural(lowResGrayIds.size(), "grayscale image is", "grayscale images are") +
                fmt(" below %.0f ppi", limits.minGrayImagePpi) + fmt(" (lowest %.0f ppi)", minGrayPpi),
            lowResGrayIds);
    if (rules && !lowResBitmapIds.empty())
        add(Severity::Warning, "low-res-image-bitmap",
            plural(lowResBitmapIds.size(), "1-bit image is", "1-bit images are") +
                fmt(" below %.0f ppi", limits.minBitmapImagePpi) + fmt(" (lowest %.0f ppi)", minBitmapPpi),
            lowResBitmapIds);
    if (!nonUniformIds.empty())
        add(Severity::Info, "image-nonuniform-scale",
            plural(nonUniformIds.size(), "image is", "images are") +
                fmt(" placed non-uniformly (anisotropy up to %.2f", worstAnisotropy) +
                (worstSkew > 0.f ? fmt(", skew up to %.1f deg)", worstSkew) : std::string("")) + ")",
            nonUniformIds);
    if (!image16BitIds.empty())
        add(Severity::Info, "image-16bit",
            plural(image16BitIds.size(), "image uses", "images use") + " 16 bits per component",
            image16BitIds);
    if (!maskLowResIds.empty())
        add(Severity::Warning, "image-mask-low-res",
            plural(maskLowResIds.size(), "image mask is", "image masks are") +
                " below its image's resolution threshold" +
                fmt(" (lowest %.0f ppi)", minMaskPpi),
            maskLowResIds);
    if (maskUnchecked > 0)
        add(Severity::Info, "image-mask-low-res",
            plural(static_cast<size_t>(maskUnchecked), "image could not be", "images could not be") +
                " mask-checked: mask metadata unavailable", {});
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
    if (!smallTextIds.empty())
        add(Severity::Warning, "text-too-small",
            plural(smallTextIds.size(), "text object is", "text objects are") +
                fmt(" smaller than %.1f pt", limits.minPositiveTextPt), smallTextIds);
    if (!reverseTextIds.empty())
        add(Severity::Warning, "reverse-text-small",
            plural(reverseTextIds.size(), "reverse text object is", "reverse text objects are") +
                fmt(" smaller than %.1f pt on a dark background", limits.minReverseTextPt), reverseTextIds);
    if (!blackKnockoutIds.empty())
        add(Severity::Warning, "black-text-no-overprint",
            plural(blackKnockoutIds.size(), "black text object is", "black text objects are") +
                " 100% K only and not set to overprint", blackKnockoutIds);
    if (!grayBlackTextIds.empty())
        add(Severity::Warning, "black-text-gray",
            plural(grayBlackTextIds.size(), "black text object uses", "black text objects use") +
                " a gray color space instead of CMYK 100% K; it knocks out the inks below even if set to overprint",
            grayBlackTextIds);
    if (!registrationIds.empty())
        add(Severity::Error, "registration-color",
            plural(registrationIds.size(), "object uses", "objects use") + " registration color", registrationIds);
    for (const auto& names : duplicateNames) {
        const std::string& label = names.second.front();
        add(Severity::Warning, "spot-duplicates",
            "Spot colors appear to be duplicates: \"" + label + "\" and \"" + names.second.back() + "\"",
            normalizedSpots[names.first]["\x01ids"]);
    }
    if (!dielineIds.empty())
        add(Severity::Warning, "dieline-not-overprint",
            plural(dielineIds.size(), "technical spot object is", "technical spot objects are") +
                " not set to overprint" +
                (dielineFill ? "; a matching technical color is used as a fill, not just a stroke" : ""),
            dielineIds);
    if (!indexedIccIds.empty())
        add(Severity::Warning, "image-colorspace",
            plural(indexedIccIds.size(), "image uses", "images use") +
                " Indexed or ICCBased RGB/Lab color space", indexedIccIds);
    if (!outsideTrimIds.empty())
        add(Severity::Warning, "object-outside-trim",
            plural(outsideTrimIds.size(), "object lies", "objects lie") + " entirely outside the TrimBox",
            outsideTrimIds);
    if (!safeMarginIds.empty())
        add(Severity::Warning, "safe-margin",
            plural(safeMarginIds.size(), "text/barcode object is", "text/barcode objects are") +
                fmt(" within %.1f mm of the TrimBox edge", limits.minSafeMarginPt * kPtToMm),
            safeMarginIds);
    // Declared in the page resources but painted by no scanned object. Skipped when the scan is
    // incomplete or an image uses a spot space, since that colorant cannot be attributed by name.
    // Shadings and annotations are not scanned, so a hit is a hint to check, not proof.
    if (geometry && geometry->available && !page.truncated && !imageSpotSpace) {
        std::vector<std::string> unused;
        for (const std::string& name : geometry->spotNames) {
            const std::string key = normalizeSpot(name);
            if (!key.empty() && paintedSpotKeys.find(key) == paintedSpotKeys.end()) unused.push_back(name);
        }
        if (!unused.empty()) {
            std::string list;
            for (const std::string& name : unused) list += (list.empty() ? "\"" : ", \"") + name + "\"";
            add(Severity::Info, "spot-unused",
                plural(unused.size(), "spot color is", "spot colors are") +
                    " declared on the page but not painted by any object: " + list,
                {});
        }
    }
    for (const auto& entry : spotIds) {
        add(Severity::Info, "spot-color",
            "Spot color \"" + entry.first + "\" on " +
                plural(entry.second.size(), "object", "objects"),
            entry.second);
    }
    for (const auto& entry : patternSpots)
        add(Severity::Info, "spot-color",
            "Spot color \"" + entry.first + "\" on " +
                plural(entry.second, "tiling-pattern object", "tiling-pattern objects"), {});
    if (!overprintIds.empty()) {
        add(Severity::Info, "overprint",
            plural(overprintIds.size(), "object has", "objects have") + " overprint set",
            overprintIds);
    }
    if (page.truncated) {
        add(Severity::Warning, "incomplete-scan",
            "The page has too many objects; the checks cover only part of it", {});
    }
    if (geometry && (geometry->fontInspectionIncomplete || geometry->transparencyInspectionIncomplete)) {
        add(Severity::Warning, "incomplete-scan",
            "Resource traversal hit a cycle or safety budget; font or transparency inspection is incomplete", {});
    }
    if (geometry && geometry->spotInspectionIncomplete) {
        add(Severity::Warning, "incomplete-scan",
            "Spot resource cap reached; spot colorant inspection is incomplete", {});
    }
    if (renderedTac.budgetExceeded) {
        add(Severity::Warning, "incomplete-scan",
            "Rendered TAC analysis exceeded the pixel safety budget; coverage check is incomplete", {});
    }

    if (renderedTac.available && renderedTac.unreliableBelowPt > 0.f) {
        add(Severity::Warning, "incomplete-scan",
            "The page is too large to sample ink coverage at full resolution" +
                fmt("; heavy ink narrower than %.1f mm can be missed", renderedTac.unreliableBelowPt * kPtToMm),
            {});
    }

    if (geometry && geometry->available) {
        // Fonts
        std::string names;
        size_t missing = 0;
        for (const FontInfo& font : geometry->fonts) {
            if (font.embedded || font.status == FontStatus::NotApplicable) continue;
            if (missing < 5) names += (missing ? ", " : "") + font.name;
            ++missing;
        }
        if (geometry->transparencyUsed)
            add(Severity::Warning, "transparency-used",
                geometry->blendInspectionIncomplete
                    ? "Blend-mode inspection is incomplete: malformed or oversized metadata; transparency is unknown"
                    : "Transparency is used on this page; flattening is not yet available", {});
        if (missing > 0) {
            if (missing > 5) names += ", ...";
            add(Severity::Error, "font-not-embedded",
                plural(missing, "font is", "fonts are") + " not embedded: " + names, {});
        }

        // Boxes
        if (!geometry->mediaValid)
            add(Severity::Error, "media-box-invalid", "The page has no usable MediaBox", {});
        if (geometry->boxesOutsideMedia)
            add(Severity::Warning, "box-outside-media",
                "A page box (Crop, Trim, Bleed or Art) extends outside the MediaBox; "
                "it is clipped to the page, so trim and bleed sizes are not reliable", {});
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
        // An edge object counts as covered on an edge when other painting objects reach
        // the required depth beyond that edge and their extents along the edge together
        // cover the short object's extent along it (mirrored automatic-bleed copies do
        // exactly this while the original edge object itself still stops at trim).
        if (geometry->hasTrim && limits.minBleedPt > 0.f) {
            const float* t = geometry->trim;
            const float eps = 0.5f;
            const float need = limits.minBleedPt;
            std::vector<const PageObject*> paints;
            for (const PageObject& o : page.objects) {
                const bool paint = (o.fill.present && !isWhite(o.fill)) || o.stroke.present ||
                                   o.kind == ObjKind::Image || o.kind == ObjKind::Shading;
                if (paint) paints.push_back(&o);
            }
            // True when the other painting objects reach `need` beyond the trim edge
            // `line` and their extents along it (y for a vertical edge, x otherwise)
            // cover [objLo, objHi] via interval union with the eps tolerance.
            auto edgeCovered = [&](const PageObject& o, float line, bool lowSide, bool alongY) {
                const float objLo = alongY ? o.y0 : o.x0;
                const float objHi = alongY ? o.y1 : o.x1;
                std::vector<std::pair<float, float>> spans;
                for (const PageObject* c : paints) {
                    if (c == &o) continue;  // an object does not cover itself
                    const float nearSide = alongY ? c->x0 : c->y0;
                    const float farSide = alongY ? c->x1 : c->y1;
                    const float beyond = lowSide ? line - nearSide : farSide - line;
                    if (beyond < need - eps) continue;
                    spans.emplace_back(alongY ? c->y0 : c->x0, alongY ? c->y1 : c->x1);
                }
                std::sort(spans.begin(), spans.end());
                // Sweep with tolerance; the union covers the object when one merged
                // span reaches from (tolerantly) below objLo to (tolerantly) above objHi.
                float reach = objLo + eps;
                for (const auto& span : spans) {
                    if (span.first > reach) return false;  // gap above tolerance
                    reach = std::max(reach, span.second + eps);
                    if (reach >= objHi - eps) return true;
                }
                return false;
            };
            std::vector<int> shortIds;
            for (const PageObject* o : paints) {
                const bool overlapsX = o->x1 > t[0] + eps && o->x0 < t[2] - eps;
                const bool overlapsY = o->y1 > t[1] + eps && o->y0 < t[3] - eps;
                auto shortAt = [&](float edge, float objEdge, bool lowSide) {
                    // Object touches/crosses the trim edge...
                    const bool touches = lowSide ? (objEdge <= edge + eps) : (objEdge >= edge - eps);
                    // ...but does not go `need` beyond it.
                    const float beyond = lowSide ? (edge - objEdge) : (objEdge - edge);
                    return touches && beyond < need - eps;
                };
                const bool shortL = overlapsY && shortAt(t[0], o->x0, true);
                const bool shortR = overlapsY && shortAt(t[2], o->x1, false);
                const bool shortB = overlapsX && shortAt(t[1], o->y0, true);
                const bool shortT = overlapsX && shortAt(t[3], o->y1, false);
                if (!(shortL || shortR || shortB || shortT)) continue;
                const bool covered = (!shortL || edgeCovered(*o, t[0], true, true)) &&
                                     (!shortR || edgeCovered(*o, t[2], false, true)) &&
                                     (!shortB || edgeCovered(*o, t[1], true, false)) &&
                                     (!shortT || edgeCovered(*o, t[3], false, false));
                if (!covered) shortIds.push_back(o->id);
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
                                           const PageGeometry* geometry, const PageSeparation* raster,
                                           const PageImageScan* images) {
    static const std::vector<std::string> defaultDielineNames = {
        "DieCut", "Die Cut", "CutContour", "Cut Contour", "Thru-cut", "Thru Cut",
        "Crease", "Varnish", "White", "Foil", "Emboss"};
    return runPreflightImpl(page, limits, geometry, nullptr, &defaultDielineNames, raster, images, nullptr);
}

std::vector<PreflightFinding> runPreflight(const PageObjects& page, const PreflightProfile& profile,
                                           const PageGeometry* geometry, const PageSeparation* raster,
                                           const PageImageScan* images, const TacMeasurement* tac) {
    return runPreflightImpl(page, profile.limits, geometry, &profile.rules, &profile.dielineSpotNames, raster, images,
                            tac);
}

void addUnavailableFinding(std::vector<PreflightFinding>* findings, const PreflightProfile& profile,
                           const std::string& message) {
    PreflightRuleConfig config;  // enabled, Warning
    const auto found = profile.rules.find("incomplete-scan");
    if (found != profile.rules.end()) config = found->second;
    if (!config.enabled) return;
    findings->push_back(PreflightFinding{config.severity, "incomplete-scan", message, {}});
    std::stable_sort(findings->begin(), findings->end(), [](const PreflightFinding& a, const PreflightFinding& b) {
        return static_cast<int>(a.severity) > static_cast<int>(b.severity);
    });
}

std::string geometryUnavailableMessage(const std::string& error) {
    return "Page boxes, fonts and transparency could not be checked" + (error.empty() ? "" : ": " + error);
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
        { ScanOptions opts; opts.usage = RenderUsage::Print; report.scanned = engine.scanObjects(i, opts, &objects, nullptr, &report.error); }
        if (report.scanned) {
            PageGeometry geometry;
            std::string ignored;
            const bool haveGeometry = engine.pageGeometry(i, &geometry, &ignored);
            report.findings = runPreflight(objects, limits, haveGeometry ? &geometry : nullptr);
            if (!haveGeometry)
                addUnavailableFinding(&report.findings, PreflightProfile(), geometryUnavailableMessage(ignored));
        }
        reports.push_back(std::move(report));
        if (progress) progress(i + 1, total);
    }
    return reports;
}

std::vector<PageReport> preflightDocument(PdfSeparationEngine& engine, const PreflightProfile& profile,
                                           const std::atomic<bool>* cancel,
                                           const std::function<void(int, int)>& progress,
                                           const PreflightTiming& timing,
                                           RenderUsage usage) {
    using Clock = std::chrono::steady_clock;
    std::vector<PageReport> reports;
    const int total = engine.pageCount();
    for (int i = 0; i < total; ++i) {
        if (cancel && cancel->load()) break;
        PageReport report;
        report.pageIndex = i;
        PageObjects objects;
        auto start = Clock::now();
        // Scan-mode selection (stage H): the least expensive scan detail that supplies the
        // active rules. The approved low-resolution rules evaluate worst-direction (D2,
        // approved 2026-12-10), so they need verified placement geometry whenever enabled;
        // with every image rule disabled the scan stays the inexpensive None mode.
        bool needImageGeometry = false;
        if (!needImageGeometry) {
            const auto color = profile.rules.find("low-res-image");
            const auto gray = profile.rules.find("low-res-image-gray");
            const auto bitmap = profile.rules.find("low-res-image-bitmap");
            const bool colorOn = color == profile.rules.end() || color->second.enabled;
            const bool grayOn = gray == profile.rules.end() || gray->second.enabled;
            const bool bitmapOn = bitmap == profile.rules.end() || bitmap->second.enabled;
            needImageGeometry = colorOn || grayOn || bitmapOn;
        }
        // The mask rule additionally needs the declared resource metadata (mask dimensions):
        // Metadata mode includes everything Geometry provides, so it supersedes it.
        bool needImageMetadata = false;
        {
            const auto maskRule = profile.rules.find("image-mask-low-res");
            needImageMetadata = maskRule != profile.rules.end() && maskRule->second.enabled;
        }
        PageImageScan images;
        if (needImageMetadata) {
            ScanOptions options;
            options.imageDetail = ImageDetail::Metadata;
            options.usage = usage;
            report.scanned = engine.scanObjects(i, options, &objects, &images, &report.error);
        } else if (needImageGeometry) {
            ScanOptions options;
            options.imageDetail = ImageDetail::Geometry;
            options.usage = usage;
            report.scanned = engine.scanObjects(i, options, &objects, &images, &report.error);
        } else {
            { ScanOptions opts; opts.usage = usage; report.scanned = engine.scanObjects(i, opts, &objects, nullptr, &report.error); }
        }
        auto mark = [&](const char* phase) {
            if (timing) timing(i, phase, std::chrono::duration<double, std::milli>(Clock::now() - start).count());
            start = Clock::now();
        };
        mark("scan");
        if (report.scanned) {
            PageGeometry geometry;
            std::string ignored;
            const bool haveGeometry = engine.pageGeometry(i, &geometry, &ignored);
            mark("geometry");
            bool needsRaster = false;  // whole-page raster behind small reversed text
            const auto reverseRule = profile.rules.find("reverse-text-small");
            if (reverseRule == profile.rules.end() || reverseRule->second.enabled) {
                for (const PageObject& object : objects.objects) {
                    if (object.kind == ObjKind::Text && isLight(object.fill) &&
                        textSize(object) > 0.f && textSize(object) < profile.limits.minReverseTextPt) {
                        needsRaster = true;
                        break;
                    }
                }
            }
            const auto tacRule = profile.rules.find("tac");
            const bool needsTac = tacRule == profile.rules.end() || tacRule->second.enabled;
            TacMeasurement tac;
            std::string tacError;
            if (needsTac) {
                tac = measurePageProcessTac(engine, i, objects.pageWidthPt, objects.pageHeightPt, usage, cancel,
                                            &tacError);
                if (!tac.available && cancel && cancel->load()) break;  // do not report a half-checked page
            }
            PageSeparation raster;
            std::string rasterError;
            const bool haveRaster = needsRaster && engine.extractPage(i, 600, &raster, &rasterError, false, usage);
            if (needsRaster || needsTac) mark("raster");
            report.findings = runPreflight(objects, profile, haveGeometry ? &geometry : nullptr,
                                            haveRaster ? &raster : nullptr,
                                            needImageGeometry || needImageMetadata ? &images : nullptr,
                                            needsTac ? &tac : nullptr);
            if (!haveGeometry)
                addUnavailableFinding(&report.findings, profile, geometryUnavailableMessage(ignored));
            if (needsRaster && !haveRaster)
                addUnavailableFinding(&report.findings, profile,
                    "Small reversed text could not be checked" + (rasterError.empty() ? "" : ": " + rasterError));
            if (needsTac && !tac.available)
                addUnavailableFinding(&report.findings, profile,
                    "Rendered ink coverage could not be checked" + (tacError.empty() ? "" : ": " + tacError));
            if (usage == RenderUsage::Print) {
                std::vector<std::string> visWarnings;
                std::string visErr;
                if (!engine.detectUnsupportedVisibility(i, &visWarnings, &visErr)) {
                    report.findings.push_back(PreflightFinding{
                        Severity::Error, "unsupported-print-visibility",
                        visErr.empty() ? "Print visibility could not be verified." : visErr, {}});
                } else {
                    for (const auto& w : visWarnings) {
                        report.findings.push_back(PreflightFinding{
                            Severity::Error, "unsupported-print-visibility", w, {}});
                    }
                }
            }
            mark("rules");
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
