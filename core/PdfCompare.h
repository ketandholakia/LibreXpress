#pragma once

// Compares what two PDFs print, ink by ink. Read-only. Specification: docs/prepress/PDF_COMPARE_SPEC.md.

#include "Cancellation.h"
#include "PdfSeparationEngine.h"
#include "export/ExportFileOps.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace pdffix {

struct PdfCompareOptions {
    double ppi = 300;
    /** Differences up to this many levels (1/255) are ignored. */
    int allowedLevels = 2;
    /** -1 = all pages. */
    int pageIndex = -1;
    /** Above this many pixels on a page the resolution is lowered. */
    double maxPagePixels = 400e6;
};

struct PlateChange {
    std::string ink;
    int largestLevels = 0;
};

/** A rectangle around neighbouring pixels that differ, in points from the visible page's top-left. */
struct CompareArea {
    float x0Pt = 0, y0Pt = 0, x1Pt = 0, y1Pt = 0;
    std::vector<PlateChange> inks;
};

struct PageCompareResult {
    enum class State { NoDifferenceFound, Different, NotCompared };
    State state = State::NotCompared;
    int pageIndex = 0;
    /** The resolution really used. */
    double ppi = 0;
    /** NotCompared only. */
    std::string reason;
    /** The other file has no such page. The state is Different. */
    bool onlyInCurrent = false;
    bool onlyInReference = false;
    std::vector<std::string> addedInks;
    std::vector<std::string> removedInks;
    std::vector<PlateChange> changedInks;
    std::vector<std::string> notes;
    /** From top to bottom, at most kMaxCompareAreas. */
    std::vector<CompareArea> areas;
    bool moreAreas = false;
};

constexpr int kMaxCompareAreas = 1000;

struct PdfCompareReport {
    std::vector<PageCompareResult> pages;
    /** About the two files, not about one page. */
    std::vector<std::string> notes;
    int currentPageCount = 0;
    int referencePageCount = 0;
    int allowedLevels = 0;
    /** The pages that were not reached are NotCompared. */
    bool cancelled = false;
    pexport::FileStat currentStat;
    pexport::FileStat referenceStat;

    int count(PageCompareResult::State state) const;
    /** False when at least one page was not compared: "no differences" cannot be said then. */
    bool complete() const { return !pages.empty() && count(PageCompareResult::State::NotCompared) == 0; }
};

/**
 * Compares the files as they are on disk. False, with `error`, when nothing useful can be said: a file
 * cannot be opened, both names are the same file, or a file changed meanwhile. A page that cannot be
 * compared, and a cancelled run, are part of the report. `progress` (0 to 1) is called on this thread.
 */
bool comparePdfs(const std::string& current, const std::string& reference, const PdfCompareOptions& options,
                 PdfCompareReport* report, std::string* error, const CancellationToken& cancel = {},
                 const std::function<void(double)>& progress = {});

/**
 * The pixel rule (specification 5.3 to 5.5), without any PDF. A page is handed over in tiles that share one
 * pixel grid; every tile carries the pixels around the part it is responsible for.
 */
class PlateComparer {
public:
    struct Rect {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };
    PlateComparer(int widthPx, int heightPx, int allowedLevels);

    /**
     * Compares `core`, in page pixels, of two rasters whose top-left pixel is (originX, originY).
     * False when they do not fit together or two inks of one page have the same name.
     */
    bool addTile(const PageSeparation& current, const PageSeparation& reference, int originX, int originY,
                 const Rect& core, std::string* error);

    /** Fills the inks, areas and state of `result` and adds notes. */
    void finish(float pageWidthPt, float pageHeightPt, PageCompareResult* result) const;

private:
    struct Ink {
        InkKind kind = kInkSpot;
        std::string name;
        int currentPlane = -1;
        int referencePlane = -1;
        bool inkInCurrent = false;
        bool inkInReference = false;
        bool otherPreviewColour = false;
        int largest = 0;
    };
    struct Cell {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // pixels that differ, x1 and y1 included
    };
    bool matchInks(const PageSeparation& current, const PageSeparation& reference, std::string* error);
    void mark(int x, int y, size_t ink, int difference);

    int width_ = 0;
    int height_ = 0;
    int columns_ = 0;
    int rows_ = 0;
    int allowed_ = 0;
    std::vector<Ink> inks_;
    std::vector<std::int32_t> cellAt_;   // index into cells_, -1 = nothing differs there
    std::vector<Cell> cells_;
    std::vector<std::uint8_t> largest_;  // per cell and ink
};

}  // namespace pdffix
