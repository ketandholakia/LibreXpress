#include "ui/panels/ObjectsPanel.h"

#include "ui/icons/IconProvider.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/SectionHeader.h"

#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace librexpress::ui {

namespace {

QIcon makeColorSwatchIcon(const QColor& color, const QColor& border) {
    QImage img(14, 14, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(border, 1.0));
    p.setBrush(color.isValid() ? color : QColor(0x88, 0x88, 0x88));
    p.drawRoundedRect(QRectF(0.5, 0.5, 13.0, 13.0), 2.5, 2.5);
    p.end();
    return QIcon(QPixmap::fromImage(img));
}

QString defaultSelectionHelp() {
    return QObject::tr(
        "Click an object to inspect it.\nCtrl+click adds or removes objects.\n"
        "Select > Same fill / stroke color selects matching objects.\n"
        "Double-click a color in \"Colors on page\" to select everything using it.");
}

}  // namespace

ObjectsPanel::ObjectsPanel(QWidget* parent) : QWidget(parent) {
    setMinimumWidth(220);

    auto* rootLayout = new QVBoxLayout(this);
    const auto& t = ThemeManager::instance().tokens();
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(t.spaceSm);

    // --- 1. Under cursor ----------------------------------------------------
    rootLayout->addWidget(new SectionHeader(tr("Under cursor"), this));
    hoverInfo_ = new QLabel(this);
    hoverInfo_->setObjectName(QStringLiteral("hoverInfo"));
    hoverInfo_->setProperty("lxInfoCard", true);
    hoverInfo_->setWordWrap(true);
    hoverInfo_->setTextFormat(Qt::PlainText);
    hoverInfo_->setMinimumHeight(48);
    hoverInfo_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    hoverInfo_->setAccessibleName(tr("Object under cursor"));
    hoverInfo_->setText(tr("Open a PDF to inspect objects under the pointer."));
    lastHoverText_ = hoverInfo_->text();
    rootLayout->addWidget(hoverInfo_);

    // --- 2. Current selection -----------------------------------------------
    selectionHeader_ = new SectionHeader(tr("Current selection"), this);
    auto makeQuickButton = [&](const QString& iconId, const QString& tip, const QString& accName) {
        auto* btn = new QToolButton(this);
        btn->setProperty("lxPanelAction", true);
        btn->setIcon(IconProvider::instance().icon(iconId));
        btn->setIconSize(QSize(14, 14));
        btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
        btn->setToolTip(tip);
        btn->setAccessibleName(accName);
        btn->setFocusPolicy(Qt::StrongFocus);
        btn->setEnabled(false);
        return btn;
    };
    sameFillButton_ =
        makeQuickButton(QStringLiteral("paint-bucket"), tr("Select same fill color (Ctrl+Shift+F)"),
                        tr("Select same fill color"));
    sameStrokeButton_ = makeQuickButton(QStringLiteral("pen-tool"),
                                        tr("Select same stroke color (Ctrl+Shift+S)"),
                                        tr("Select same stroke color"));
    clearSelectionButton_ = makeQuickButton(QStringLiteral("circle-x"), tr("Clear selection (Esc)"),
                                            tr("Clear selection"));
    selectionHeader_->addTrailingWidget(sameFillButton_);
    selectionHeader_->addTrailingWidget(sameStrokeButton_);
    selectionHeader_->addTrailingWidget(clearSelectionButton_);
    rootLayout->addWidget(selectionHeader_);

    connect(sameFillButton_, &QToolButton::clicked, this, &ObjectsPanel::selectSameFillRequested);
    connect(sameStrokeButton_, &QToolButton::clicked, this, &ObjectsPanel::selectSameStrokeRequested);
    connect(clearSelectionButton_, &QToolButton::clicked, this,
            &ObjectsPanel::clearSelectionRequested);

    selectionInfo_ = new QPlainTextEdit(this);
    selectionInfo_->setObjectName(QStringLiteral("selectionInfo"));
    selectionInfo_->setReadOnly(true);
    selectionInfo_->setAccessibleName(tr("Selected object details"));
    selectionInfo_->setPlainText(defaultSelectionHelp());
    rootLayout->addWidget(selectionInfo_, 1);

    // --- 3. Colors on page --------------------------------------------------
    colorsHeader_ = new SectionHeader(tr("Colors on page"), this);
    rootLayout->addWidget(colorsHeader_);

    colorsTree_ = new QTreeWidget(this);
    colorsTree_->setObjectName(QStringLiteral("colorsTree"));
    colorsTree_->setColumnCount(3);
    colorsTree_->setHeaderLabels({tr("Color"), tr("Fill"), tr("Stroke")});
    colorsTree_->setRootIsDecorated(false);
    colorsTree_->setUniformRowHeights(true);
    colorsTree_->setAlternatingRowColors(true);
    colorsTree_->setTextElideMode(Qt::ElideRight);
    colorsTree_->header()->setStretchLastSection(false);
    colorsTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    colorsTree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    colorsTree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    colorsTree_->setToolTip(
        tr("Double-click a color to select every object that uses it. Right-click to replace."));
    colorsTree_->setAccessibleName(tr("Colors on page"));
    colorsTree_->setContextMenuPolicy(Qt::CustomContextMenu);
    rootLayout->addWidget(colorsTree_, 1);

    emptyColorsLabel_ = new QLabel(tr("Open a PDF to list colors used on the page."), this);
    emptyColorsLabel_->setProperty("lxPanelEmptyState", true);
    emptyColorsLabel_->setWordWrap(true);
    emptyColorsLabel_->setAlignment(Qt::AlignCenter);
    rootLayout->addWidget(emptyColorsLabel_);

    connect(colorsTree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        if (!item) return;
        emit colorActivated(item->data(0, Qt::UserRole).toInt());
    });
    connect(colorsTree_, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = colorsTree_->itemAt(pos);
        if (!item) return;
        emit colorContextMenuRequested(item->data(0, Qt::UserRole).toInt(),
                                       colorsTree_->viewport()->mapToGlobal(pos));
    });

    updateEmptyColorsState();
}

