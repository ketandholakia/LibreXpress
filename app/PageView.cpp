#include "PageView.h"

#include "ui/theme/DesignTokens.h"
#include "ui/theme/OverlayColors.h"
#include "ui/widgets/EmptyState.h"
#include "ui/widgets/HoverInfoCard.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QResizeEvent>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {
constexpr double kMinScale = PageView::kMinZoom;
constexpr double kMaxScale = PageView::kMaxZoom;
constexpr double kZoomStepFactor = 1.25;
}  // namespace

PageView::PageView(QWidget* parent)
    : QWidget(parent), canvasBackground_(librexpress::ui::kCanvasNeutralGray) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAutoFillBackground(false);
    setMinimumSize(320, 240);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    emptyState_ = new librexpress::ui::EmptyState(this);
    layout->addWidget(emptyState_);
    connect(emptyState_, &librexpress::ui::EmptyState::doubleClicked, this, [this]() {
        if (image_.isNull()) emit emptyDoubleClicked();
    });
    hoverCard_ = new librexpress::ui::HoverInfoCard(this);  // above the empty state; hidden until used
}

void PageView::setHoverCardContent(const librexpress::ui::HoverCardContent& content) {
    // A drag-pan in progress never shows it; when Alt-only mode is active, require Alt held.
    if (panning_ || (hoverRequireAltKey_ && !lastModifiers_.testFlag(Qt::AltModifier))) {
        hoverCard_->dismiss();
        return;
    }
    hoverCard_->showFor(content, lastCursor_);
}

void PageView::clearHoverCard() { hoverCard_->dismiss(); }

void PageView::setHoverCardEnabled(bool enabled) { hoverCard_->setCardEnabled(enabled); }

void PageView::setHoverCardRequireAltKey(bool require) {
    hoverRequireAltKey_ = require;
    if (hoverRequireAltKey_ && !lastModifiers_.testFlag(Qt::AltModifier)) {
        hoverCard_->dismiss();
    }
}

void PageView::setImage(const QImage& image, bool resetView) {
    image_ = image;
    hoverCard_->dismiss();
    if (emptyState_) emptyState_->setVisible(image_.isNull());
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
    hoverCard_->dismiss();
    image_ = QImage();
    detail_ = QImage();
    detailRect_ = QRectF();
    selectionRects_.clear();
    imageHighlights_.clear();
    hoverRect_ = QRectF();
    overlays_.clear();
    outlines_.clear();
    if (emptyState_) emptyState_->setVisible(true);
    update();
}

void PageView::setOverlays(const QList<OverlayRect>& overlays) {
    overlays_ = overlays;
    update();
}

void PageView::setWireframe(bool enabled, const QList<Outline>& outlines) {
    wireframe_ = enabled;
    outlines_ = outlines;
    update();
}

void PageView::setCanvasBackground(const QColor& color) {
    if (!color.isValid() || color == canvasBackground_) return;
    canvasBackground_ = color;
    update();
}

QRectF PageView::pageWidgetRect() const {
    if (image_.isNull()) return QRectF();
    return QRectF(offset_, QSizeF(image_.width() * scale_, image_.height() * scale_));
}

void PageView::setSelectionRects(const QList<QRectF>& rects) {
    selectionRects_ = rects;
    update();
}

void PageView::setImageHighlights(const QList<ImageHighlight>& highlights) {
    imageHighlights_ = highlights;
    update();
}

void PageView::clearImageHighlights() {
    if (imageHighlights_.isEmpty()) return;
    imageHighlights_.clear();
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
    QRectF bounds(0, 0, image_.width(), image_.height());
    for (const OverlayRect& overlay : overlays_) bounds = bounds.united(overlay.rect);
    const double sx = static_cast<double>(width()) / bounds.width();
    const double sy = static_cast<double>(height()) / bounds.height();
    scale_ = std::clamp(std::min(sx, sy) * 0.97, kMinScale, kMaxScale);
    offset_ = QPointF((width() - bounds.width() * scale_) / 2.0 - bounds.left() * scale_,
                      (height() - bounds.height() * scale_) / 2.0 - bounds.top() * scale_);
    emit zoomChanged(scale_);
    emit viewChanged();
    update();
}

