#pragma once

// Adds one spot white underprint plate to a PDF page as a new verified PDF.
// Specification: docs/prepress/WHITE_PLATE_SPEC.md.

#include "Cancellation.h"
#include "LayoutMarks.h"
#include "PdfPublication.h"
#include "PlateShape.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pdffix {

constexpr double kMaxWhitePlateSidePt = 400.0 * 72.0 / 25.4;

struct WhitePlateOptions {
    enum class Mode { UnderArtwork, WholeLabelArea };
    enum class SmallParts { NoWhite, KeepWithoutShrink };

    int pageIndex = 0;
    /** Cut-size label area in points from the visible page's top-left (x0, y0, x1, y1). */
    double labelPt[4] = {0, 0, 0, 0};
    double bleedPt = 0;
    Mode mode = Mode::UnderArtwork;
    std::string inkName = "White";
    /** 0 to 1 mm. Suggested: 0.1 mm. */
    double shrinkMm = 0.1;
    SmallParts smallParts = SmallParts::NoWhite;
    bool includeWhiteObjects = true;
    /** White parts touching the edge of the label area are probably a background: off by default. */
    bool includeEdgeWhiteObjects = false;
    /** Ink names that get no white (for example technical inks such as Die Cut). */
    std::vector<std::string> disabledInks;
    /** Solid white rectangles (not shrunk), in visible-page points (x0, y0, x1, y1). */
    std::vector<std::array<double, 4>> boxesPt;
    /** Set true when the user confirms another ink named white/weiss/blanc is not a white plate. */
    bool confirmOtherWhiteInk = false;
    /** Suggested resolution from spec 5.5.5: 1200 ppi. */
    double ppi = 1200.0;
    /** UnderArtwork threshold: ink coverage 0..1 (spec 5.1.2: 5%). */
    double inkThreshold = 0.05;
};

struct WhitePlatePlan {
    struct WhiteObject {
        double rectPt[4] = {};
        bool touchesEdge = false;
        uint64_t pixels = 0;
    };
    struct LostPart {
        double rectPt[4] = {};
        uint64_t pixels = 0;
    };

    double areaPt[4] = {};
    double ppi = 1200.0;
    int widthPx = 0;
    int heightPx = 0;
    double coveragePercent = 0.0;
    std::vector<LayoutInk> inks;
    /** Closed contours in visible-page points (x, y from top-left). Used by both preview and PDF writer. */
    std::vector<ShapeLoop> contours;
    std::vector<WhiteObject> whiteObjects;
    std::vector<LostPart> lostParts;
    std::vector<std::array<double, 4>> suggestedBarcodeBoxes;
    std::vector<std::string> warnings;
    /** Final planned binary white mask at `ppi` over `areaPt` (1 bit per pixel). */
    BitMask mask;
    /** True when the page has another ink containing white/weiss/blanc (requires confirmOtherWhiteInk). */
    std::string otherWhiteInk;
};

/** Returns the recorded white ink name if this page already has a LibreXpress white plate mark, else "". */
std::string recordedWhitePlateInk(const std::string& input, int pageIndex);

/**
 * Reads the page and computes the white plate plan without modifying any file.
 * Both the preview window and writeWhitePlate use the same plan.
 */
bool planWhitePlate(const std::string& input, const WhitePlateOptions& options, const CancellationToken& cancel,
                    const std::function<void(double)>& progress, WhitePlatePlan* plan, std::string* error);

/**
 * Writes the new PDF with the white plate added and verifies it against `input` and `plan`
 * before publishing to `output`. `input` is never changed.
 */
bool writeWhitePlate(const std::string& input, const std::string& output, const WhitePlateOptions& options,
                     const WhitePlatePlan& plan, const pexport::FileStat* expectedSource,
                     const CancellationToken& cancel, const std::function<void(double)>& progress,
                     PdfPublishResult* result, std::string* error,
                     const std::shared_ptr<pexport::IFileOps>& fileOps = nullptr);

/** Standalone check (used by writeWhitePlate and mutation tests). */
bool checkWhitePlate(const std::string& input, const std::string& output, const WhitePlateOptions& options,
                     const WhitePlatePlan& plan, const CancellationToken& cancel,
                     const std::function<void(double)>& progress, std::string* error);

}  // namespace pdffix
