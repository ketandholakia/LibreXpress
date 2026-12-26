#pragma once

// Stage 1 trapping between flat colour areas, written into a new verified PDF.
// Specification: docs/prepress/TRAPPING_SPEC.md.

#include "Cancellation.h"
#include "LayoutMarks.h"
#include "PdfPublication.h"
#include "PlateShape.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace pdffix {

enum class TrapDirection {
    Auto,       // lighter spreads into darker (undecided if |ND(A) - ND(B)| < 0.1)
    AToB,       // colour A spreads into colour B
    BToA,       // colour B spreads into colour A
    Off,        // do not trap this pair
};

struct TrapColor {
    /** Ink tint levels (0..255) aligned with TrapPlan::inks. */
    std::vector<uint8_t> tints;
    /** Estimated neutral density from display RGB (0.0 = paper). */
    double density = 0.0;
    /** Display RGB preview colour (0..255). */
    uint8_t rgb[3] = {255, 255, 255};
    bool operator==(const TrapColor& other) const { return tints == other.tints; }
    bool operator<(const TrapColor& other) const { return tints < other.tints; }
};

struct TrapPair {
    /** Stable key identifying this unordered colour pair (canonicalized A < B). */
    std::string key;
    TrapColor colorA;
    TrapColor colorB;
    /** Effective direction after applying user overrides. */
    TrapDirection direction = TrapDirection::Auto;
    /** True if |density(A) - density(B)| < 0.1 and the user has not chosen a direction. */
    bool equalDensity = false;
    /** True if this pair passes rules 4.1.1-4.1.3 and will be trapped when direction != Off and not undecided. */
    bool active = false;
    /** Reason when skipped or undecided (empty when trapped). */
    std::string note;
    /** Total shared boundary pixels observed at planning resolution. */
    uint64_t edgePixels = 0;
};

struct TrapStrip {
    std::string pairKey;
    /** Which ink index (into TrapPlan::inks) receives this overprint fill, and at what tint (0..255). */
    int inkIndex = -1;
    uint8_t tint = 0;
    /** Closed contour polygons in visible-page points (x, y from top-left). */
    std::vector<ShapeLoop> contours;
    /** Bounds of this strip in visible-page points. */
    double rectPt[4] = {0, 0, 0, 0};
};

struct TrappingOptions {
    int pageIndex = 0;
    /** Trap width in mm. Default from spec section 10: 0.15 mm. */
    double widthMm = 0.15;
    /** Inks switched off by the user (in addition to automatic die-line / white / varnish exclusions). */
    std::vector<std::string> disabledInks;
    /** When true, `enabledInks` is authoritative (ticks in the dialog decide, even for auto-excluded inks). */
    bool useExplicitInkSelection = false;
    std::vector<std::string> enabledInks;
    /** Per-pair user overrides keyed by TrapPair::key. */
    std::map<std::string, TrapDirection> pairOverrides;
    /** Planning & checking resolution (spec section 8: 1200 ppi). */
    double ppi = 1200.0;
};

struct TrappingPlan {
    double pagePt[4] = {0, 0, 0, 0};
    double ppi = 1200.0;
    double widthMm = 0.15;
    std::vector<LayoutInk> inks;
    /** True for each ink index that is excluded from trapping (rule 4.4). */
    std::vector<bool> inkExcluded;
    std::vector<TrapPair> pairs;
    std::vector<TrapStrip> strips;
    /** Approximate rectangles (pt) of edges skipped because an area was < 3 trap widths wide. */
    std::vector<std::array<double, 4>> skippedThinRects;
    /** Approximate rectangles (pt) of edges skipped because a side was a gradient or image. */
    std::vector<std::array<double, 4>> skippedNonFlatRects;
    int skippedThinCount = 0;
    int skippedNonFlatCount = 0;
    std::vector<std::string> warnings;
};

/** Returns true if this ink name is automatically excluded by rule 4.4 (die-line, white, varnish). */
bool isTrapExcludedInkName(const std::string& inkName);

/** Returns true if this page already carries a LibreXpress trapping mark. */
bool isPageMarkedTrapped(const std::string& input, int pageIndex);

/** Estimates neutral density from ink tints and display RGBs (0 = paper). */
double estimateNeutralDensity(const std::vector<uint8_t>& tints, const std::vector<LayoutInk>& inks,
                              uint8_t outRgb[3] = nullptr);

/**
 * Finds flat colour areas at `options.ppi` in tiles, detects touching colour pairs according to
 * spec rules 4.1-4.4, records skipped thin and gradient/image edges, and computes trap strip contours.
 * Does not modify any file.
 */
bool planTrapping(const std::string& input, const TrappingOptions& options, const CancellationToken& cancel,
                  const std::function<void(double)>& progress, TrappingPlan* plan, std::string* error);

/**
 * Writes the traps into a new PDF in an optional content layer named "Trap" with /OPM 1 overprint,
 * verifies it independently at 1200 ppi (spec section 6), and publishes it atomically to `output`.
 */
bool writeTrapping(const std::string& input, const std::string& output, const TrappingOptions& options,
                   const TrappingPlan& plan, const pexport::FileStat* expectedSource,
                   const CancellationToken& cancel, const std::function<void(double)>& progress,
                   PdfPublishResult* result, std::string* error,
                   const std::shared_ptr<pexport::IFileOps>& fileOps = nullptr);

/** Standalone verification check (spec section 6). Used by writeTrapping and forged-file tests. */
bool checkTrapping(const std::string& input, const std::string& output, const TrappingOptions& options,
                   const TrappingPlan& plan, const CancellationToken& cancel,
                   const std::function<void(double)>& progress, std::string* error);

}  // namespace pdffix
