#pragma once

// Places one label many times in a new PDF. Specifications: docs/prepress/STEP_REPEAT_SPEC.md and, for marks and
// distortion, docs/prepress/MARKS_DISTORTION_SPEC.md.

#include "Cancellation.h"
#include "LayoutMarks.h"
#include "PdfPublication.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace pdffix {

constexpr int kMaxLayoutLabels = 24;
constexpr double kMaxLabelSizeDiffPt = 0.1 * 72.0 / 25.4;  // 0.1 mm

struct StepRepeatLabel {
    /** Empty means the main `input` file passed to writeStepRepeat/checkStepRepeat. */
    std::string path;
    int pageIndex = 0;
    /** Cut-size label area in points from the visible page's top-left (x0, y0, x1, y1). */
    double labelPt[4] = {0, 0, 0, 0};
    /** Optional stat to verify the source file did not change on disk while writing. */
    std::optional<pexport::FileStat> expectedStat;
};

enum class LabelPlacementMode {
    PerColumn,
    PerRow,
    PerPosition,
};

struct LayoutInkInfo {
    LayoutInk ink;
    std::vector<int> labelIndices;
};

struct LayoutInksReport {
    std::vector<LayoutInkInfo> inks;
    std::vector<std::string> warnings;
};

/** Lengths are PDF points. Rectangles are x0, y0, x1, y1 from the top-left corner, y down. */
struct StepRepeatOptions {
    int pageIndex = 0;
    /** The label at its cut size, without bleed, on the visible page. */
    double labelPt[4] = {0, 0, 0, 0};
    int columns = 1;
    int rows = 1;
    double gapAcrossPt = 0;
    double gapAroundPt = 0;
    /** Above 0: the page height. The gap around then follows from it and gapAroundPt is not used. */
    double repeatPt = 0;
    double sideMarginPt = 0;
    double bleedPt = 0;
    /** 0, 90, 180 or 270 degrees clockwise. */
    int rotation = 0;
    LayoutMarkOptions marks;
    /** Below 1 the whole page is made shorter by this factor, for a flexo plate. Every other length is a printed length. */
    double heightFactor = 1;
    /** Stage 2a: when empty or size 1, behaves as a classic single-label layout. */
    std::vector<StepRepeatLabel> labels;
    LabelPlacementMode placementMode = LabelPlacementMode::PerColumn;
    /** Used when placementMode == PerPosition: size == rows * columns, values in [0, labels.size()). */
    std::vector<int> positionLabels;

    bool isMultiLabel() const { return labels.size() > 1; }
};

/** In printed size, before heightFactor. */
struct StepRepeatPlan {
    double pageWidthPt = 0;
    double pageHeightPt = 0;
    double gapAroundPt = 0;
    struct Copy {
        int row = 0, column = 0;
        int labelIndex = 0;
        double labelPt[4] = {0, 0, 0, 0};
        /** Nothing of this copy prints outside: the label and as much bleed as there is room for. */
        double clipPt[4] = {0, 0, 0, 0};
    };
    /** Row by row from the top-left corner. */
    std::vector<Copy> copies;
    std::vector<LayoutMark> marks;
    /** For example, less bleed than asked for. */
    std::vector<std::string> notes;
};

constexpr double kMaxLayoutSidePt = 14400;
constexpr int kMaxLayoutCopies = 2000;

/** The arithmetic only, without a PDF. The preview and the file use the same plan. */
bool planStepRepeat(const StepRepeatOptions& options, StepRepeatPlan* plan, std::string* error);

/** The inks that print in the label and its bleed, in the order of the plates. Marks may use only these. */
bool findLayoutInks(const std::string& input, const StepRepeatOptions& options, const CancellationToken& cancel,
                    std::vector<LayoutInk>* inks, std::string* error);

/** Stage 2a: combined inks across all labels, with which labels use each and warnings for case/space collisions
 *  or differing alternate definitions / output intents. */
bool findMultiLabelInks(const std::string& input, const StepRepeatOptions& options, const CancellationToken& cancel,
                        LayoutInksReport* report, std::string* error);

/** The factor by which LibreXpress has already made this page shorter. 1 when it has not, or cannot tell. */
double recordedHeightFactor(const std::string& input, int pageIndex);

/**
 * Writes the layout as a new PDF and compares every copy with the original label before the file gets its name.
 * `input` is never changed. `progress` (0 to 1) is called on this thread.
 */
bool writeStepRepeat(const std::string& input, const std::string& output, const StepRepeatOptions& options,
                     const pexport::FileStat* expectedSource, const CancellationToken& cancel,
                     const std::function<void(double)>& progress, PdfPublishResult* result, std::string* error,
                     const std::shared_ptr<pexport::IFileOps>& fileOps = nullptr);

/** The check on its own: `layout` holds exactly the copies that `options` ask for, and each prints like the label. */
bool checkStepRepeat(const std::string& input, const std::string& layout, const StepRepeatOptions& options,
                     const CancellationToken& cancel, const std::function<void(double)>& progress, std::string* error);

}  // namespace pdffix
