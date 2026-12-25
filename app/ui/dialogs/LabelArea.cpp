#include "LabelArea.h"

#include <algorithm>
#include <cmath>

namespace librexpress::ui {

QRectF labelOutlineOf(const pdffix::PageObject& object) {
    QRectF bounds;
    bool first = true;
    for (const auto& line : object.polys) {
        for (const auto& point : line.pts) {
            const QPointF p(point.x, point.y);
            if (first) bounds = QRectF(p, p);
            first = false;
            bounds.setLeft(std::min(bounds.left(), p.x()));
            bounds.setTop(std::min(bounds.top(), p.y()));
            bounds.setRight(std::max(bounds.right(), p.x()));
            bounds.setBottom(std::max(bounds.bottom(), p.y()));
        }
    }
    return first ? QRectF(QPointF(object.x0, object.y0), QPointF(object.x1, object.y1)) : bounds;
}

std::optional<QRectF> suggestedTrimBox(const std::optional<QRectF>& trim, const QSizeF& pagePt) {
    if (!trim || trim->isEmpty()) return std::nullopt;
    const bool sameSize = std::abs(trim->width() - pagePt.width()) < 0.5 &&
                          std::abs(trim->height() - pagePt.height()) < 0.5;
    if (sameSize) return std::nullopt;
    return trim;
}

}  // namespace librexpress::ui
