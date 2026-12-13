#pragma once
#include "InkComponentModel.h"
#include <QWidget>
class QLabel;
class QCheckBox;
class QTreeWidget;
class QShowEvent;
namespace pdffix { class CmykDisplayTransform; }
namespace librexpress::ui {
class SegmentedControl;
class InkComponentInspector : public QWidget {
    Q_OBJECT
public:
    explicit InkComponentInspector(QWidget* parent = nullptr);
    void setInspection(const pdffix::InkSelectionInspection& selection,
                       const pdffix::InkInspectionInventory& inventory,
                       const pdffix::CmykDisplayTransform* display, double profileLimit);
    void clear();
    void setChannel(int index);
    void setShowAll(bool show);
    QString detailsText() const;
    QSize minimumSizeHint() const override { return QSize(180, 200); }
protected:
    void showEvent(QShowEvent* event) override;
private:
    void refresh();
    pdffix::InkSelectionInspection selection_;
    pdffix::InkInspectionInventory inventory_;
    const pdffix::CmykDisplayTransform* display_ = nullptr;
    double profileLimit_ = 0;
    bool valid_ = false;
    SegmentedControl* channel_ = nullptr;
    QCheckBox* all_ = nullptr;
    QLabel *space_ = nullptr, *explanation_ = nullptr, *scope_ = nullptr,
           *sum_ = nullptr, *overprint_ = nullptr, *preview_ = nullptr, *previewSwatch_ = nullptr;
    QTreeWidget* rows_ = nullptr;
};
}
