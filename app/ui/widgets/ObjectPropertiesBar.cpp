#include "ui/widgets/ObjectPropertiesBar.h"
#include "CmykDisplay.h"
#include "ui/theme/ThemeManager.h"
#include <QComboBox>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QResizeEvent>
#include <QStringList>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

namespace librexpress::ui {
namespace {
template <typename T> QString state(const pdffix::Property<T>& p, const QString& value) {
    switch (p.state) {
    case pdffix::PropertyState::Known: return value;
    case pdffix::PropertyState::Mixed: return QObject::tr("Mixed");
    case pdffix::PropertyState::NotApplicable: return QStringLiteral("—");
    case pdffix::PropertyState::Unknown: return QObject::tr("Unknown");
    }
    return QObject::tr("Unknown");
}
QString kind(pdffix::ObjKind k) {
    switch (k) {
    case pdffix::ObjKind::Path: return QObject::tr("Path");
    case pdffix::ObjKind::Text: return QObject::tr("Text");
    case pdffix::ObjKind::Image: return QObject::tr("Image");
    case pdffix::ObjKind::ImageMask: return QObject::tr("Image mask");
    case pdffix::ObjKind::Shading: return QObject::tr("Shading");
    }
    return QObject::tr("Unknown");
}
void chip(QLabel* label, const pdffix::Property<pdffix::ObjColor>& color,
          const pdffix::CmykDisplayTransform* display) {
    label->clear();
    label->setText(QStringLiteral("—"));
    label->setToolTip(QObject::tr("ICC soft-proof swatch unavailable for this colour space or display profile"));
    if (color.state != pdffix::PropertyState::Known ||
        color.value.kind != pdffix::ColorSpaceKind::Cmyk ||
        color.value.csName != "DeviceCMYK" ||
        color.value.comps.size() != 4 || !display) return;
    const auto& v = color.value.comps;
    for (float c : v) if (!std::isfinite(c) || c < 0 || c > 1) return;
    float rgb[3] = {};
    display->toRgb(v[0], v[1], v[2], v[3], rgb);
    QImage img(16, 16, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setPen(ThemeManager::instance().tokens().borderStrong);
    p.setBrush(QColor::fromRgbF(rgb[0], rgb[1], rgb[2]));
    p.drawRect(1, 1, 13, 13);
    label->setPixmap(QPixmap::fromImage(img));
    label->setToolTip(QObject::tr("ICC soft-proof display preview; not printing ink values"));
}
}
ObjectPropertiesBar::ObjectPropertiesBar(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("objectPropertiesBar"));
    setAccessibleName(tr("Selected object properties, read only"));
    setFocusPolicy(Qt::NoFocus);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(8, 4, 8, 4);
    outer->setSpacing(2);
    auto* top = new QHBoxLayout();
    top->setSpacing(8);
    header_ = new QLabel(this); header_->setObjectName(QStringLiteral("oe1Header"));
    geometry_ = new QLabel(this); geometry_->setObjectName(QStringLiteral("oe1Geometry"));
    geometry_->setWordWrap(true);
    units_ = new QComboBox(this);
    units_->setObjectName(QStringLiteral("oe1Units"));
    units_->setAccessibleName(tr("Display measurement units"));
    units_->addItems({tr("mm"), tr("pt"), tr("in")});
    units_->setToolTip(tr("Display units only. Scanner bounds are approximate, not editable dimensions."));
    top->addWidget(header_);
    top->addWidget(geometry_, 1);
    top->addWidget(units_);
    outer->addLayout(top);
    auto* bottom = new QHBoxLayout();
    bottom->setSpacing(6);
    fillChip_ = new QLabel(this); strokeChip_ = new QLabel(this);
    fill_ = new QLabel(this); stroke_ = new QLabel(this);
    for (auto* label : {fill_, stroke_}) {
        label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        label->setWordWrap(true);
    }
    detail_ = new QLabel(this);
    detail_->setObjectName(QStringLiteral("oe1Detail"));
    detail_->setWordWrap(true);
    more_ = new QToolButton(this);
    more_->setText(tr("More properties"));
    more_->setAccessibleName(tr("More object properties"));
    more_->setToolTip(tr("Read-only opacity, overprint, OPM and image metadata"));
    more_->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(more_);
    more_->setMenu(menu);
    bottom->addWidget(fillChip_); bottom->addWidget(fill_);
    bottom->addWidget(strokeChip_); bottom->addWidget(stroke_);
    bottom->addWidget(detail_, 1); bottom->addWidget(more_);
    outer->addLayout(bottom);
    connect(units_, &QComboBox::currentIndexChanged, this, [this] {
        if (valid_) setSummary(summary_, display_);
    });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this](ResolvedTheme, ThemeMode) { updateTheme(); if (valid_) setSummary(summary_, display_); });
    updateTheme();
    clear();
}
void ObjectPropertiesBar::updateTheme() {
    const auto& t = ThemeManager::instance().tokens();
    QPalette pal = palette();
    pal.setColor(QPalette::Window, t.surface);
    pal.setColor(QPalette::WindowText, t.text);
    setPalette(pal);
    setAutoFillBackground(true);
}
void ObjectPropertiesBar::clear() {
    valid_ = false; summary_ = {};
    hide();
}
QString ObjectPropertiesBar::summaryText() const { return header_->text() + QStringLiteral(" ") + geometry_->text(); }
QString ObjectPropertiesBar::detailText() const { return detail_->text() + QStringLiteral(" ") + more_->menu()->actions().value(0)->text(); }
void ObjectPropertiesBar::setSummary(const pdffix::ObjectPropertySummary& s,
                                     const pdffix::CmykDisplayTransform* display) {
    summary_ = s; display_ = display; valid_ = s.count > 0;
    if (!valid_) { clear(); return; }
    QStringList types;
    for (auto k : s.types) types << kind(k);
    header_->setText(tr("%1 selected · %2").arg(s.count).arg(types.join(tr(", "))));
    const double scale = units_->currentIndex() == 0 ? 25.4/72.0 :
                         units_->currentIndex() == 2 ? 1.0/72.0 : 1.0;
    auto num = [scale](double v) { return QString::number(v * scale, 'f', 2); };
    geometry_->setText(tr("%1: X %2  Y %3  W %4  H %5")
        .arg(s.selectionBounds ? tr("Selection bounds") : tr("Paint bounds"),
             num(s.x0), num(s.y0), num(s.x1-s.x0), num(s.y1-s.y0)));
    geometry_->setToolTip(tr("Clipped scanner paint bounds from the rotated CropBox top-left; "
                            "approximate, not editable source geometry."));
    auto colorText = [](const pdffix::Property<pdffix::ObjColor>& p) {
        return state(p, p.state == pdffix::PropertyState::Known
            ? QString::fromStdString(pdffix::describeColor(p.value)) : QString());
    };
    fill_->setText(tr("Fill %1").arg(colorText(s.fill)));
    stroke_->setText(tr("Stroke %1").arg(colorText(s.stroke)));
    fill_->setToolTip(fill_->text()); stroke_->setToolTip(stroke_->text());
    chip(fillChip_, s.fill, display); chip(strokeChip_, s.stroke, display);
    const QString width = state(s.strokeWidthPt,
        num(s.strokeWidthPt.value) + QStringLiteral(" ") + units_->currentText());
    detail_->setText(tr("Stroke width %1 · Fill OP %2 · Stroke OP %3 · OPM %4")
        .arg(width,
             state(s.fillOverprint, s.fillOverprint.value ? tr("On") : tr("Off")),
             state(s.strokeOverprint, s.strokeOverprint.value ? tr("On") : tr("Off")),
             state(s.sharedOpm, QString::number(s.sharedOpm.value))));
    detail_->setToolTip(tr("Effective parameters observed at the paint callback; not source operator identities."));
    const QString image = tr("Image PPI X %1 · Y %2 · Colour space %3")
        .arg(state(s.imagePpiX, QString::number(s.imagePpiX.value, 'f', 1)),
             state(s.imagePpiY, QString::number(s.imagePpiY.value, 'f', 1)),
             state(s.imageColorspace, QString::fromStdString(s.imageColorspace.value)));
    const QString more = detail_->text() + QStringLiteral(" · ") +
        tr("Opacity %1 · Blend %2 · %3")
        .arg(state(s.opacity, QString::number(s.opacity.value * 100, 'f', 1) + QStringLiteral("%")),
             state(s.blendMode, QString::fromStdString(s.blendMode.value)), image);
    more_->menu()->clear();
    QAction* entry = more_->menu()->addAction(more);
    entry->setEnabled(false);
    more_->setToolTip(more);
    more_->setAccessibleDescription(more);
    setAccessibleDescription(summaryText() + QStringLiteral("; ") + fill_->text() +
                             QStringLiteral("; ") + stroke_->text() + QStringLiteral("; ") +
                             detail_->text() + QStringLiteral("; ") + more);
    updateLayoutMode();
    show();
}
void ObjectPropertiesBar::updateLayoutMode() {
    compact_ = width() < 760;
    detail_->setVisible(!compact_);
    // Both colour descriptions remain visible and wrap via label tooltips in
    // compact mode; never overlay canvas artwork.
    fill_->setMaximumWidth(compact_ ? 145 : 260);
    stroke_->setMaximumWidth(compact_ ? 145 : 260);
}
void ObjectPropertiesBar::resizeEvent(QResizeEvent* e) {
    QFrame::resizeEvent(e);
    updateLayoutMode();
}
}
