#pragma once

#include "ObjectProperties.h"
#include "InkComponentModel.h"

#include <QString>
#include <QWidget>

class QComboBox;
class QLabel;
class QScrollArea;
class QToolButton;
class QAction;
class QVBoxLayout;

namespace pdffix {
class CmykDisplayTransform;
}

namespace librexpress::ui {

class CollapsibleSection;
class InkComponentInspector;

/**
 * Read-only Properties dock panel for the current object selection.
 *
 * The panel never owns PDF documents, selection indexes or scanner data. The
 * host supplies an already-validated ObjectPropertySummary; stale/mismatched
 * contexts are rejected by `pdffix::summarizeObjectProperties` before this
 * widget is touched. Selection changes never show, hide, raise, resize or
 * activate the dock: the dock is presentation the user controls.
 *
 * OE-1A is read-only. `inkInspectorSlot()` is the reserved extension point for
 * the future OE-2 Ink Component Inspector; it is empty and hidden in OE-1A.
 */
class ObjectPropertiesPanel : public QWidget {
    Q_OBJECT
public:
    explicit ObjectPropertiesPanel(QWidget* parent = nullptr);

    /**
     * Stable content-driven hints: selection data must never resize the dock,
     * because a dock width change would resize the PDF canvas. The real width is
     * controlled by the user/dock layout; the panel content scrolls instead.
     */
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    void setSummary(const pdffix::ObjectPropertySummary& summary,
                    const pdffix::CmykDisplayTransform* display);
    void setInkInspection(const pdffix::InkSelectionInspection& inspection,
                          const pdffix::InkInspectionInventory& inventory,
                          const pdffix::CmykDisplayTransform* display, double profileLimit);
    InkComponentInspector* inkInspector() const { return inkInspector_; }
    void setReplacementAction(QAction* action);
    /** Shows the compact empty state; never hides or resizes the panel/dock. */
    void clear();

    bool hasSelection() const { return valid_; }
    QString summaryText() const;
    QString detailsText() const;
    QString emptyText() const;
    int unitIndex() const;
    void setUnitIndex(int index);

    /** Reserved OE-2 host inside the scrolling content; empty in OE-1A. */
    QWidget* inkInspectorSlot() const;

signals:
    void clearSelectionRequested();

private:
    void buildUi();
    QLabel* addRow(QVBoxLayout* layout, const QString& label, const QString& valueName);
    void refresh();
    void updateTheme();

    pdffix::ObjectPropertySummary summary_;
    const pdffix::CmykDisplayTransform* display_ = nullptr;  // borrowed; host refreshes it
    bool valid_ = false;

    QLabel* summaryLabel_ = nullptr;
    QLabel* emptyLabel_ = nullptr;
    QToolButton* clearButton_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QComboBox* units_ = nullptr;

    CollapsibleSection* geometrySection_ = nullptr;
    CollapsibleSection* fillSection_ = nullptr;
    CollapsibleSection* strokeSection_ = nullptr;
    CollapsibleSection* overprintSection_ = nullptr;
    CollapsibleSection* appearanceSection_ = nullptr;
    CollapsibleSection* imageSection_ = nullptr;

    QLabel* xValue_ = nullptr;
    QLabel* yValue_ = nullptr;
    QLabel* widthValue_ = nullptr;
    QLabel* heightValue_ = nullptr;
    QLabel* boundsValue_ = nullptr;

    QLabel* fillStatus_ = nullptr;
    QLabel* fillSpace_ = nullptr;
    QLabel* fillComponents_ = nullptr;
    QLabel* fillSwatch_ = nullptr;

    QLabel* strokeStatus_ = nullptr;
    QLabel* strokeSpace_ = nullptr;
    QLabel* strokeComponents_ = nullptr;
    QLabel* strokeWidth_ = nullptr;
    QLabel* strokeSwatch_ = nullptr;

    QLabel* fillOverprint_ = nullptr;
    QLabel* strokeOverprint_ = nullptr;
    QLabel* sharedOpm_ = nullptr;

    QLabel* opacity_ = nullptr;
    QLabel* blendMode_ = nullptr;

    QLabel* imagePixels_ = nullptr;
    QLabel* imagePpiX_ = nullptr;
    QLabel* imagePpiY_ = nullptr;
    QLabel* imageSpace_ = nullptr;
    QLabel* imageBits_ = nullptr;

    CollapsibleSection* inkInspectorSlot_ = nullptr;
    InkComponentInspector* inkInspector_ = nullptr;
};

}  // namespace librexpress::ui
