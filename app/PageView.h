#pragma once

#include <QImage>
#include <QList>
#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QWidget>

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
    explicit PageView(QWidget* parent = nullptr);

    /** Replaces the image. When `resetView` is true the page is fitted to the window. */
    void setImage(const QImage& image, bool resetView);
    void clear();
    bool hasImage() const { return !image_.isNull(); }
    double zoom() const { return scale_; }

    /** Outlines drawn over the page, in image-pixel coordinates. */
    void setSelectionRects(const QList<QRectF>& rects);
    void setHoverRect(const QRectF& rect);  // null rect = none

public slots:
    void fitToWindow();
    void actualSize();

signals:
    /** Image pixel under the cursor, or (-1, -1) when the cursor is off the page. */
    void hoverPixel(int x, int y);
    void zoomChanged(double scale);
    /** A click (press and release without dragging) on the page, in image pixels. */
    void clickedPixel(int x, int y, Qt::KeyboardModifiers modifiers);

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void setScaleAround(double newScale, const QPointF& anchor);
    QPoint imagePixelAt(const QPointF& widgetPos) const;

    QImage image_;
    double scale_ = 1.0;
    QPointF offset_;  // widget position of the image's top-left corner
    bool panning_ = false;
    QPoint lastMouse_;
    QPoint pressPos_;
    QList<QRectF> selectionRects_;
    QRectF hoverRect_;
};
