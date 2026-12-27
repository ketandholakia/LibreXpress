#pragma once

#include <QColor>
#include <QPoint>
#include <QString>
#include <QVector>
#include <QWidget>

class QLabel;
class QPlainTextEdit;
class QToolButton;
class QTreeWidget;

namespace librexpress::ui {

class SectionHeader;

/** Typed presentation row for one entry in "Colors on page". */
struct ColorTableRow {
    QString description;
    int fillCount = 0;
    int strokeCount = 0;
    QColor swatch;  // exact object color (never recolored by theme tokens)
};

/**
 * Objects inspection panel: Under cursor, Current selection, and Colors on page.
 *
 * Host (MainWindow) retains ownership of PageObjects, selection indices, color
 * replacement rules, and context menu actions. `setHoverText()` is cheap and
 * deduplicated so high-frequency mouse movement never rebuilds child widgets.
 */
class ObjectsPanel : public QWidget {
    Q_OBJECT
public:
    QToolButton* sameFillButton() const { return sameFillButton_; }
    QToolButton* sameStrokeButton() const { return sameStrokeButton_; }
    QToolButton* clearSelectionButton() const { return clearSelectionButton_; }
    explicit ObjectsPanel(QWidget* parent = nullptr);

    void setHasDocument(bool hasDoc);
    void setHoverText(const QString& text);
    QString hoverText() const;

    void setSelectionSummary(int selectedCount, const QString& detailsText);
    QString selectionDetails() const;

    void setColors(const QVector<ColorTableRow>& rows);
    int colorCount() const;

    /** Clears stale hover, selection, and color rows when changing page or closing a document. */
    void clear();

signals:
    void colorActivated(int colorIndex);
    void colorContextMenuRequested(int colorIndex, const QPoint& globalPos);
    void selectSameFillRequested();
    void selectSameStrokeRequested();
    void clearSelectionRequested();

private:
    void updateSelectionButtons(int selectedCount);
    void updateEmptyColorsState();

    bool hasDocument_ = false;
    QString lastHoverText_;
    QLabel* hoverInfo_ = nullptr;
    SectionHeader* selectionHeader_ = nullptr;
    QToolButton* sameFillButton_ = nullptr;
    QToolButton* sameStrokeButton_ = nullptr;
    QToolButton* clearSelectionButton_ = nullptr;
    QPlainTextEdit* selectionInfo_ = nullptr;
    SectionHeader* colorsHeader_ = nullptr;
    QTreeWidget* colorsTree_ = nullptr;
    QLabel* emptyColorsLabel_ = nullptr;
};

}  // namespace librexpress::ui
