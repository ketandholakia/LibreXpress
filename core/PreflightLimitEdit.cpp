#include "PreflightLimitEdit.h"

#include <cmath>

namespace pdffix {

const char* preflightLimitFieldName(PreflightLimitField f) {
    switch (f) {
        case PreflightLimitField::MaxTacPercent: return "maxTacPercent";
        case PreflightLimitField::MinLineWidthPt: return "minLineWidthPt";
        case PreflightLimitField::MinColorImagePpi: return "minColorImagePpi";
        case PreflightLimitField::MinGrayImagePpi: return "minGrayImagePpi";
        case PreflightLimitField::MinBitmapImagePpi: return "minBitmapImagePpi";
        case PreflightLimitField::MinBleedPt: return "minBleedPt";
        case PreflightLimitField::FlagRgb: return "flagRgb";
    }
    return "?";
}

bool applyLimitEdit(PreflightLimits* limits, PreflightLimitField field, double value) {
    if (!limits || !std::isfinite(value)) return false;
    const float v = static_cast<float>(value);
    switch (field) {
        case PreflightLimitField::MaxTacPercent: limits->maxTacPercent = v; break;
        case PreflightLimitField::MinLineWidthPt: limits->minLineWidthPt = v; break;
        case PreflightLimitField::MinColorImagePpi:
            limits->minColorImagePpi = v;
            limits->minImagePpi = v;  // legacy single limit follows colour (same as the Limits dialog)
            break;
        case PreflightLimitField::MinGrayImagePpi: limits->minGrayImagePpi = v; break;
        case PreflightLimitField::MinBitmapImagePpi: limits->minBitmapImagePpi = v; break;
        case PreflightLimitField::MinBleedPt: limits->minBleedPt = v; break;
        case PreflightLimitField::FlagRgb: limits->flagRgb = value != 0.0; break;
    }
    return true;
}

bool sameLimits(const PreflightLimits& a, const PreflightLimits& b) {
    return a.maxTacPercent == b.maxTacPercent && a.minLineWidthPt == b.minLineWidthPt &&
           a.minImagePpi == b.minImagePpi && a.minColorImagePpi == b.minColorImagePpi &&
           a.minGrayImagePpi == b.minGrayImagePpi && a.minBitmapImagePpi == b.minBitmapImagePpi &&
           a.smallTextHeightPt == b.smallTextHeightPt && a.minPositiveTextPt == b.minPositiveTextPt &&
           a.minReverseTextPt == b.minReverseTextPt && a.minSafeMarginPt == b.minSafeMarginPt &&
           a.flagRgb == b.flagRgb && a.minBleedPt == b.minBleedPt;
}

}  // namespace pdffix