void PageView::fitToWidth() {
    if (image_.isNull() || width() <= 0 || height() <= 0) {
        update();
        return;
    }
    QRectF bounds(0, 0, image_.width(), image_.height());
    for (const OverlayRect& overlay : overlays_) bounds = bounds.united(overlay.rect);
    if (bounds.width() <= 0.0) return;
    const double sx = static_cast<double>(width()) / bounds.width();
    scale_ = std::clamp(sx * 0.97, kMinScale, kMaxScale);
    const double scaledH = bounds.height() * scale_;
    const double topY =
        scaledH <= height() ? (height() - scaledH) / 2.0 : 12.0;
    offset_ = QPointF((width() - bounds.width() * scale_) / 2.0 - bounds.left() * scale_,
                      topY - bounds.top() * scale_);
    emit zoomChanged(scale_);
    emit viewChanged();
    update();
}

void PageView::actualSize() {
    if (image_.isNull()) return;
    setScaleAround(1.0, QPointF(width() / 2.0, height() / 2.0));
}

void PageView::setZoom(double scale) {
    if (image_.isNull() || !std::isfinite(scale)) return;
    const double clamped = std::clamp(scale, kMinScale, kMaxScale);
    if (std::fabs(clamped - scale_) < 1e-6) return;
    setScaleAround(clamped, QPointF(width() / 2.0, height() / 2.0));
}

void PageView::zoomIn() {
    if (image_.isNull()) return;
    setScaleAround(scale_ * kZoomStepFactor, QPointF(width() / 2.0, height() / 2.0));
}

