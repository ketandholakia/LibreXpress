// ExportValidation: pure, side-effect-free validation of ExportSettings (no file system, no document access).
// Document-dependent checks (page range against page count, boxes, sizes) live in ExportGeometry / ExportPlanner.
#pragma once

#include <vector>

#include "export/ExportTypes.h"

namespace pdffix::pexport {

/**
 * Returns every problem found (errors and warnings). Never throws. Stable issue codes:
 *   format.on_hold, format.unavailable, source.*, scope.*, dpi.*, tiff.*, ink.*, threshold.*, color.*, dest.*, limits.*
 */
std::vector<ExportIssue> validateSettings(const ExportSettings& s);

/** True if the settings select a 1-bit output. */
inline bool isOneBit(const ExportSettings& s) { return s.bitDepth == TiffBitDepth::Bits1; }

}  // namespace pdffix::pexport
