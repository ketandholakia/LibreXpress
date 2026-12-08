#pragma once

#include <QColor>
#include <QPixmap>
#include <QStyledItemDelegate>
#include <QString>

class QPainter;

namespace pdffix {
struct InkPlane;
}

namespace librexpress::ui {

/**
 * Presentation row for one ink plate. `coveragePercent` is rendered exactly as
 * provided by the engine; the delegate never recalculates or normalizes it.
 * `swatch` uses the profile-derived color produced by the caller.
 */
struct InkRow {
    QString name;
    QString coveragePercent;   // exact engine value, e.g. "6.4"
    bool isSpot = false;
    bool visible = true;
    bool solo = false;
    QPixmap swatch;
};

Q_DECLARE_METATYPE(InkRow)

/**
 * Custom QTreeWidget delegate painting swatch + name (+ "Spot" badge), an
 * eye/eye-off visibility button, a distinct Solo button, and a compact coverage
 * bar with the exact percentage text. All interactive controls are keyboard
 * reachable (arrow keys + Space toggles visibility, S toggles solo) and exposed
 * via accessibility metadata on the item.
 */
class InkRowDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    enum Column {
        kColInk = 0,
        kColSolo = 1,
        kColCoverage = 2,
    };

    // Item data roles driving the custom painting.
    static constexpr int kRowDataRole = Qt::UserRole + 10;  // qvariant_cast<InkRow>

    explicit InkRowDelegate(QObject* parent = nullptr);

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option,
                   const QModelIndex& index) const override;

    /** Hit-tests a row's eye button; returns viewport-relative rect or null rect. */
    static QRect eyeButtonRect(const QStyleOptionViewItem& option, const QModelIndex& index);
    /** Hit-tests a row's Solo button. */
    static QRect soloButtonRect(const QStyleOptionViewItem& option, const QModelIndex& index);
};

}  // namespace librexpress::ui
