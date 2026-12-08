#pragma once
#include "TextOutline.h"

namespace pdffix {

struct PlatePixelRect {
    int x = 0, y = 0, width = 0, height = 0;
};

/** Compare equally sized rectangular pixel regions of two page renders.
 * Pixel coordinates are relative to each render's own CropBox. The result
 * uses comparePlates' existing tolerance, without modifying that function.
 */
PlaneComparison comparePlateRegions(const PageSeparation& before, PlatePixelRect source,
                                    const PageSeparation& after, PlatePixelRect target, int level);

/** Compare a region of one render against a mirrored region of the SAME render:
 * the `source` pixels are flipped horizontally (flipX) and/or vertically (flipY)
 * and then compared to `target`, both rect sizes must match. This is the
 * automatic-bleed mirror test: a bleed strip must equal the flipped artwork
 * just inside the adjacent trim edge.
 */
PlaneComparison compareMirroredPlateRegions(const PageSeparation& render, PlatePixelRect source,
                                            PlatePixelRect target, bool flipX, bool flipY,
                                            int level);

} // namespace pdffix
