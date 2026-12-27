#pragma once

#include <QWidget>

class QCheckBox;
class QPushButton;
class QVBoxLayout;

namespace librexpress::ui {

/**
 * Page overlay toggles with full names, small color keys taken from the
 * OverlayColors constants, and the existing Edit page boxes action. Emits
 * overlayToggled() whenever any toggle changes; MainWindow keeps full
 * ownership of overlay geometry and rendering semantics.
 */
class OverlaysSection : public QWidget {
    Q_OBJECT
public:
    explicit OverlaysSection(QWidget* parent = nullptr);

    bool isBoxChecked(int index) const;              // 0..4: Media, Crop, Bleed, Trim, Art
    void setBoxChecked(int index, bool checked);
    bool isSafeMarginChecked() const;
    void setSafeMarginChecked(bool checked);
    bool isDielineChecked() const;
    void setDielineChecked(bool checked);
    bool isWireframeChecked() const;
    void setWireframeChecked(bool checked);

signals:
    void overlayToggled();
    void editPageBoxesRequested();
    void cropPagesRequested();

private:
    QCheckBox* boxChecks_[5] = {};
    QCheckBox* safeCheck_ = nullptr;
    QCheckBox* dielineCheck_ = nullptr;
    QCheckBox* wireframeCheck_ = nullptr;
    QPushButton* editBoxesButton_ = nullptr;
    QPushButton* cropPagesButton_ = nullptr;
};

}  // namespace librexpress::ui
