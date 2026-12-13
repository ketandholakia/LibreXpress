#pragma once
#include "ObjectProperties.h"
#include <QFrame>
class QLabel;
class QToolButton;
class QComboBox;

namespace pdffix { class CmykDisplayTransform; }
namespace librexpress::ui {
// Read-only selection summary, hosted in the central layout above PageView.
class ObjectPropertiesBar : public QFrame {
    Q_OBJECT
public:
    explicit ObjectPropertiesBar(QWidget* parent = nullptr);
    void setSummary(const pdffix::ObjectPropertySummary& summary,
                    const pdffix::CmykDisplayTransform* display);
    void clear();
    QString summaryText() const;
    QString detailText() const;
    bool isCompact() const { return compact_; }
protected:
    void resizeEvent(QResizeEvent* event) override;
private:
    void updateTheme();
    void updateLayoutMode();
    QLabel *header_, *geometry_, *fillChip_, *strokeChip_, *fill_, *stroke_, *detail_;
    QToolButton* more_;
    QComboBox* units_;
    pdffix::ObjectPropertySummary summary_;
    const pdffix::CmykDisplayTransform* display_ = nullptr; // borrowed; refreshed by MainWindow
    bool valid_ = false;
    bool compact_ = false;
};
}
