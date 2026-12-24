#pragma once

#include <QPixmap>
#include <QVector>
#include <QWidget>

#include "ui/widgets/InkRowDelegate.h"

class QContextMenuEvent;
class QTreeWidget;
class QVBoxLayout;
class QLabel;
class QToolButton;

namespace librexpress::ui {

class InkRowDelegate;
class OverlaysSection;

/**
 * Typed presentation row for one ink plate (alias of the delegate's InkRow).
 * `coveragePercent` arrives exactly as reported by the separation engine; this
 * panel presents it verbatim and never recalculates, renormalizes, or
 * interprets it as total area coverage.
 */
using InkRowData = InkRow;

/**
 * Separations panel: ink rows (eye visibility + distinct Solo toggle + exact
 * coverage) with Show all / Hide all actions, an explicit empty state, an
 * embedded OverlaysSection, and full keyboard operation.
 *
 * The host (MainWindow) keeps ownership of engine state (PlateState vector),
 * compositing, and ICC transforms; the panel only presents rows and forwards
 * user intent via signals.
 */
class SeparationsPanel : public QWidget {
    Q_OBJECT
public:
    explicit SeparationsPanel(QWidget* parent = nullptr);

    void setInks(const QVector<InkRowData>& rows);
    QVector<InkRowData> inks() const;

    /**
     * Test/driver and keyboard entry points: mutate the row and emit the same
     * signals a pointer click would, so hosts have exactly one code path.
     */
    void setRowVisible(int row, bool visible);
    void setRowSolo(int row, bool solo);

    void setEmptyStateVisible(bool visible);
    void setActionsEnabled(bool enabled);

    OverlaysSection* overlaysSection() const { return overlaysSection_; }

signals:
    void visibilityToggled(int row, bool visible);
    void soloToggled(int row, bool solo);
    void showAllRequested();
    void hideAllRequested();
    /** From the context menu of a spot ink. */
    void mergeInkRequested(const QString& ink);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void emitRowToggled(QTreeWidget* tree, int column);
    bool handleTreeEvent(QEvent* event);
    void showInkMenu(const QContextMenuEvent& event);

    QTreeWidget* inkTree_ = nullptr;
    InkRowDelegate* delegate_ = nullptr;
    QLabel* emptyLabel_ = nullptr;
    QToolButton* showAllButton_ = nullptr;
    QToolButton* hideAllButton_ = nullptr;
    OverlaysSection* overlaysSection_ = nullptr;
    bool updatingRows_ = false;
};

}  // namespace librexpress::ui
