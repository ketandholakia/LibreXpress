#include "ui/panels/SeparationsPanel.h"

#include "ui/icons/IconProvider.h"
#include "ui/panels/OverlaysSection.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/InkRowDelegate.h"
#include "ui/widgets/SectionHeader.h"

#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QStyleOptionViewItem>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace librexpress::ui {

namespace {

QVariant rowVariant(const InkRowData& row) {
    return QVariant::fromValue(row);
}

InkRowData rowFromItem(QTreeWidgetItem* item) {
    const QVariant v = item->data(0, InkRowDelegate::kRowDataRole);
    return v.canConvert<InkRowData>() ? v.value<InkRowData>() : InkRowData{};
}

void updateItemAccessibility(QTreeWidgetItem* item, const InkRowData& row) {
    item->setText(0, row.name);
    item->setToolTip(0, row.name);
    item->setData(0, Qt::AccessibleTextRole, row.name);
    item->setData(
        0, Qt::AccessibleDescriptionRole,
        QObject::tr("%1: %2, coverage %3 percent, %4. Press Space to toggle visibility, "
                    "S to toggle solo.")
            .arg(row.isSpot ? QObject::tr("Spot ink") : QObject::tr("Process ink"), row.name,
                 row.coveragePercent,
                 row.visible ? QObject::tr("visible") : QObject::tr("hidden")));
}

}  // namespace

SeparationsPanel::SeparationsPanel(QWidget* parent) : QWidget(parent) {
    auto* rootLayout = new QVBoxLayout(this);
    const auto& t = ThemeManager::instance().tokens();
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(t.spaceSm);

    auto* header = new SectionHeader(tr("Inks"), this);
    showAllButton_ = new QToolButton(this);
    showAllButton_->setProperty("lxPanelAction", true);
    showAllButton_->setText(tr("All"));
    showAllButton_->setToolTip(tr("Show all inks"));
    showAllButton_->setAccessibleName(tr("Show all inks"));
    hideAllButton_ = new QToolButton(this);
    hideAllButton_->setProperty("lxPanelAction", true);
    hideAllButton_->setText(tr("None"));
    hideAllButton_->setToolTip(tr("Hide all inks"));
    hideAllButton_->setAccessibleName(tr("Hide all inks"));
    header->addTrailingWidget(hideAllButton_);
    header->addTrailingWidget(showAllButton_);
    rootLayout->addWidget(header);
    connect(showAllButton_, &QToolButton::clicked, this, &SeparationsPanel::showAllRequested);
    connect(hideAllButton_, &QToolButton::clicked, this, &SeparationsPanel::hideAllRequested);

    inkTree_ = new QTreeWidget(this);
    inkTree_->setObjectName(QStringLiteral("separationsTree"));
    inkTree_->setColumnCount(1);
    inkTree_->setHeaderHidden(true);
    inkTree_->setRootIsDecorated(false);
    inkTree_->setUniformRowHeights(true);
    inkTree_->setAllColumnsShowFocus(true);
    inkTree_->setSelectionMode(QAbstractItemView::SingleSelection);
    inkTree_->header()->setStretchLastSection(true);
    inkTree_->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    inkTree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    inkTree_->setMouseTracking(true);
    delegate_ = new InkRowDelegate(inkTree_);
    inkTree_->setItemDelegate(delegate_);
    inkTree_->setFocusPolicy(Qt::StrongFocus);
    rootLayout->addWidget(inkTree_, 1);

    emptyLabel_ = new QLabel(tr("Open a PDF to inspect its ink plates."), this);
    emptyLabel_->setProperty("lxPanelEmptyState", true);
    emptyLabel_->setWordWrap(true);
    emptyLabel_->setAlignment(Qt::AlignCenter);
    rootLayout->addWidget(emptyLabel_, 1);

    overlaysSection_ = new OverlaysSection(this);
    rootLayout->addWidget(overlaysSection_);

    connect(inkTree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem*, int column) {
        emitRowToggled(inkTree_, column);
    });

    connect(inkTree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        if (!item || updatingRows_) return;
        setRowVisible(item->data(0, Qt::UserRole).toInt(),
                      !rowFromItem(item).visible);
    });

    // Clicks on the delegate's eye / Solo hit areas and keyboard operation
    // (Space toggles visibility, S toggles solo) share the same code path.
    inkTree_->viewport()->installEventFilter(this);
    inkTree_->installEventFilter(this);

    connect(&IconProvider::instance(), &IconProvider::iconsInvalidated, this,
            [this]() { inkTree_->viewport()->update(); });

    setEmptyStateVisible(true);
    setActionsEnabled(false);
}

bool SeparationsPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == inkTree_ || watched == inkTree_->viewport()) {
        if (handleTreeEvent(event)) return true;
    }
    return QWidget::eventFilter(watched, event);
}

