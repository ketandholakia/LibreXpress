#pragma once

// Register marks, ink names, ink patches and a text line in the side margins of a step and repeat layout, and the
// distortion factor. Specification: docs/prepress/MARKS_DISTORTION_SPEC.md. Nothing here knows about labels.

#include "PdfSeparationEngine.h"

#include <string>
#include <vector>

namespace pdffix {

struct LayoutInk {
    InkKind kind = kInkSpot;
    /** Matters for spot inks only. */
    std::string name;
    /** For the preview only. */
    RgbF rgb;
    bool operator==(const LayoutInk& other) const { return kind == other.kind && (kind != kInkSpot || name == other.name); }
};
/** "Cyan", ..., or the spot ink's name. */
std::string layoutInkTitle(const LayoutInk& ink);

/** Lengths are points in printed size. */
struct LayoutMarkOptions {
    /** The inks that get marks, in the order of the plates. */
    std::vector<LayoutInk> inks;
    bool registerMarks = false;
    double registerSizePt = 5 * 72 / 25.4;
    double registerLinePt = 0.1 * 72 / 25.4;
    /** 1 or 2. */
    int registerMarksPerSide = 1;
    bool inkNames = false;
    /** Height of the capital letters. */
    double letterHeightPt = 2 * 72 / 25.4;
    bool patches = false;
    double patchSizePt = 4 * 72 / 25.4;
    std::vector<int> tintsPercent = {100, 50};
    /** One line of text, printed in inks[textInk]. */
    std::string text;
    int textInk = 0;

    bool any() const { return registerMarks || inkNames || patches || !text.empty(); }
};

/** Move, line, curve and close with their points, in points from the page's top-left corner, y down. */
struct LayoutPath {
    std::string steps;  // 'm' 1 point, 'l' 1 point, 'c' 3 points, 'h' none
    std::vector<double> xy;
};

struct LayoutMark {
    enum class Kind { Register, InkName, Patch, Text, Crop } kind = Kind::Register;
    /** Everything it paints. */
    double rectPt[4] = {0, 0, 0, 0};
    /** Positions in LayoutMarkOptions::inks. */
    std::vector<int> inks;
    int tintPercent = 100;
    LayoutPath path;
    /** Above 0 the path is a line of this width, otherwise it is filled. */
    double linePt = 0;
};

/** A crop mark: a straight line across or down. It has no inks yet. */
LayoutMark cropMark(double x0, double y0, double x1, double y1, double linePt);

/** Where the marks go. False with the reason when there is no room, or a letter cannot be drawn. */
bool planLayoutMarks(const LayoutMarkOptions& options, double pageWidthPt, double pageHeightPt, double sideMarginPt,
                     double bleedPt, std::vector<LayoutMark>* marks, std::vector<std::string>* notes, std::string* error);

/**
 * The PDF operators for the marks, y up. They use the resources /MarkOverprint and /MarkInk<n>, where n is the
 * position of a spot ink in LayoutMarkOptions::inks.
 */
std::string layoutMarksDrawing(const std::vector<LayoutMark>& marks, const std::vector<LayoutInk>& inks, double pageHeightPt);

/** Distance to the page edge, to the bleed and to other marks. */
constexpr double kLayoutMarkClearPt = 72 / 25.4;

/** Plate size divided by printed size. 1 = no distortion. */
constexpr double kMinHeightFactor = 0.85;
inline double heightFactorFromPercent(double percent) { return 1 - percent / 100; }
/** `k` is the length that the plate gains on the cylinder; both in the same unit. */
inline double heightFactorFromK(double k, double repeat) { return repeat > 0 ? 1 - k / repeat : 0; }
inline double plateK(double thickness, double baseThickness) { return 2 * 3.14159265358979323846 * (thickness - baseThickness); }

/** `value` with at most 7 decimals and a space, as PDF operators need it. */
void appendPdfNumber(std::string* text, double value);

}  // namespace pdffix
