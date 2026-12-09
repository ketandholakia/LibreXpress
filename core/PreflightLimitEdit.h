// PreflightLimitEdit: apply ONE edited Preflight-panel limit to a profile's limits (Phase 7.1 fix).
//
// Defect this replaces (Phase 7.0 report item 13): the panel's limitsChanged handler rewrote the colour
// AND grayscale image-resolution limits from a single control whenever ANY panel limit changed, which
// silently flattened profiles with independent colour / gray / 1-bit thresholds.
//
// Contract: applyLimitEdit() changes exactly the parameter named by `field` and nothing else, with one
// documented, pre-existing coupling kept for compatibility: the legacy `minImagePpi` (used only when a
// profile has no per-rule table) follows the colour limit, exactly as the full Limits dialog already does.
// No rule semantics change. Qt-free.
#pragma once

#include "Preflight.h"

namespace pdffix {

enum class PreflightLimitField {
    MaxTacPercent,
    MinLineWidthPt,
    MinColorImagePpi,
    MinGrayImagePpi,
    MinBitmapImagePpi,
    MinBleedPt,
    FlagRgb,
};

const char* preflightLimitFieldName(PreflightLimitField f);

/** Sets one field. Booleans use value != 0. Returns false (and changes nothing) for a non-finite value. */
bool applyLimitEdit(PreflightLimits* limits, PreflightLimitField field, double value);

/** True when every field of the two structs is identical (bitwise float equality). */
bool sameLimits(const PreflightLimits& a, const PreflightLimits& b);

}  // namespace pdffix
