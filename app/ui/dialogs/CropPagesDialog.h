#pragma once

#include "PageGeometry.h"

#include <QDialog>
#include <QImage>
#include <QSizeF>

#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QRadioButton;
class QSpinBox;

namespace librexpress::ui {

/**
 * Preview widget for CropPagesDialog: renders the first selected page with
 * the proposed CropBox rectangle overlaid and cropped-out margins shaded.
 */
class CropPagesPreview : public QWidget {
    Q_OBJECT
public:
    explicit CropPagesPreview(QWidget* parent = nullptr);

    void setPage(const QImage& image, const QSizeF& pageSizePt);
    void setMarginsPt(double leftPt, double topPt, double rightPt, double bottomPt, bool valid);

    QSize sizeHint() const override { return {320, 300}; }
    QSize minimumSizeHint() const override { return {200, 180}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QImage page_;
    QSizeF pageSizePt_;
    double leftPt_ = 0.0;
    double topPt_ = 0.0;
    double rightPt_ = 0.0;
    double bottomPt_ = 0.0;
    bool valid_ = true;
};

/**
 * Acrobat DC-style "Crop Pages" dialog (Stage 1: CropBox margins + page range).
 * See docs/prepress/CROP_PAGES_SPEC.md.
 */
class CropPagesDialog : public QDialog {
    Q_OBJECT
public:
    enum class Unit {
        Millimetres = 0,
        Inches = 1
    };

    enum class EvenOdd {
        EvenAndOdd = 0,
        EvenOnly = 1,
        OddOnly = 2
    };

    struct MarginsPt {
        double top = 0.0;
        double bottom = 0.0;
        double left = 0.0;
        double right = 0.0;
    };

    struct Result {
        MarginsPt marginsPt;
        std::vector<int> targetPages;  // 0-based page indices
        bool updateThisFile = true;
    };

    using PagePreviewProvider = std::function<QImage(int pageIndex)>;

    CropPagesDialog(int pageCount,
                    int initialPageIndex,
                    const std::vector<pdffix::PageGeometry>& pageGeometries,
                    PagePreviewProvider previewProvider = {},
                    bool allowInPlace = true,
                    QWidget* parent = nullptr);

    /** Returns the validated crop request parameters. */
    Result result() const;

    /** Selected unit (default: Millimetres). */
    Unit unit() const;

    /** Current margins converted to points. */
    MarginsPt marginsPt() const;

    /** 0-based page indices matching the current range and even/odd selection. */
    std::vector<int> selectedPageIndices() const;

    /** First 0-based page index matching the selection, or -1 if empty. */
    int firstSelectedPageIndex() const;

    /** True when the current margins and range pass all Stage 1 validation rules. */
    bool isValid() const { return valid_; }

    /** Current validation error message, empty when valid. */
    QString validationMessage() const;

private:
    static double ptToUnit(double pt, Unit u);
    static double unitToPt(double val, Unit u);
    static QString unitSuffix(Unit u);

    void onUnitChanged(int index);
    void onMarginChanged(int changedIndex, double newValue);
    void onConstrainToggled(bool checked);
    void onSetToZero();
    void onRevertToSelection();
    void onRangeChanged();
    void refreshPreview();
    void revalidate();

    int pageCount_ = 0;
    std::vector<pdffix::PageGeometry> geometries_;
    PagePreviewProvider previewProvider_;
    Unit currentUnit_ = Unit::Millimetres;
    MarginsPt initialMarginsPt_;
    int lastPreviewPage_ = -1;
    bool updatingMargins_ = false;
    bool valid_ = true;
    // Margins as shown in the spin boxes after the last update; used to scale the others under Constrain Proportions.
    double marginSnapshot_[4] = {0.0, 0.0, 0.0, 0.0};

    QComboBox* unitCombo_ = nullptr;
    QComboBox* applyToBoxCombo_ = nullptr;
    QDoubleSpinBox* topSpin_ = nullptr;
    QDoubleSpinBox* bottomSpin_ = nullptr;
    QDoubleSpinBox* leftSpin_ = nullptr;
    QDoubleSpinBox* rightSpin_ = nullptr;
    QCheckBox* constrainCheck_ = nullptr;
    QPushButton* zeroButton_ = nullptr;
    QPushButton* revertButton_ = nullptr;

    CropPagesPreview* preview_ = nullptr;
    QLabel* sizeLabel_ = nullptr;
    QLabel* errorLabel_ = nullptr;

    QRadioButton* allPagesRadio_ = nullptr;
    QRadioButton* rangePagesRadio_ = nullptr;
    QSpinBox* fromSpin_ = nullptr;
    QSpinBox* toSpin_ = nullptr;
    QComboBox* evenOddCombo_ = nullptr;

    QRadioButton* updateThisFileRadio_ = nullptr;
    QRadioButton* saveNewFileRadio_ = nullptr;
    QPushButton* okButton_ = nullptr;
    QPushButton* cancelButton_ = nullptr;
};

}  // namespace librexpress::ui
