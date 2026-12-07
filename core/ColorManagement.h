#pragma once

#include <cstdint>

#include "PdfSeparationEngine.h"

namespace pdffix {

/** True when the build linked a real liblcms2. */
bool isLcmsLinked();

/**
 * Converts a CIE Lab alternate color to sRGB.
 *
 * `/Separation` and `/DeviceN` color spaces carry an *alternate* tint transform
 * expressed in Lab (or another device space). MuPDF reports that transform as
 * Lab via `fz_separation_equivalent`; lcms2 performs the Lab -> sRGB step with a
 * real colorimetric transform instead of the naive matrix approximation.
 *
 * When lcms2 is not linked, or the pipeline fails to initialise, this falls back
 * to the analytic D50 Lab -> sRGB formula. Both paths return gamma-encoded sRGB
 * components in 0..1.
 */
RgbF labToSrgb(const LabF& lab);

/** Analytic fallback, exposed for testing. */
RgbF labToSrgbAnalytic(const LabF& lab);

}  // namespace pdffix