void ObjectsPanel::setHasDocument(bool hasDoc) {
    hasDocument_ = hasDoc;
    if (!hasDoc) {
        clear();
    } else {
        updateEmptyColorsState();
    }
}

void ObjectsPanel::setHoverText(const QString& text) {
    const QString effective =
        text.isEmpty() ? (hasDocument_ ? QString()
                                       : tr("Open a PDF to inspect objects under the pointer."))
                       : text;
    if (effective == lastHoverText_) return;  // fast path during high-frequency mouse moves
    lastHoverText_ = effective;
    hoverInfo_->setText(effective);
    hoverInfo_->setToolTip(effective);
}

QString ObjectsPanel::hoverText() const { return hoverInfo_->text(); }

void ObjectsPanel::setSelectionSummary(int selectedCount, const QString& detailsText) {
    selectionHeader_->setBadge(selectedCount > 0 ? tr("%1 selected").arg(selectedCount) : QString());
    updateSelectionButtons(selectedCount);
    const QString body =
        detailsText.isEmpty() ? defaultSelectionHelp() : detailsText;
    if (selectionInfo_->toPlainText() != body) {
        selectionInfo_->setPlainText(body);
    }
}

QString ObjectsPanel::selectionDetails() const { return selectionInfo_->toPlainText(); }

void ObjectsPanel::setColors(const QVector<ColorTableRow>& rows) {
    colorsTree_->setUpdatesEnabled(false);
    colorsTree_->clear();
    const QColor border = ThemeManager::instance().tokens().border;
    for (int i = 0; i < rows.size(); ++i) {
        const ColorTableRow& r = rows[i];
        auto* item = new QTreeWidgetItem(colorsTree_);
        item->setText(0, r.description);
        item->setToolTip(0, r.description);
        item->setText(1, QString::number(r.fillCount));
        item->setText(2, QString::number(r.strokeCount));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setData(0, Qt::UserRole, i);
        item->setIcon(0, makeColorSwatchIcon(r.swatch, border));
    }
    colorsTree_->setUpdatesEnabled(true);
    colorsHeader_->setBadge(rows.isEmpty() ? QString() : QString::number(rows.size()));
    updateEmptyColorsState();
}

int ObjectsPanel::colorCount() const { return colorsTree_->topLevelItemCount(); }

void ObjectsPanel::clear() {
    setHoverText(QString());
    setSelectionSummary(0, QString());
    colorsTree_->clear();
    colorsHeader_->setBadge(QString());
    updateEmptyColorsState();
}

void ObjectsPanel::updateSelectionButtons(int selectedCount) {
    const bool active = hasDocument_ && selectedCount > 0;
    sameFillButton_->setEnabled(active);
    sameStrokeButton_->setEnabled(active);
    clearSelectionButton_->setEnabled(active);
}

void ObjectsPanel::updateEmptyColorsState() {
    const bool empty = colorsTree_->topLevelItemCount() == 0;
    emptyColorsLabel_->setText(
        hasDocument_ ? tr("No colors were detected on this page.")
                     : tr("Open a PDF to list colors used on the page."));
    emptyColorsLabel_->setVisible(empty);
    colorsTree_->setVisible(!empty);
}

}  // namespace librexpress::ui