void PageView::zoomOut() {
    if (image_.isNull()) return;
    setScaleAround(scale_ / kZoomStepFactor, QPointF(width() / 2.0, height() / 2.0));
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

void PageView::ensureImageRectVisible(const QRectF& imageRect, double marginPx) {
    if (image_.isNull() || !imageRect.isValid() || scale_ <= 0.0 || width() <= 0 || height() <= 0) return;
    const QRectF widgetTarget(offset_ + imageRect.topLeft() * scale_, imageRect.size() * scale_);
    const QRectF safeViewport = QRectF(rect()).adjusted(marginPx, marginPx, -marginPx, -marginPx);
    if (safeViewport.isValid() && safeViewport.contains(widgetTarget)) {
        return;  // Already comfortably visible; avoid navigation jitter.
    }

    QPointF delta(0.0, 0.0);
    if (widgetTarget.width() <= safeViewport.width()) {
        if (widgetTarget.left() < safeViewport.left()) {
            delta.setX(safeViewport.left() - widgetTarget.left());
        } else if (widgetTarget.right() > safeViewport.right()) {
            delta.setX(safeViewport.right() - widgetTarget.right());
        }
    } else {
        delta.setX(width() / 2.0 - widgetTarget.center().x());
    }
    if (widgetTarget.height() <= safeViewport.height()) {
        if (widgetTarget.top() < safeViewport.top()) {
            delta.setY(safeViewport.top() - widgetTarget.top());
        } else if (widgetTarget.bottom() > safeViewport.bottom()) {
            delta.setY(safeViewport.bottom() - widgetTarget.bottom());
        }
    } else {
        delta.setY(height() / 2.0 - widgetTarget.center().y());
    }

    if (std::fabs(delta.x()) < 0.5 && std::fabs(delta.y()) < 0.5) return;
    offset_ += delta;
    emit viewChanged();
    update();
}

void PageView::zoomToImageRect(const QRectF& imageRect, double paddingFraction) {
    if (image_.isNull() || !imageRect.isValid() || width() <= 0 || height() <= 0) return;
    const double w = std::max(1.0, imageRect.width());
    const double h = std::max(1.0, imageRect.height());
    const double usable = std::clamp(1.0 - 2.0 * paddingFraction, 0.2, 0.98);
    const double sx = (static_cast<double>(width()) * usable) / w;
    const double sy = (static_cast<double>(height()) * usable) / h;
    scale_ = std::clamp(std::min(sx, sy), kMinScale, kMaxScale);
    const QPointF center = imageRect.center();
    offset_ = QPointF(width() / 2.0 - center.x() * scale_, height() / 2.0 - center.y() * scale_);
    emit zoomChanged(scale_);
    emit viewChanged();
    update();
}

void PageView::adoptView(const PageView& other) {
    if (scale_ == other.scale_ && offset_ == other.offset_) return;
    const bool zoomed = scale_ != other.scale_;
    scale_ = other.scale_;
    offset_ = other.offset_;
    if (zoomed) emit zoomChanged(scale_);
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
    painter.fillRect(rect(), canvasBackground_);
    if (image_.isNull()) {
        return;  // EmptyState child widget renders the workspace prompt over canvasBackground_.
    }

    // Soft drop shadow so a white page is distinguishable from the background.
    const QRectF pageRect(offset_, QSizeF(image_.width() * scale_, image_.height() * scale_));
    painter.fillRect(pageRect.translated(3, 3), librexpress::ui::overlay_colors::kPageShadow);

    // Smooth when shrinking, crisp pixels when magnifying (so ink edges stay honest).
    painter.setRenderHint(QPainter::SmoothPixmapTransform, scale_ < 1.0);
    painter.translate(offset_);
    painter.scale(scale_, scale_);
    if (wireframe_) painter.fillRect(QRectF(0, 0, image_.width(), image_.height()), Qt::white);
    else painter.drawImage(0, 0, image_);
    if (!wireframe_ && !detail_.isNull() && !detailRect_.isEmpty()) {
        const double detailScale = scale_ * detailRect_.width() / detail_.width();
        painter.setRenderHint(QPainter::SmoothPixmapTransform, detailScale < 1.0);
        painter.drawImage(detailRect_, detail_);
    }
    if (wireframe_) {
        painter.setBrush(Qt::NoBrush);
        for (const Outline& outline : outlines_) {
            QPen pen(outline.color, 1.0);
            pen.setCosmetic(true);
            painter.setPen(pen);
            painter.drawPath(outline.path);
        }
    }
    painter.setBrush(Qt::NoBrush);
    for (const OverlayRect& overlay : overlays_) {
        QPen pen(overlay.color, 1.5, overlay.style);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.drawRect(overlay.rect);
        if (!overlay.label.isEmpty()) {
            QFont font = painter.font();
            font.setPixelSize(12);
            painter.save();
            painter.resetTransform();
            painter.setFont(font);
            painter.setPen(overlay.color);
            const QPointF screen = offset_ + overlay.rect.topLeft() * scale_;
            painter.drawText(screen + QPointF(4, 13), overlay.label);
            painter.restore();
        }
    }

    if (dragging_) {
        QPen pen(librexpress::ui::overlay_colors::kBarcode, 1.5, Qt::DashLine);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.drawRect(QRectF(markFrom_, markTo_).normalized());
    }

    // Overlays: cosmetic pens stay 1-2 screen pixels wide at any zoom.
    if (!hoverRect_.isNull()) {
        QPen pen(librexpress::ui::overlay_colors::kHoverOutline, 1.0);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(hoverRect_);
    }
    if (!selectionRects_.isEmpty()) {
        QPen pen(librexpress::ui::overlay_colors::kSelectionOutline, 2.0, Qt::DashLine);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.setBrush(librexpress::ui::overlay_colors::kSelectionFill);
        for (const QRectF& r : selectionRects_) painter.drawRect(r);
    }
    if (!imageHighlights_.isEmpty()) {
        for (const ImageHighlight& hl : imageHighlights_) {
            if (hl.polygon.isEmpty()) continue;
            QPen pen(librexpress::ui::overlay_colors::kImageHighlightOutline, 2.25,
                     hl.approximate ? Qt::DashLine : Qt::SolidLine);
            pen.setCosmetic(true);
            painter.setPen(pen);
            painter.setBrush(librexpress::ui::overlay_colors::kImageHighlightFill);
            painter.drawPolygon(hl.polygon);
        }
    }
}

void PageView::wheelEvent(QWheelEvent* event) {
    if (image_.isNull()) return;
    const double steps = event->angleDelta().y() / 120.0;
    if (steps == 0.0) return;
    hoverCard_->dismiss();  // zooming moves the page under a resting cursor
    setScaleAround(scale_ * std::pow(1.2, steps), event->position());
    event->accept();
}

void PageView::setMarkingArea(bool on) {
    if (on && image_.isNull()) on = false;
    if (on == marking_) return;
    marking_ = on;
    dragging_ = false;
    if (on) {
        hoverCard_->dismiss();
        setCursor(Qt::CrossCursor);
        setFocus();  // for Esc
    } else {
        unsetCursor();
        emit markingStopped();
    }
    update();
}

QPointF PageView::clampedImagePos(const QPointF& widgetPos) const {
    const QPointF pos = (widgetPos - offset_) / scale_;
    return {std::clamp(pos.x(), 0.0, double(image_.width())), std::clamp(pos.y(), 0.0, double(image_.height()))};
}

bool PageView::event(QEvent* event) {
    if (marking_ && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        if (event->type() == QEvent::KeyPress) setMarkingArea(false);
        event->accept();  // Esc is also the shortcut for "Clear selection"
        return true;
    }
    return QWidget::event(event);
}

void PageView::mousePressEvent(QMouseEvent* event) {
    if (marking_ && event->button() == Qt::LeftButton) {
        dragging_ = true;
        pressPos_ = event->pos();
        markFrom_ = markTo_ = clampedImagePos(event->position());
        return;
    }
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        panning_ = true;
        hoverCard_->dismiss();
        lastMouse_ = event->pos();
        pressPos_ = event->pos();
        setCursor(Qt::ClosedHandCursor);
    }
}

