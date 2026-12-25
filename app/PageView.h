#pragma once

#include <QImage>
#include <QList>
#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QColor>
#include <QPainterPath>
#include <QWidget>

namespace librexpress::ui {
class EmptyState;
class HoverInfoCard;
struct HoverCardContent;
}  // namespace librexpress::ui

/**
 * Pan / zoom canvas for the composited page image.
 *
 * Mouse wheel zooms around the cursor; left or middle drag pans. Hover reports
 * the pixel under the cursor in *image* coordinates, which are the same
 * coordinates PdfSeparationEngine::sampleInk() expects.
 */
class PageView : public QWidget {
    Q_OBJECT
public:
    struct OverlayRect {
        QRectF rect;
        QColor color;
        QString label;
        Qt::PenStyle style = Qt::SolidLine;
    };
    struct Outline {
        QPainterPath path;
        QColor color;
    };
    struct ImageHighlight {
        QPolygonF polygon;
        bool approximate = false;
    };
    static constexpr double kMinZoom = 0.01;  // 1%
    static constexpr double kMaxZoom = 64.0;  // 6400%

    explicit PageView(QWidget* parent = nullptr);

    librexpress::ui::EmptyState* emptyState() const { return emptyState_; }

    /** Replaces the image. When `resetView` is true the page is fitted to the window. */
    void setImage(const QImage& image, bool resetView);
    void clear();
    bool hasImage() const { return !image_.isNull(); }
    double zoom() const { return scale_; }

    /** Outlines drawn over the page, in image-pixel coordinates. */
    void setSelectionRects(const QList<QRectF>& rects);
    void setImageHighlights(const QList<ImageHighlight>& highlights);
    void clearImageHighlights();
    void setHoverRect(const QRectF& rect);  // null rect = none
    void setOverlays(const QList<OverlayRect>& overlays);
    void setWireframe(bool enabled, const QList<Outline>& outlines);
    void setCanvasBackground(const QColor& color);
    QColor canvasBackground() const { return canvasBackground_; }

    /** Reveal/zoom helpers in base image-pixel coordinates (preserving 1%-6400% zoom range). */
    void ensureImageRectVisible(const QRectF& imageRect, double marginPx = 24.0);
    void zoomToImageRect(const QRectF& imageRect, double paddingFraction = 0.12);
    /** Takes over zoom and position. Does not emit viewChanged(), so two views can follow each other. */
    void adoptView(const PageView& other);

    /**
     * Sharper pixels for part of the page. `rect` is where the detail image sits, in the same
     * (base image pixel) coordinates as everything else. It is drawn over the base image.
     */
    void setDetail(const QImage& image, const QRectF& rect);
    void clearDetail();
    bool hasDetail() const { return !detail_.isNull(); }

    /**
     * Floating inspector card next to the cursor. The host calls setHoverCardContent() from its
     * hoverPoint handler when an object is under the cursor and clearHoverCard() when none is;
     * the view positions it at the cursor and hides it on leave, press/drag, zoom and page change.
     */
    void setHoverCardContent(const librexpress::ui::HoverCardContent& content);
    void clearHoverCard();
    void setHoverCardEnabled(bool enabled);
    void setHoverCardRequireAltKey(bool require);
    bool hoverCardRequireAltKey() const { return hoverRequireAltKey_; }
    librexpress::ui::HoverInfoCard* hoverCard() const { return hoverCard_; }

    // Read-only views of the overlay state (used by the regression tests).
    const QList<OverlayRect>& overlays() const { return overlays_; }
    const QList<ImageHighlight>& imageHighlights() const { return imageHighlights_; }
    const QList<QRectF>& selectionRects() const { return selectionRects_; }
    bool wireframe() const { return wireframe_; }
    const QList<Outline>& outlines() const { return outlines_; }
    QRectF pageWidgetRect() const;

    /** The part of the base image currently visible in the widget (image pixels, clipped to the image). */
    QRectF visibleImageRect() const;

    /** While on, dragging with the left button marks an area instead of moving the page. Esc ends it. */
    void setMarkingArea(bool on);
    bool markingArea() const { return marking_; }

public slots:
    void fitToWindow();
    void fitToWidth();
    void actualSize();
    void setZoom(double scale);
    void zoomIn();
    void zoomOut();

signals:
    /** Position under the cursor in image pixels (fractional), or (-1, -1) when off the page. */
    void hoverPoint(const QPointF& imagePos);
    /** The view was zoomed, panned or resized (use it to refresh detail after a pause). */
    void viewChanged();
    void zoomChanged(double scale);
    /** Double-click on the empty view (no page shown): the host opens a file dialog. */
    void emptyDoubleClicked();
    /** A click (press and release without dragging) on the page, in image pixels (fractional). */
    void clickedPoint(const QPointF& imagePos, Qt::KeyboardModifiers modifiers);
    /** An area was marked, in image pixels. Marking has ended. */
    void areaMarked(const QRectF& imageRect);
    void markingStopped();

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;

private:
    void setScaleAround(double newScale, const QPointF& anchor);
    /** Image-pixel position under a widget position, or (-1, -1) when outside the image. */
    QPointF imagePosAt(const QPointF& widgetPos) const;

    QImage image_;
    QImage detail_;
    QRectF detailRect_;
    double scale_ = 1.0;
    QPointF offset_;  // widget position of the image's top-left corner
    bool panning_ = false;
    bool marking_ = false;
    bool dragging_ = false;  // the frame of the marked area
    QPointF markFrom_, markTo_;  // image pixels
    QPointF clampedImagePos(const QPointF& widgetPos) const;
    QPoint lastMouse_;
    QPoint pressPos_;
    QList<QRectF> selectionRects_;
    QList<ImageHighlight> imageHighlights_;
    QRectF hoverRect_;
    QList<OverlayRect> overlays_;
    QList<Outline> outlines_;
    bool wireframe_ = false;
    QColor canvasBackground_;
    librexpress::ui::EmptyState* emptyState_ = nullptr;
    librexpress::ui::HoverInfoCard* hoverCard_ = nullptr;
    QPoint lastCursor_;  // last mouse position over the view (widget coordinates)
    bool hoverRequireAltKey_ = false;
    Qt::KeyboardModifiers lastModifiers_ = Qt::NoModifier;
};