bool SeparationsPanel::handleTreeEvent(QEvent* event) {
    if (inkTree_->topLevelItemCount() == 0) return false;

    switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease: {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() != Qt::LeftButton || event->type() != QEvent::MouseButtonRelease) {
                return false;
            }
            const QPoint pos = mouse->pos();
            QTreeWidgetItem* item = inkTree_->itemAt(pos);
            if (!item) return false;
            QStyleOptionViewItem opt;
            opt.initFrom(inkTree_);
            opt.rect = inkTree_->visualItemRect(item);  // row rect in viewport coordinates
            opt.rect.moveLeft(0);
            opt.rect.setWidth(inkTree_->viewport()->width());
            const QRect eye = InkRowDelegate::eyeButtonRect(opt, QModelIndex());
            const QRect solo = InkRowDelegate::soloButtonRect(opt, QModelIndex());
            const int row = item->data(0, Qt::UserRole).toInt();
            const InkRowData data = rowFromItem(item);
            if (eye.contains(pos)) {
                setRowVisible(row, !data.visible);
                return true;
            }
            if (solo.contains(pos)) {
                setRowSolo(row, !data.solo);
                return true;
            }
            return false;
        }
        case QEvent::ContextMenu:
            showInkMenu(*static_cast<QContextMenuEvent*>(event));
            return true;
        case QEvent::KeyPress: {
            auto* key = static_cast<QKeyEvent*>(event);
            QTreeWidgetItem* item = inkTree_->currentItem();
            if (!item) return false;
            const int row = item->data(0, Qt::UserRole).toInt();
            const InkRowData data = rowFromItem(item);
            if (key->key() == Qt::Key_Space) {
                setRowVisible(row, !data.visible);
                return true;
            }
            if (key->key() == Qt::Key_S && !key->modifiers()) {
                setRowSolo(row, !data.solo);
                return true;
            }
            return false;
        }
        default:
            return false;
    }
}

void SeparationsPanel::showInkMenu(const QContextMenuEvent& event) {
    const bool keyboard = event.reason() == QContextMenuEvent::Keyboard;
    QTreeWidgetItem* item = keyboard ? inkTree_->currentItem()
                                     : inkTree_->itemAt(inkTree_->viewport()->mapFromGlobal(event.globalPos()));
    if (!item) return;
    const InkRowData ink = rowFromItem(item);
    if (!ink.isSpot) return;
    inkTree_->setCurrentItem(item);
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("inkMenu"));
    QAction* merge = menu.addAction(tr("&Merge into another ink…"));
    const QPoint pos = keyboard ? inkTree_->viewport()->mapToGlobal(inkTree_->visualItemRect(item).center())
                                : event.globalPos();
    if (menu.exec(pos) == merge) emit mergeInkRequested(ink.name);
}

void SeparationsPanel::setInks(const QVector<InkRowData>& rows) {
    updatingRows_ = true;
    inkTree_->clear();
    for (int i = 0; i < rows.size(); ++i) {
        auto* item = new QTreeWidgetItem(inkTree_);
        item->setData(0, Qt::UserRole, i);
        item->setData(0, InkRowDelegate::kRowDataRole, rowVariant(rows[i]));
        updateItemAccessibility(item, rows[i]);
    }
    updatingRows_ = false;
    inkTree_->viewport()->update();
    setEmptyStateVisible(rows.isEmpty());
    setActionsEnabled(!rows.isEmpty());
}

QVector<InkRowData> SeparationsPanel::inks() const {
    QVector<InkRowData> out;
    out.reserve(inkTree_->topLevelItemCount());
    for (int i = 0; i < inkTree_->topLevelItemCount(); ++i) {
        out.append(rowFromItem(inkTree_->topLevelItem(i)));
    }
    return out;
}

void SeparationsPanel::setRowVisible(int row, bool visible) {
    if (row < 0 || row >= inkTree_->topLevelItemCount()) return;
    QTreeWidgetItem* item = inkTree_->topLevelItem(row);
    InkRowData data = rowFromItem(item);
    if (data.visible == visible) return;
    data.visible = visible;
    updatingRows_ = true;
    item->setData(0, InkRowDelegate::kRowDataRole, rowVariant(data));
    updateItemAccessibility(item, data);
    updatingRows_ = false;
    inkTree_->viewport()->update();
    emit visibilityToggled(row, visible);
}

void SeparationsPanel::setRowSolo(int row, bool solo) {
    if (row < 0 || row >= inkTree_->topLevelItemCount()) return;
    QTreeWidgetItem* item = inkTree_->topLevelItem(row);
    InkRowData data = rowFromItem(item);
    if (data.solo == solo) return;
    data.solo = solo;
    updatingRows_ = true;
    item->setData(0, InkRowDelegate::kRowDataRole, rowVariant(data));
    updateItemAccessibility(item, data);
    updatingRows_ = false;
    inkTree_->viewport()->update();
    emit soloToggled(row, solo);
}

void SeparationsPanel::setEmptyStateVisible(bool visible) {
    emptyLabel_->setVisible(visible);
    inkTree_->setVisible(!visible);
}

void SeparationsPanel::setActionsEnabled(bool enabled) {
    showAllButton_->setEnabled(enabled);
    hideAllButton_->setEnabled(enabled);
}

void SeparationsPanel::emitRowToggled(QTreeWidget* tree, int column) {
    Q_UNUSED(tree);
    if (updatingRows_ || column != InkRowDelegate::kColInk) return;
    QTreeWidgetItem* item = inkTree_->currentItem();
    if (!item) return;
    const InkRowData row = rowFromItem(item);
    emit visibilityToggled(item->data(0, Qt::UserRole).toInt(), row.visible);
}

}  // namespace librexpress::ui
