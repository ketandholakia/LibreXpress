// ImageGeometry: effective resolution and shape of one image placement (Phase 7.1).
//
// Pure, Qt-free, MuPDF-free. All arithmetic is double precision. The method is the one
// validated by the Phase 7.0 numerical spike against a 120-digit reference on 4,110 matrices
// (spikes/evidence/phase7/numerics.md; corpus testdata/phase7_ppi_reference.csv):
//
//   J = [[a/w, c/h], [b/w, d/h]]                  pixel -> page points (points per pixel)
//   sigma1 = hypot(E, H) + hypot(F, G)             E=(p+s)/2 F=(p-s)/2 G=(r+q)/2 H=(r-q)/2
//   sigma2 = |a*d - b*c| / (w*h) / sigma1          determinant by FMA difference of products,
//                                                  from the exact (float-valued) inputs
//   orthogonal fast path: |U.V| <= 1e-15 |U||V|  -> singular values are the column lengths,
//                                                  so ppiMin == min(ppiU, ppiV) exactly
//
// The naive closed form sqrt((S +- sqrt(S^2 - 4D^2))/2) is deliberately NOT used: it loses the
// small singular value to cancellation (220 of 4,110 reference classes wrong in the spike).
//
// Conventions. The input is the device CTM MuPDF hands to fill_image: it maps the image unit
// square to page points in the scanner's page space (origin top-left, y down). (0,0) is the
// image's first pixel (top-left of the image as stored), (1,0) is the end of the first row.
//   U = (a, b) : image x axis (along a pixel row, width  w)
//   V = (c, d) : image y axis (down the rows,     height h)
// "Horizontal" and "vertical" PPI refer to the image's own axes, not to the page.
// The clipped bounding box and any resolution stored in the image file are never used.
#pragma once

#include <optional>

namespace pdffix {

enum class PlacementClass {
    Normal,        // sigma2/sigma1 >= 1e-4
    NearSingular,  // 1e-9 <= sigma2/sigma1 < 1e-4: valid, but strongly squashed
    Collapsed,     // sigma2/sigma1 < 1e-9: columns (almost) linearly dependent; the image is a line
    Invalid,       // non-finite matrix entry, w or h <= 0, or a zero-length image axis
};

const char* placementClassName(PlacementClass c);

struct PlacementPoint {
    double x = 0, y = 0;
};

/** Everything derived from one placement. Values that do not exist are empty, never 0 or inf. */
struct PlacementGeometry {
    PlacementClass cls = PlacementClass::Invalid;
    double ctm[6] = {0, 0, 0, 0, 0, 0};
    int widthPx = 0, heightPx = 0;

    // Present whenever every matrix entry is finite (even for Invalid pixel sizes).
    std::optional<PlacementPoint> corners[4];  // image (0,0) (1,0) (1,1) (0,1): TL TR BR BL of the stored image
    std::optional<double> edgeUPt, edgeVPt;    // |U|, |V| in points
    std::optional<double> areaPt2;             // |det| in square points (0 for a collapsed placement)

    // Resolution (pixels per inch). Empty when the value does not exist (zero axis, collapsed, invalid).
    std::optional<double> ppiU;    // horizontal: 72 w / |U| (today's per-axis value)
    std::optional<double> ppiV;    // vertical:   72 h / |V|
    std::optional<double> ppiMin;  // worst direction: 72 / sigma1
    std::optional<double> ppiMax;  // best direction:  72 / sigma2 (empty when collapsed)

    // Shape. Empty when undefined.
    std::optional<double> rotationDeg;      // direction of U, counter-clockwise as seen on the page, [0, 360)
    std::optional<double> skewDeg;          // 90 - angle(U, V): 0 when the axes are perpendicular, (-90, 90)
    std::optional<bool> mirrored;           // det < 0 in the y-down page space (validated by marker pixels in 7.0)
    std::optional<double> axisRatio;        // max(ppiU, ppiV) / min(ppiU, ppiV)
    std::optional<double> distortionRatio;  // sigma1 / sigma2 (principal; equals axisRatio only when orthogonal)

    bool hasResolution() const { return ppiMin.has_value(); }
};

/** Collapsed / near-singular thresholds on sigma2/sigma1 (plan section 5.5). */
constexpr double kCollapsedRatio = 1e-9;
constexpr double kNearSingularRatio = 1e-4;
/** Relative column dot product below which a placement is treated as orthogonal. */
constexpr double kOrthogonalTolerance = 1e-15;

/** ctm = {a, b, c, d, e, f}; widthPx/heightPx = image pixel size. Never throws. */
PlacementGeometry computePlacementGeometry(const double ctm[6], int widthPx, int heightPx);

/** a*b - c*d with one rounding error (Kahan's FMA formulation). */
double differenceOfProducts(double a, double b, double c, double d);

}  // namespace pdffix
