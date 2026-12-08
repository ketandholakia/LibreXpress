#pragma once

#include <QString>
#include <QWidget>

class QComboBox;
class QSlider;
class QToolButton;

namespace librexpress::ui {

/**
 * Compact desktop zoom control synchronized with PageView's authoritative
 * display zoom scale (1%–6400%).
 *
 * Emits user-intent signals only; calling setZoomScale() updates the displayed
 * text and logarithmic slider without emitting zoomRequested() (preventing
 * recursive signal loops). Fit to window and Actual pixels (1:1 raster scale)
 * remain distinct controls.
 */
class ZoomControl : public QWidget {
    Q_OBJECT
public:
    static constexpr double kMinScale = 0.01;  // 1%
    static constexpr double kMaxScale = 64.0;  // 6400%
    static constexpr int kSliderMax = 1000;

    explicit ZoomControl(QWidget* parent = nullptr);

    void setZoomScale(double scale);
    double zoomScale() const { return currentScale_; }

    void setControlsEnabled(bool enabled);
    bool controlsEnabled() const { return enabled_; }

    /**
     * Parses user-entered zoom text (e.g. "50", "125%", " 200.5 % ").
     * Returns false for empty, non-numeric, or <= 0 inputs; clamps positive
     * finite values into [kMinScale, kMaxScale].
     */
    static bool parseZoomPercent(const QString& text, double* outScale);
    static QString formatZoomPercent(double scale);

    /** Logarithmic slider mapping across [1%, 6400%]. */
    static int scaleToSlider(double scale);
    static double sliderToScale(int sliderPos);

    QComboBox* zoomCombo() const { return zoomCombo_; }
    QSlider* zoomSlider() const { return zoomSlider_; }
    QToolButton* zoomOutButton() const { return zoomOutButton_; }
    QToolButton* zoomInButton() const { return zoomInButton_; }
    QToolButton* fitWindowButton() const { return fitWindowButton_; }
    QToolButton* fitWidthButton() const { return fitWidthButton_; }
    QToolButton* actualSizeButton() const { return actualSizeButton_; }

signals:
    void zoomOutRequested();
    void zoomInRequested();
    void zoomRequested(double scale);
    void fitToWindowRequested();
    void fitToWidthRequested();
    void actualSizeRequested();

private:
    void commitEditedText();
    void syncDisplay();

    double currentScale_ = 1.0;
    bool enabled_ = false;
    bool syncing_ = false;

    QToolButton* zoomOutButton_ = nullptr;
    QSlider* zoomSlider_ = nullptr;
    QToolButton* zoomInButton_ = nullptr;
    QComboBox* zoomCombo_ = nullptr;
    QToolButton* fitWindowButton_ = nullptr;
    QToolButton* fitWidthButton_ = nullptr;
    QToolButton* actualSizeButton_ = nullptr;
};

}  // namespace librexpress::ui
