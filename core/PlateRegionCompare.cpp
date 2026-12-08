#include "PlateRegionCompare.h"

#include <algorithm>

namespace pdffix {
PlaneComparison comparePlateRegions(const PageSeparation& before, PlatePixelRect source,
                                    const PageSeparation& after, PlatePixelRect target, int level) {
    PlaneComparison invalid;
    if (source.width <= 0 || source.height <= 0 ||
        source.width != target.width || source.height != target.height ||
        source.x < 0 || source.y < 0 || target.x < 0 || target.y < 0 ||
        source.x > before.widthPx - source.width ||
        source.y > before.heightPx - source.height ||
        target.x > after.widthPx - target.width ||
        target.y > after.heightPx - target.height) {
        invalid.note = "The plate comparison rectangles differ or are outside the renders.";
        return invalid;
    }
    PageSeparation a, b;
    a.widthPx = b.widthPx = source.width;
    a.heightPx = b.heightPx = source.height;
    for (size_t i = 0; i < before.planes.size(); ++i) {
        const InkPlane& plane = before.planes[i];
        if (plane.pixels.size() != static_cast<size_t>(before.widthPx) * before.heightPx) {
            invalid.note = "An original plate has invalid pixel data.";
            return invalid;
        }
        InkPlane cropped = plane;
        cropped.pixels.clear();
        cropped.pixels.reserve(static_cast<size_t>(source.width) * source.height);
        for (int y = source.y; y < source.y + source.height; ++y) {
            const auto first = plane.pixels.begin() + static_cast<size_t>(y) * before.widthPx + source.x;
            cropped.pixels.insert(cropped.pixels.end(), first, first + source.width);
        }
        a.planes.push_back(std::move(cropped));
    }
    for (size_t i = 0; i < after.planes.size(); ++i) {
        const InkPlane& plane = after.planes[i];
        if (plane.pixels.size() != static_cast<size_t>(after.widthPx) * after.heightPx) {
            invalid.note = "An output plate has invalid pixel data.";
            return invalid;
        }
        InkPlane cropped = plane;
        cropped.pixels.clear();
        cropped.pixels.reserve(static_cast<size_t>(target.width) * target.height);
        for (int y = target.y; y < target.y + target.height; ++y) {
            const auto first = plane.pixels.begin() + static_cast<size_t>(y) * after.widthPx + target.x;
            cropped.pixels.insert(cropped.pixels.end(), first, first + target.width);
        }
        b.planes.push_back(std::move(cropped));
    }
    return comparePlates(a, b, level);
}

PlaneComparison compareMirroredPlateRegions(const PageSeparation& render, PlatePixelRect source,
                                            PlatePixelRect target, bool flipX, bool flipY,
                                            int level) {
    PlaneComparison invalid;
    if (!flipX && !flipY) return comparePlateRegions(render, source, render, target, level);
    if (source.width <= 0 || source.height <= 0 || source.width != target.width ||
        source.height != target.height || source.x < 0 || source.y < 0 || target.x < 0 ||
        target.y < 0 || source.x > render.widthPx - source.width ||
        source.y > render.heightPx - source.height ||
        target.x > render.widthPx - target.width || target.y > render.heightPx - target.height) {
        invalid.note = "The mirror comparison rectangles differ or are outside the render.";
        return invalid;
    }
    PageSeparation a;
    a.widthPx = source.width;
    a.heightPx = source.height;
    for (const InkPlane& plane : render.planes) {
        if (plane.pixels.size() != static_cast<size_t>(render.widthPx) * render.heightPx) {
            invalid.note = "A render plate has invalid pixel data.";
            return invalid;
        }
        InkPlane flipped = plane;
        flipped.pixels.clear();
        flipped.pixels.reserve(static_cast<size_t>(source.width) * source.height);
        for (int y = 0; y < source.height; ++y) {
            const int sy = flipY ? source.height - 1 - y : y;
            for (int x = 0; x < source.width; ++x) {
                const int sx = flipX ? source.width - 1 - x : x;
                flipped.pixels.push_back(
                    plane.pixels[static_cast<size_t>(source.y + sy) * render.widthPx +
                                 source.x + sx]);
            }
        }
        a.planes.push_back(std::move(flipped));
    }
    PageSeparation b;
    b.widthPx = target.width;
    b.heightPx = target.height;
    for (const InkPlane& plane : render.planes) {
        InkPlane cropped = plane;
        cropped.pixels.clear();
        cropped.pixels.reserve(static_cast<size_t>(target.width) * target.height);
        for (int y = target.y; y < target.y + target.height; ++y) {
            const auto first = plane.pixels.begin() + static_cast<size_t>(y) * render.widthPx + target.x;
            cropped.pixels.insert(cropped.pixels.end(), first, first + target.width);
        }
        b.planes.push_back(std::move(cropped));
    }
    return comparePlates(a, b, level);
}
} // namespace pdffix