void PageView::mouseDoubleClickEvent(QMouseEvent* event) {
    if (image_.isNull() && event->button() == Qt::LeftButton) {
        emit emptyDoubleClicked();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void PageView::mouseMoveEvent(QMouseEvent* event) {
    lastCursor_ = event->position().toPoint();
    lastModifiers_ = event->modifiers();
    if (dragging_) {
        markTo_ = clampedImagePos(event->position());
        update();
    }
    if (panning_) {
        hoverCard_->dismiss();
        offset_ += QPointF(event->pos() - lastMouse_);
        lastMouse_ = event->pos();
        update();
        emit viewChanged();
    }
    emit hoverPoint(imagePosAt(event->position()));
}

void PageView::mouseReleaseEvent(QMouseEvent* event) {
    if (dragging_ && event->button() == Qt::LeftButton) {
        dragging_ = false;
        const QPoint moved = event->pos() - pressPos_;
        const QRectF area = QRectF(markFrom_, clampedImagePos(event->position())).normalized();
        update();
        // Too small to be meant: wait for the next try.
        if (std::min(std::abs(moved.x()), std::abs(moved.y())) < 4 || area.isEmpty()) return;
        setMarkingArea(false);
        emit areaMarked(area);
        return;
    }
    if (panning_ && (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton)) {
        panning_ = false;
        if (marking_) setCursor(Qt::CrossCursor);
        else unsetCursor();
        // A press/release that barely moved is a click, not a pan.
        if (event->button() == Qt::LeftButton &&
            (event->pos() - pressPos_).manhattanLength() < 4) {
            emit clickedPoint(imagePosAt(event->position()), event->modifiers());
        }
    }
}

void PageView::leaveEvent(QEvent*) {
    hoverCard_->dismiss();
    emit hoverPoint(QPointF(-1, -1));
}

void PageView::keyPressEvent(QKeyEvent* event) {
    lastModifiers_ = event->modifiers();
    QWidget::keyPressEvent(event);
}

void PageView::keyReleaseEvent(QKeyEvent* event) {
    lastModifiers_ = event->modifiers();
    if (hoverRequireAltKey_ && !lastModifiers_.testFlag(Qt::AltModifier)) {
        hoverCard_->dismiss();
    }
    QWidget::keyReleaseEvent(event);
}
