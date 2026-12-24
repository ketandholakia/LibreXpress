#pragma once

#include "PageView.h"
#include "PdfSeparationEngine.h"

#include <algorithm>

/** Whether the visible part of a page should be drawn again at a higher resolution, and which part. */
struct DetailNeed {
    enum class Kind { Nothing, BaseIsEnough, Render };
    Kind kind = Kind::Nothing;
    QRectF regionPt;   // page points from the crop box's top-left
    double scale = 0;  // pixels per point
};

/** `shownPt` and `shownWidthPx`: the detail raster on screen; an empty rectangle when there is none. */
inline DetailNeed detailNeed(const PageView& view, const pdffix::PageSeparation& base, const QRectF& shownPt,
                             int shownWidthPx) {
    if (base.pageWidthPt <= 0.f) return {};
    const QRectF visible = view.visibleImageRect();
    if (visible.isEmpty()) return {};
    const double k = static_cast<double>(base.widthPx) / base.pageWidthPt;
    const double need = view.zoom() * k * view.devicePixelRatioF();  // screen pixels per point
    // The base raster is already about as sharp as the screen.
    if (need < k * 1.25) return {DetailNeed::Kind::BaseIsEnough, {}, 0};

    // Visible region in points, padded so small pans stay inside the detail.
    QRectF region(visible.x() / k, visible.y() / k, visible.width() / k, visible.height() / k);
    const double padX = region.width() * 0.25, padY = region.height() * 0.25;
    region.adjust(-padX, -padY, padX, padY);
    region = region.intersected(QRectF(0, 0, base.pageWidthPt, base.pageHeightPt));
    if (region.width() < 0.5 || region.height() < 0.5) return {};

    // Keep the raster within a sane size (about 3600 px per side).
    constexpr double kMaxSide = 3600.0;
    const double scale = std::min({need, kMaxSide / region.width(), kMaxSide / region.height()});
    if (scale < k * 1.25) return {};

    // Already have a detail raster that covers the view at a similar resolution?
    if (!shownPt.isEmpty()) {
        const QRectF needed(visible.x() / k, visible.y() / k, visible.width() / k, visible.height() / k);
        if (shownPt.contains(needed) && shownWidthPx / shownPt.width() >= scale * 0.8) return {};
    }
    return {DetailNeed::Kind::Render, region, scale};
}
