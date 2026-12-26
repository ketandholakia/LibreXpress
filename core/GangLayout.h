#pragma once

// Places labels of different sizes, each with an ordered quantity, on one roll repeat or sheet.
// Specification: docs/prepress/GANG_LAYOUT_SPEC.md.

#include "Cancellation.h"
#include "Imposition.h"  // CropMarkOptions
#include "LayoutMarks.h"
#include "StepRepeat.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pdffix {

constexpr long long kMaxGangQuantity = 1000000000;

struct GangLabel {
    /** The file, page and label area, as for step and repeat. */
    StepRepeatLabel source;
    long long quantity = 0;
    /** 0, 90, 180 or 270 degrees clockwise. */
    int rotation = 0;
    /** The planner may turn the label by another 90 degrees. */
    bool mayTurn = false;
};

/** A roll (web width and repeat) or a sheet (width and height). */
struct GangMedia {
    double widthPt = 0;
    double heightPt = 0;
};

enum class GangCutting { Lanes, Guillotine, Free };

/** Lengths are points in printed size. */
struct GangOptions {
    std::vector<GangLabel> labels;
    GangCutting cutting = GangCutting::Lanes;
    /** For free positions only: lanes are always on a roll, guillotine cutting is always on sheets. */
    bool roll = true;
    std::vector<GangMedia> media;
    /** The least distance between two copies. */
    double gapAcrossPt = 0;
    double gapAroundPt = 0;
    double sideMarginPt = 0;
    double bleedPt = 0;
    /** Sheets only: the margin at the top and bottom, and the gripper at the bottom edge on top of that. */
    double endMarginPt = 0;
    double gripperPt = 0;
    LayoutMarkOptions marks;
    /** Guillotine cutting only: marks at the cuts. Their distance is never less than the bleed. */
    CropMarkOptions cropMarks;
    /** Rolls only, as in StepRepeatOptions. */
    double heightFactor = 1;

    bool onRoll() const { return cutting == GangCutting::Lanes || (cutting == GangCutting::Free && roll); }
};

/** Rectangles are x0, y0, x1, y1 from the top-left corner of the page, y down. */
struct GangCopy {
    int labelIndex = 0;
    int rotation = 0;
    double labelPt[4] = {0, 0, 0, 0};
    /** Nothing of this copy prints outside: the label and as much bleed as there is room for. */
    double clipPt[4] = {0, 0, 0, 0};
};

struct GangLabelResult {
    int copies = 0;
    long long produced = 0;
    long long overrun = 0;
};

struct GangPlan {
    int mediaIndex = 0;
    double pageWidthPt = 0;
    double pageHeightPt = 0;
    long long impressions = 0;
    /** The part of the media that is label, without bleed. */
    double usedPercent = 0;
    std::vector<GangCopy> copies;
    std::vector<GangLabelResult> results;
    std::vector<LayoutMark> marks;
    /** Without inks: they print in all inks of the layout. */
    std::vector<LayoutMark> cutMarks;
    std::vector<std::string> notes;
};

/** The arithmetic only, without a PDF. The preview and the file use the same plan. */
bool planGangLayout(const GangOptions& options, const CancellationToken& cancel, GangPlan* plan, std::string* error);

/** Checks a plan on its own, whichever method made it. */
bool validateGangPlan(const GangOptions& options, const GangPlan& plan, std::string* error);

/**
 * Writes the layout as a new PDF and compares every copy with its original label before the file gets its name.
 * `input` is the file of the labels without a path of their own, and it is never changed.
 */
bool writeGangLayout(const std::string& input, const std::string& output, const GangOptions& options,
                     const pexport::FileStat* expectedSource, const CancellationToken& cancel,
                     const std::function<void(double)>& progress, PdfPublishResult* result, std::string* error,
                     const std::shared_ptr<pexport::IFileOps>& fileOps = nullptr);

/** The check on its own: `layout` holds exactly the copies that `options` ask for, and each prints like its label. */
bool checkGangLayout(const std::string& input, const std::string& layout, const GangOptions& options,
                     const CancellationToken& cancel, const std::function<void(double)>& progress, std::string* error);

}  // namespace pdffix
