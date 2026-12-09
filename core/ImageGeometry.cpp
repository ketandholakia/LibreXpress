#include "ImageGeometry.h"

#include <algorithm>
#include <cmath>

namespace pdffix {

const char* placementClassName(PlacementClass c) {
    switch (c) {
        case PlacementClass::Normal: return "Normal";
        case PlacementClass::NearSingular: return "NearSingular";
        case PlacementClass::Collapsed: return "Collapsed";
        case PlacementClass::Invalid: return "Invalid";
    }
    return "Invalid";
}

double differenceOfProducts(double a, double b, double c, double d) {
    const double w = c * d;
    const double e = std::fma(-c, d, w);  // exact rounding error of c*d
    const double f = std::fma(a, b, -w);
    return f + e;
}

namespace {

constexpr double kPi = 3.14159265358979323846;

double degrees(double rad) { return rad * (180.0 / kPi); }

}  // namespace

PlacementGeometry computePlacementGeometry(const double ctm[6], int widthPx, int heightPx) {
    PlacementGeometry g;
    for (int i = 0; i < 6; ++i) g.ctm[i] = ctm[i];
    g.widthPx = widthPx;
    g.heightPx = heightPx;
    const double a = ctm[0], b = ctm[1], c = ctm[2], d = ctm[3], e = ctm[4], f = ctm[5];
    bool finite = true;
    for (int i = 0; i < 6; ++i) finite = finite && std::isfinite(ctm[i]);
    if (!finite) return g;  // Invalid, nothing derived

    // Pure placement geometry: defined for any finite matrix.
    const double unit[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (int k = 0; k < 4; ++k) {
        const double ux = unit[k][0], vy = unit[k][1];
        g.corners[k] = PlacementPoint{a * ux + c * vy + e, b * ux + d * vy + f};
    }
    const double ulen = std::hypot(a, b);
    const double vlen = std::hypot(c, d);
    const double det = differenceOfProducts(a, d, b, c);
    if (!std::isfinite(ulen) || !std::isfinite(vlen) || !std::isfinite(det)) return g;  // overflow: Invalid
    g.edgeUPt = ulen;
    g.edgeVPt = vlen;
    g.areaPt2 = std::fabs(det);
    if (ulen > 0) g.rotationDeg = std::fmod(degrees(std::atan2(-b, a)) + 360.0, 360.0);
    if (ulen > 0 && vlen > 0) {
        const double dot = a * c + b * d;
        g.skewDeg = degrees(std::atan2(dot, std::fabs(det)));
        if (det != 0) g.mirrored = det < 0;
    }

    if (widthPx <= 0 || heightPx <= 0 || ulen == 0 || vlen == 0) return g;  // Invalid: no resolution

    const double w = widthPx, h = heightPx;
    double s1, s2;
    if (std::fabs(a * c + b * d) <= kOrthogonalTolerance * ulen * vlen) {
        s1 = std::max(ulen / w, vlen / h);
        s2 = std::min(ulen / w, vlen / h);
    } else {
        const double p = a / w, r = b / w, q = c / h, s = d / h;
        s1 = std::hypot((p + s) / 2, (r - q) / 2) + std::hypot((p - s) / 2, (r + q) / 2);
        s2 = std::fabs(det) / (w * h) / s1;
    }
    if (!(s1 > 0) || !std::isfinite(s1) || !std::isfinite(s2)) return g;

    g.ppiU = 72.0 * w / ulen;
    g.ppiV = 72.0 * h / vlen;
    if (!std::isfinite(*g.ppiU) || !std::isfinite(*g.ppiV)) {  // sub-normal edge: treat as Invalid
        g.ppiU.reset();
        g.ppiV.reset();
        return g;
    }
    g.axisRatio = std::max(*g.ppiU, *g.ppiV) / std::min(*g.ppiU, *g.ppiV);
    g.ppiMin = 72.0 / s1;
    const double ratio = s2 / s1;
    if (ratio < kCollapsedRatio) {
        g.cls = PlacementClass::Collapsed;
        return g;  // ppiMax and distortionRatio do not exist
    }
    g.cls = ratio < kNearSingularRatio ? PlacementClass::NearSingular : PlacementClass::Normal;
    g.ppiMax = 72.0 / s2;
    g.distortionRatio = s1 / s2;
    return g;
}

}  // namespace pdffix
