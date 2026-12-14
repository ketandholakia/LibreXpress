#include "ui/widgets/InkComponentInspector.h"
#include "ui/widgets/InkPresentation.h"
#include "ui/widgets/SegmentedControl.h"
#include "ui/theme/ThemeManager.h"
#include "CmykDisplay.h"
#include <QCheckBox>
#include <QByteArray>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QShowEvent>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cmath>

namespace librexpress::ui {
QString inkDisplayName(const std::string& name) {
    const QByteArray bytes(name.data(), static_cast<qsizetype>(name.size()));
    const QString decoded = QString::fromUtf8(bytes);
    if (decoded.toUtf8() == bytes) return decoded;
    // PDF name bytes are not necessarily UTF-8. Do not merge visually identical
    // replacement characters: losslessly escape an undecodable name.
    QString escaped;
    for (unsigned char b : name)
        escaped += b >= 32 && b < 127 && b != '\\'
                       ? QString(QChar(static_cast<ushort>(b)))
                       : QStringLiteral("\\x%1").arg(b,2,16,QLatin1Char('0'));
    return escaped;
}
static QString stateText(pdffix::PropertyState s) {
    switch(s) {
    case pdffix::PropertyState::Known: return {};
    case pdffix::PropertyState::Mixed: return QObject::tr("Mixed");
    case pdffix::PropertyState::Unknown: return QObject::tr("Unknown");
    case pdffix::PropertyState::NotApplicable: return QObject::tr("Not applicable");
    } return QObject::tr("Unknown");
}
QPixmap inkSwatch(QWidget* widget, bool available, const QColor& color, QSize size) {
    const qreal dpr = widget->devicePixelRatioF();
    QPixmap p(size*dpr); p.setDevicePixelRatio(dpr); p.fill(Qt::transparent);
    QPainter painter(&p);
    const auto& t = ThemeManager::instance().tokens();
    painter.setPen(t.borderStrong);
    painter.setBrush(available ? QBrush(color) : QBrush(t.surfaceAlt,Qt::BDiagPattern));
    painter.drawRect(QRectF(1,1,size.width()-2,size.height()-2));
    return p;
}
InkComponentInspector::InkComponentInspector(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("inkComponentInspector"));
    setAccessibleName(tr("Read-only ink component inspector"));
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0); layout->setSpacing(6);
    channel_ = new SegmentedControl(this);
    channel_->setObjectName(QStringLiteral("inkPaintChannel"));
    channel_->addSegment(tr("Fill"),tr("Observed fill callback only"),tr("Inspect fill ink components"));
    channel_->addSegment(tr("Stroke"),tr("Observed stroke callback only"),tr("Inspect stroke ink components"));
    channel_->setCurrentIndex(0); channel_->setCompact(true);
    layout->addWidget(channel_);
    auto label = [&](const char* name, const QString& accessible) {
        auto* l = new QLabel(this);
        l->setObjectName(QString::fromLatin1(name));
        l->setAccessibleName(accessible);
        l->setWordWrap(true);
        l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        layout->addWidget(l); return l;
    };
    space_ = label("inkObservedSpace",tr("Observed colour space"));
    preview_ = label("inkPaintPreview",tr("Observed paint display preview"));
    layout->removeWidget(preview_);
    auto* previewRow = new QHBoxLayout;
    previewSwatch_ = new QLabel(this);
    previewSwatch_->setAccessibleName(tr("Tint-dependent observed paint preview swatch"));
    previewSwatch_->setFixedSize(18,18);
    previewRow->addWidget(previewSwatch_);
    previewRow->addWidget(preview_,1);
    layout->addLayout(previewRow);
    all_ = new QCheckBox(tr("Show all available inks"),this);
    all_->setObjectName(QStringLiteral("inkShowAll"));
    all_->setAccessibleName(tr("Show all cached page inks"));
    all_->setToolTip(tr("An available inventory ink is not necessarily present in selected paint."));
    layout->addWidget(all_);
    scope_ = label("inkInventoryScope",tr("Ink inventory scope"));
    rows_ = new QTreeWidget(this);
    rows_->setObjectName(QStringLiteral("inkComponentRows"));
    rows_->setAccessibleName(tr("Observed ink components and availability"));
    rows_->setColumnCount(3);
    rows_->setHeaderLabels({tr("Ink / native"),tr("Tint / value"),tr("State")});
    rows_->setRootIsDecorated(false); rows_->setIndentation(0);
    rows_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rows_->setTextElideMode(Qt::ElideRight);
    rows_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    rows_->setMinimumWidth(0); rows_->setMinimumHeight(120);
    rows_->setMaximumHeight(230);
    rows_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    rows_->header()->setMinimumSectionSize(24);
    rows_->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    rows_->header()->setSectionResizeMode(1,QHeaderView::Fixed);
    rows_->header()->setSectionResizeMode(2,QHeaderView::Fixed);
    rows_->setColumnWidth(1,65); rows_->setColumnWidth(2,66);
    layout->addWidget(rows_);
    sum_ = label("inkProcessSum",tr("Nominal process component sum and profile limit"));
    overprint_ = label("inkObservedOverprint",tr("Observed effective overprint and shared OPM"));
    explanation_ = label("inkExplanation",tr("Ink observation qualification"));
    explanation_->setProperty("lxPropertyLabel",true);
    connect(channel_,&SegmentedControl::currentIndexChanged,this,[this]{refresh();});
    connect(all_,&QCheckBox::toggled,this,[this]{refresh();});
    connect(&ThemeManager::instance(),&ThemeManager::themeChanged,this,[this]{refresh();});
    clear();
}
void InkComponentInspector::clear() {
    valid_ = false; selection_ = {}; inventory_ = {}; display_ = nullptr;
    rows_->clear(); space_->setText(tr("Select an object to inspect observed ink components."));
    for(auto* l : {preview_,scope_,sum_,overprint_,explanation_}) l->clear();
    previewSwatch_->clear();
    preview_->setToolTip(QString());
    setAccessibleDescription(space_->text());
}
void InkComponentInspector::setInspection(const pdffix::InkSelectionInspection& selection,
                                          const pdffix::InkInspectionInventory& inventory,
                                          const pdffix::CmykDisplayTransform* display, double limit) {
    if (selection.observationIds.empty()) { clear(); return; }
    selection_ = selection; inventory_ = inventory; display_ = display;
    profileLimit_ = limit; valid_ = !selection.observationIds.empty();
    // Hidden docks retain owned data but do not build large row widgets.
    if (isVisible()) refresh();
}
void InkComponentInspector::showEvent(QShowEvent* e) { QWidget::showEvent(e); refresh(); }
void InkComponentInspector::setChannel(int index) { channel_->setCurrentIndex(index); }
void InkComponentInspector::setShowAll(bool show) { all_->setChecked(show); }
void InkComponentInspector::refresh() {
    if (!valid_ || !isVisible()) return;
    const auto& c = channel_->currentIndex() == 1 ? selection_.stroke : selection_.fill;
    QString space = QString::fromLatin1(pdffix::observedSpaceName(c.space));
    if (c.mixedSpaces) space = QString::fromStdString(c.description);
    else if (!c.description.empty() && QString::fromStdString(c.description) != space)
        space += QStringLiteral("\n") + QString::fromStdString(c.description);
    space_->setText(tr("Observed: %1").arg(space));
    space_->setToolTip(tr("Observed callback space, not a source resource/operator locator."));
    scope_->setText(QString::fromStdString(inventory_.scope));
    scope_->setToolTip(scope_->text());
    rows_->setUpdatesEnabled(false); rows_->clear();
    for(const auto& r : c.components) {
        if (!all_->isChecked() && r.index < 0) continue;
        auto* item = new QTreeWidgetItem(rows_);
        item->setText(0,inkDisplayName(r.name));
        const bool known = r.state == pdffix::InkValueState::Known || r.state == pdffix::InkValueState::Zero;
        const QString state = QString::fromLatin1(pdffix::inkValueStateName(r.state));
        item->setText(1,known ? QString::number((r.state == pdffix::InkValueState::Zero ? 0 : r.value)*
                                              (r.percentage ? 100:1),'f',r.percentage ? 1:4) +
                                 (r.percentage ? QStringLiteral("%") : QString()) :
                              r.state == pdffix::InkValueState::Absent ? QStringLiteral("—") : state);
        item->setText(2,state);
        item->setTextAlignment(1,Qt::AlignRight | Qt::AlignVCenter);
        bool available = false; QColor displayColor;
        QString provenance = tr("Identification swatch unavailable; not a tint or composite preview.");
        if(r.kind == pdffix::InkComponentKind::Process && r.processIndex >= 0 &&
           r.processIndex < 4 && display_) {
            float v[4] = {}, rgb[3] = {};
            v[r.processIndex] = 1; display_->toRgb(v[0],v[1],v[2],v[3],rgb);
            displayColor = QColor::fromRgbF(rgb[0],rgb[1],rgb[2]); available = true;
            provenance = tr("ICC-managed solid process identification swatch; not this paint's tint.");
        } else if(r.hasIdentificationRgb && r.kind == pdffix::InkComponentKind::Named) {
            const auto rgb = r.identificationRgb;
            if(std::isfinite(rgb.r) && std::isfinite(rgb.g) && std::isfinite(rgb.b) &&
               rgb.r>=0 && rgb.r<=1 && rgb.g>=0 && rgb.g<=1 && rgb.b>=0 && rgb.b<=1) {
                displayColor = QColor::fromRgbF(rgb.r,rgb.g,rgb.b); available = true;
                provenance = tr("Approximate alternate-derived cached ink identification swatch; not observed tint.");
            }
        }
        item->setIcon(0,QIcon(inkSwatch(this,available,displayColor)));
        const QString kind = r.kind == pdffix::InkComponentKind::Process ? tr("Process colourant") :
                             r.kind == pdffix::InkComponentKind::Named ? tr("Named colourant") :
                             r.kind == pdffix::InkComponentKind::SpecialAll ? tr("Special /All colourant") :
                             r.kind == pdffix::InkComponentKind::SpecialNone ? tr("Special /None colourant") :
                                                                            tr("Native non-ink component");
        const QString tip = inkDisplayName(r.name) + QStringLiteral("\n") + kind + QStringLiteral("\n") + state +
            tr("\nNative component index: %1; mapping: %2; present in %3/%4 observations")
                .arg(r.index).arg(r.spaceIdentity).arg(r.presentCount).arg(c.selectionCount) +
            QStringLiteral("\n") + QString::fromStdString(r.reason) + QStringLiteral("\n") + provenance;
        for(int i=0;i<3;++i) { item->setToolTip(i,tip); item->setData(i,Qt::AccessibleTextRole,
            item->text(0) + QStringLiteral(": ") + item->text(1) + QStringLiteral(", ") + state +
            QStringLiteral(", ") + kind); }
    }
    rows_->setUpdatesEnabled(true);
    QString sum = c.processSum.state == pdffix::PropertyState::Known
                      ? QString::number(c.processSum.value,'f',1) + QStringLiteral("%")
                      : stateText(c.processSum.state);
    sum_->setText(tr("Process component sum: %1").arg(sum));
    if(profileLimit_>0) sum_->setText(sum_->text() + tr(" / Profile limit: %1%").arg(profileLimit_,0,'f',0));
    if(c.processSum.state == pdffix::PropertyState::Known && profileLimit_>0 &&
       c.processSum.value>profileLimit_)
        sum_->setText(sum_->text() + tr("\nAbove profile limit (informational only)."));
    sum_->setToolTip(tr("Sum of complete observed CMYK process components only, excluding spots. "
                       "Not measured final page TAC; overlap, transparency, OP, ICC and RIP processing can differ."));
    const QString op = c.overprint.state == pdffix::PropertyState::Known
                           ? c.overprint.value ? tr("On") : tr("Off") : stateText(c.overprint.state);
    overprint_->setText(tr("Effective %1 OP: %2\nShared OPM: %3")
        .arg(channel_->currentIndex()==1 ? tr("stroke"):tr("fill"),op,
             c.opm.state == pdffix::PropertyState::Known ? QString::number(c.opm.value):stateText(c.opm.state)));
    overprint_->setToolTip(tr("Observed graphics-state information only. No per-ink OP flags or knockout prediction."));
    preview_->setPixmap(QPixmap());
    previewSwatch_->setPixmap(inkSwatch(this,false,QColor()));
    if(c.hasDeviceCmykPreview && display_) {
        float rgb[3]={}; const auto* v = c.previewCmyk;
        display_->toRgb(v[0],v[1],v[2],v[3],rgb);
        preview_->setText(tr("Paint preview: ICC soft proof (see tooltip)"));
        const QColor color=QColor::fromRgbF(rgb[0],rgb[1],rgb[2]);
        previewSwatch_->setPixmap(inkSwatch(this,true,color));
        preview_->setToolTip(tr("Tint-dependent observed DeviceCMYK preview: %1. "
                               "Not rendered composite artwork.").arg(color.name()));
    } else preview_->setText(tr("Paint preview: unavailable"));
    explanation_->setText(QString::fromStdString(c.explanation));
    setAccessibleDescription(detailsText());
}
QString InkComponentInspector::detailsText() const {
    QStringList text{space_->text(),scope_->text(),sum_->text(),overprint_->text(),explanation_->text()};
    for(int i=0;i<rows_->topLevelItemCount();++i) {
        auto* r=rows_->topLevelItem(i);
        text << r->text(0)+QStringLiteral(": ")+r->text(1)+QStringLiteral(" (")+r->text(2)+QStringLiteral(")");
    }
    return text.join(QStringLiteral("; "));
}
}
