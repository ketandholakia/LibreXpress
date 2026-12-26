#pragma once

// Places several pages of a PDF on sheets, as a new PDF. Specification: docs/prepress/IMPOSITION_SPEC.md.

#include "Cancellation.h"
#include "LayoutMarks.h"
#include "PdfPublication.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pdffix {

constexpr int kMaxImposedPages = 2000;

/** One page of the source PDF. Rectangles are x0, y0, x1, y1 in points from the visible page's top-left, y down. */
struct ImpositionPage {
    double widthPt = 0, heightPt = 0;
    /** What is placed: the TrimBox, or the visible page when there is no usable TrimBox. */
    double trimPt[4] = {0, 0, 0, 0};
    double mediaPt[4] = {0, 0, 0, 0};
    bool hasTrim = false;
};

struct CropMarkOptions {
    bool on = true;
    double lengthPt = 5 * 72 / 25.4;
    /** From the cut line to the mark. Not less than the bleed. */
    double offsetPt = 3 * 72 / 25.4;
    double linePt = 0.1 * 72 / 25.4;
};

/** Lengths are points on the sheet. */
struct ImpositionOptions {
    /** Positions in the source PDF, in the order in which they are placed. A page can be there more than once. */
    std::vector<int> pages;
    double sheetWidthPt = 0, sheetHeightPt = 0;
    int columns = 2, rows = 1;
    /** Before rotation. Both 0: the size of the widest and of the highest page. */
    double cellWidthPt = 0, cellHeightPt = 0;
    double gutterAcrossPt = 0, gutterDownPt = 0;
    /** Kept free on all four sides, and the gripper at the bottom edge on top of that. */
    double marginPt = 0, gripperPt = 0;
    double bleedPt = 0;
    /** 0, 90, 180 or 270 degrees clockwise, for every page. */
    int rotation = 0;
    /** Every second row or column is turned by another 180 degrees. */
    enum class Alternate { None, Rows, Columns } alternate = Alternate::None;
    /** Keep refuses a page that is larger than its cell. */
    enum class Scaling { Keep, ShrinkToFit, Fit } scaling = Scaling::Keep;
    CropMarkOptions cropMarks;
};

struct ImpositionPlan {
    /** As placed on the sheet, after rotation. */
    double cellWidthPt = 0, cellHeightPt = 0;
    int sheets = 0;
    struct Placement {
        int sheet = 0, row = 0, column = 0;
        int page = 0;
        int rotation = 0;
        double scale = 1;
        double cellPt[4] = {0, 0, 0, 0};
        /** The page at its cut size, in the middle of the cell. */
        double trimPt[4] = {0, 0, 0, 0};
        /** Nothing of this page prints outside: the page and as much bleed as there is room for. */
        double clipPt[4] = {0, 0, 0, 0};
    };
    /** Sheet by sheet, row by row from the top-left corner. */
    std::vector<Placement> placements;
    /** The same on every sheet, without inks: a sheet's marks print in the inks of its pages. */
    std::vector<LayoutMark> marks;
    std::vector<std::string> notes;
};

/** "1,3-5" gives 0, 2, 3, 4. "5-1" counts down. Empty gives all pages. */
bool parsePageList(const std::string& text, int pageCount, std::vector<int>* pages, std::string* error);

/** The size and TrimBox of every page. */
bool readImpositionPages(const std::string& input, std::vector<ImpositionPage>* pages, std::string* error);

/** The arithmetic only, without a PDF. The preview and the file use the same plan. */
bool planImposition(const ImpositionOptions& options, const std::vector<ImpositionPage>& document, ImpositionPlan* plan,
                    std::string* error);

/**
 * Writes the sheets as a new PDF and compares every placed page with the original before the file gets its name.
 * `input` is never changed. `progress` (0 to 1) is called on this thread.
 */
bool writeImposition(const std::string& input, const std::string& output, const ImpositionOptions& options,
                     const pexport::FileStat* expectedSource, const CancellationToken& cancel,
                     const std::function<void(double)>& progress, PdfPublishResult* result, std::string* error,
                     const std::shared_ptr<pexport::IFileOps>& fileOps = nullptr);

/** The check on its own: `sheets` holds exactly the pages that `options` ask for, and each prints like the original. */
bool checkImposition(const std::string& input, const std::string& sheets, const ImpositionOptions& options,
                     const CancellationToken& cancel, const std::function<void(double)>& progress, std::string* error);

}  // namespace pdffix
