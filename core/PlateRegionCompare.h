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

} // namespace pdffix
