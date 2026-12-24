#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "ImageInspection.h"  // PageImageScan (optional geometry-aware rule input)
#include "ObjectModel.h"
#include "PageGeometry.h"

namespace pdffix {

struct PreflightProfile;

enum class Severity { Info, Warning, Error };

/** Thresholds for the checks. Defaults are common offset-print values; adjust per job. */
struct PreflightLimits {
    /** Maximum total ink (C+M+Y+K, percent) of a process colour. */
    float maxTacPercent = 300.f;
    /** Strokes thinner than this (points) may not reproduce; 0 pt "hairlines" always fail. */
    float minLineWidthPt = 0.25f;
    /** Images below this effective resolution are flagged. */
    float minImagePpi = 150.f;
    float minColorImagePpi = 300.f;
    float minGrayImagePpi = 300.f;
    float minBitmapImagePpi = 600.f;
    /** Text whose bounds are shorter than this (points) counts as "small" for rich black. */
    float smallTextHeightPt = 12.f;
    float minPositiveTextPt = 5.f;
    float minReverseTextPt = 6.f;
    float minSafeMarginPt = 8.504f;
    bool flagRgb = true;
    /** Minimum bleed beyond the TrimBox (points; default 3 mm). 0 turns the bleed checks off. */
    float minBleedPt = 8.504f;
};

/** One check result: a message and the objects it refers to (empty for page-level facts). */
struct PreflightFinding {
    Severity severity = Severity::Info;
    /** Stable identifier, e.g. "tac", "rgb-color", "spot-color". */
    std::string code;
    std::string message;
    std::vector<int> objectIds;
};

/** Total ink of a process-like colour in percent, or a negative value when not applicable
 *  (no colour, spot / DeviceN, or no CMYK equivalent). This is a nominal single-object
 *  component sum, not rendered page TAC. */
float colorTacPercent(const ObjColor& color);

/** Bounded rendered process TAC measurement from C, M, Y, K separation planes only. */
struct TacMeasurement {
    bool available = false;
    bool rasterSampled = false;
    float maxRenderedProcessTacPercent = 0.f;
    int widthPx = 0;
    int heightPx = 0;
    bool budgetExceeded = false;
    std::string limitation;
};

TacMeasurement measureRenderedProcessTac(const PageSeparation& raster);

/**
 * Runs every object-level check on one page. Errors first, then warnings, then info.
 * `images` (optional) carries the page's image observations (Phase 7.2). When present AND the
 * worst-direction seam is enabled (see preflight_testing below), the image-resolution rules use
 * the observation's verified ppiMin instead of the per-axis minimum; every other input stays
 * the same and PageObjects are not modified by this.
 */
std::vector<PreflightFinding> runPreflight(const PageObjects& page, const PreflightLimits& limits,
                                           const PageGeometry* geometry = nullptr,
                                           const PageSeparation* raster = nullptr,
                                           const PageImageScan* images = nullptr);
std::vector<PreflightFinding> runPreflight(const PageObjects& page, const PreflightProfile& profile,
                                           const PageGeometry* geometry = nullptr,
                                           const PageSeparation* raster = nullptr,
                                           const PageImageScan* images = nullptr);

/**
/**
 * Legacy comparison control, for REGRESSION TESTS ONLY (compiled into pdffix_core, inert unless
 * called). Decision D2 was APPROVED on 2026-12-10 (finding-difference review recorded in
 * spikes/evidence/phase7_5/finding_difference_report.md and PHASE7_5_NOTES.md): worst-direction
 * effective PPI is the production behaviour of the low-resolution image rules whenever the
 * caller supplies the page's image observations. This flag lets tests reproduce the retired
 * pre-7.5 per-axis behaviour for comparison; no production path sets it.
 */
namespace preflight_testing {
void setLegacyPerAxisPpi(bool on);
bool legacyPerAxisPpi();
}  // namespace preflight_testing

/**
 * Adds an "incomplete-scan" finding (profile severity / enablement apply) for a check that could
 * not run. A failed inspection must never look like a clean page.
 */
void addUnavailableFinding(std::vector<PreflightFinding>* findings, const PreflightProfile& profile,
                           const std::string& message);
std::string geometryUnavailableMessage(const std::string& error);

/** Plain-text report, one finding per line. */
std::string formatReport(const std::vector<PreflightFinding>& findings);

const char* severityName(Severity severity);

/** Findings of one page of a whole-document run. */
struct PageReport {
    int pageIndex = 0;
    /** False when the page could not be scanned; `error` says why. */
    bool scanned = false;
    std::string error;
    std::vector<PreflightFinding> findings;
};

/** Optional timing hook for document preflight; elapsed milliseconds per phase/page. */
using PreflightTiming = std::function<void(int, const char*, double)>;

/**
 * Scans every page and runs the checks. `progress(done, total)` is called after each page
 * (may be empty). Returns early, with the pages done so far, when `*cancel` becomes true.
 * Runs on the calling thread; the engine serialises its own calls.
 */
std::vector<PageReport> preflightDocument(PdfSeparationEngine& engine, const PreflightLimits& limits,
                                           const std::atomic<bool>* cancel,
                                           const std::function<void(int, int)>& progress);
std::vector<PageReport> preflightDocument(PdfSeparationEngine& engine, const PreflightProfile& profile,
                                           const std::atomic<bool>* cancel,
                                           const std::function<void(int, int)>& progress,
                                           const PreflightTiming& timing = {},
                                           RenderUsage usage = RenderUsage::Print);

/** Plain-text report for the whole document, grouped by page. Pages without findings are summarised. */
std::string formatDocumentReport(const std::vector<PageReport>& pages);

}  // namespace pdffix
