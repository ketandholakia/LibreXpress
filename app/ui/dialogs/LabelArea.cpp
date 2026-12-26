#include "LabelArea.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace librexpress::ui {

bool inspectLabelFile(const std::string& path, int pageIndex, const pdffix::CompositeOptions& composite, LabelFileInfo* out,
                      std::string* error) {
    pdffix::PdfSeparationEngine engine;
    if (!engine.loadDocument(path, error)) return false;
    out->pageCount = engine.pageCount();
    const int page = std::clamp(pageIndex, 0, std::max(0, out->pageCount - 1));
    pdffix::PageGeometry geometry;
    if (engine.pageGeometry(page, &geometry, error) && geometry.available) {
        out->pagePt = QSizeF(geometry.cropWidthPt, geometry.cropHeightPt);
        if (geometry.hasTrim)
            out->trimPt = QRectF(QPointF(geometry.trim[0], geometry.trim[1]), QPointF(geometry.trim[2], geometry.trim[3]));
    }
    pdffix::PageSeparation drawn;
    if (engine.extractPage(page, 240, &drawn, error)) {
        QImage image(drawn.widthPx, drawn.heightPx, QImage::Format_RGBA8888);
        if (!image.isNull() &&
            pdffix::compositeRgba(drawn, pdffix::makePlateStyles(drawn, std::vector<pdffix::PlateState>(drawn.planes.size())),
                                  composite, image.bits(), static_cast<size_t>(image.bytesPerLine())))
            out->thumbnail = image;
    }
    return true;
}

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
