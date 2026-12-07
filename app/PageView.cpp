#include "PageView.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QResizeEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {
constexpr double kMinScale = 0.02;
constexpr double kMaxScale = 64.0;
}  // namespace

PageView::PageView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAutoFillBackground(false);
    setMinimumSize(320, 240);
}

void PageView::setImage(const QImage& image, bool resetView) {
    image_ = image;
    if (resetView) {
        fitToWindow();
    } else {
        update();
    }
}

void PageView::setDetail(const QImage& image, const QRectF& rect) {
    detail_ = image;
    detailRect_ = rect;
    update();
}

void PageView::clearDetail() {
    if (detail_.isNull()) return;
    detail_ = QImage();
    detailRect_ = QRectF();
    update();
}

QRectF PageView::visibleImageRect() const {
    if (image_.isNull() || scale_ <= 0.0) return QRectF();
    const QRectF visible(-offset_.x() / scale_, -offset_.y() / scale_, width() / scale_, height() / scale_);
    return visible.intersected(QRectF(0, 0, image_.width(), image_.height()));
}

void PageView::resizeEvent(QResizeEvent*) {
    emit viewChanged();
}

void PageView::clear() {
    image_ = QImage();
    detail_ = QImage();
    detailRect_ = QRectF();
    selectionRects_.clear();
    hoverRect_ = QRectF();
    update();
}

void PageView::setSelectionRects(const QList<QRectF>& rects) {
    selectionRects_ = rects;
    update();
}

void PageView::setHoverRect(const QRectF& rect) {
    if (rect == hoverRect_) return;
    hoverRect_ = rect;
    update();
}

void PageView::fitToWindow() {
    if (image_.isNull() || width() <= 0 || height() <= 0) {
        update();
        return;
    }
    const double sx = static_cast<double>(width()) / image_.width();
    const double sy = static_cast<double>(height()) / image_.height();
    scale_ = std::clamp(std::min(sx, sy) * 0.97, kMinScale, kMaxScale);
    offset_ = QPointF((width() - image_.width() * scale_) / 2.0,
                      (height() - image_.height() * scale_) / 2.0);
    emit zoomChanged(scale_);
    emit viewChanged();
    update();
}

void PageView::actualSize() {
    if (image_.isNull()) return;
    setScaleAround(1.0, QPointF(width() / 2.0, height() / 2.0));
}

void PageView::setScaleAround(double newScale, const QPointF& anchor) {
    newScale = std::clamp(newScale, kMinScale, kMaxScale);
    const QPointF imagePoint = (anchor - offset_) / scale_;
    scale_ = newScale;
    offset_ = anchor - imagePoint * scale_;
    emit zoomChanged(scale_);
    emit viewChanged();
    update();
}

QPointF PageView::imagePosAt(const QPointF& widgetPos) const {
    if (image_.isNull()) return QPointF(-1, -1);
    const QPointF p = (widgetPos - offset_) / scale_;
    if (p.x() < 0 || p.y() < 0 || p.x() >= image_.width() || p.y() >= image_.height()) {
        return QPointF(-1, -1);
    }
    return p;
}

void PageView::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor(0x2b, 0x2d, 0x31));
    if (image_.isNull()) {
        painter.setPen(QColor(0x9a, 0x9d, 0xa3));
        painter.drawText(rect(), Qt::AlignCenter, tr("Open a PDF (Ctrl+O) or drop it here"));
        return;
    }

    // Soft drop shadow so a white page is distinguishable from the background.
    const QRectF pageRect(offset_, QSizeF(image_.width() * scale_, image_.height() * scale_));
    painter.fillRect(pageRect.translated(3, 3), QColor(0, 0, 0, 90));

    // Smooth when shrinking, crisp pixels when magnifying (so ink edges stay honest).
    painter.setRenderHint(QPainter::SmoothPixmapTransform, scale_ < 1.0);
    painter.translate(offset_);
    painter.scale(scale_, scale_);
    painter.drawImage(0, 0, image_);
    if (!detail_.isNull() && !detailRect_.isEmpty()) {
        const double detailScale = scale_ * detailRect_.width() / detail_.width();
        painter.setRenderHint(QPainter::SmoothPixmapTransform, detailScale < 1.0);
        painter.drawImage(detailRect_, detail_);
    }

    // Overlays: cosmetic pens stay 1-2 screen pixels wide at any zoom.
    if (!hoverRect_.isNull()) {
        QPen pen(QColor(0xff, 0xd5, 0x4a), 1.0);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(hoverRect_);
    }
    if (!selectionRects_.isEmpty()) {
        QPen pen(QColor(0x1e, 0x90, 0xff), 2.0, Qt::DashLine);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.setBrush(QColor(0x1e, 0x90, 0xff, 40));
        for (const QRectF& r : selectionRects_) painter.drawRect(r);
    }
}

void PageView::wheelEvent(QWheelEvent* event) {
    if (image_.isNull()) return;
    const double steps = event->angleDelta().y() / 120.0;
    if (steps == 0.0) return;
    setScaleAround(scale_ * std::pow(1.2, steps), event->position());
    event->accept();
}

void PageView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        panning_ = true;
        lastMouse_ = event->pos();
        pressPos_ = event->pos();
        setCursor(Qt::ClosedHandCursor);
    }
}

void PageView::mouseMoveEvent(QMouseEvent* event) {
    if (panning_) {
        offset_ += QPointF(event->pos() - lastMouse_);
        lastMouse_ = event->pos();
        update();
        emit viewChanged();
    }
    emit hoverPoint(imagePosAt(event->position()));
}

void PageView::mouseReleaseEvent(QMouseEvent* event) {
    if (panning_ && (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton)) {
        panning_ = false;
        unsetCursor();
        // A press/release that barely moved is a click, not a pan.
        if (event->button() == Qt::LeftButton &&
            (event->pos() - pressPos_).manhattanLength() < 4) {
            emit clickedPoint(imagePosAt(event->position()), event->modifiers());
        }
    }
}

void PageView::leaveEvent(QEvent*) {
    emit hoverPoint(QPointF(-1, -1));
}
