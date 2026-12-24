#include "ui/panels/ObjectPropertiesPanel.h"

#include "CmykDisplay.h"
#include "ui/icons/IconProvider.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/CollapsibleSection.h"
#include "ui/widgets/InkComponentInspector.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QScrollArea>
#include <QScrollBar>
#include <QStringList>
#include <QToolButton>
#include "ui/actions/ActionRegistry.h"
#include <QVBoxLayout>

#include <cmath>

namespace librexpress::ui {
namespace {

QString stateText(pdffix::PropertyState state) {
    switch (state) {
    case pdffix::PropertyState::Known: return QString();
    case pdffix::PropertyState::Mixed: return QObject::tr("Mixed");
    case pdffix::PropertyState::Unknown: return QObject::tr("Unknown");
    case pdffix::PropertyState::NotApplicable: return QObject::tr("Not applicable");
    }
    return QObject::tr("Unknown");
}

template <typename T>
QString stateOr(const pdffix::Property<T>& p, const QString& knownValue) {
    return p.state == pdffix::PropertyState::Known ? knownValue : stateText(p.state);
}

QString kindText(pdffix::ObjKind kind) {
    switch (kind) {
    case pdffix::ObjKind::Path: return QObject::tr("Vector path");
    case pdffix::ObjKind::Text: return QObject::tr("Text");
    case pdffix::ObjKind::Image: return QObject::tr("Image");
    case pdffix::ObjKind::ImageMask: return QObject::tr("Image mask");
    case pdffix::ObjKind::Shading: return QObject::tr("Shading");
    }
    return QObject::tr("Unknown");
}

QString percent(float value) {
    return QString::number(value * 100.0, 'f', 2) + QStringLiteral("%");
}

QString number(float value) {
    return QString::number(value, 'f', 2);
}

/* Original colour components only. Never derived from a display colour. */
QString componentsText(const pdffix::ObjColor& color) {
    if (color.comps.empty()) return QObject::tr("—");
    const auto& c = color.comps;
    switch (color.kind) {
    case pdffix::ColorSpaceKind::Cmyk: {
        static const char* labels[4] = {"C", "M", "Y", "K"};
        QStringList out;
        for (size_t i = 0; i < 4 && i < c.size(); ++i)
            out << QStringLiteral("%1 %2").arg(QLatin1String(labels[i]), percent(c[i]));
        return out.join(QStringLiteral("  "));
    }
    case pdffix::ColorSpaceKind::Rgb: {
        static const char* labels[3] = {"R", "G", "B"};
        QStringList out;
        for (size_t i = 0; i < 3 && i < c.size(); ++i)
            out << QStringLiteral("%1 %2").arg(QLatin1String(labels[i]), number(c[i]));
        return out.join(QStringLiteral("  "));
    }
    case pdffix::ColorSpaceKind::Gray:
        return QObject::tr("Gray %1").arg(number(c[0]));
    case pdffix::ColorSpaceKind::Lab: {
        QStringList out;
        static const char* labels[3] = {"L", "a", "b"};
        for (size_t i = 0; i < 3 && i < c.size(); ++i)
            out << QStringLiteral("%1 %2").arg(QLatin1String(labels[i]), number(c[i]));
        return out.join(QStringLiteral("  "));
    }
    case pdffix::ColorSpaceKind::Indexed:
        return QObject::tr("Index %1").arg(static_cast<int>(c[0]));
    case pdffix::ColorSpaceKind::Separation: {
        const QString name = color.colorants.empty()
                                 ? QString::fromStdString(color.csName)
                                 : QString::fromStdString(color.colorants.front());
        return QObject::tr("%1 %2").arg(name, percent(c[0]));
    }
    case pdffix::ColorSpaceKind::DeviceN: {
        QStringList out;
        for (size_t i = 0; i < c.size(); ++i) {
            const QString name = i < color.colorants.size()
                                     ? QString::fromStdString(color.colorants[i])
                                     : QObject::tr("Ink %1").arg(i + 1);
            out << QStringLiteral("%1 %2").arg(name, percent(c[i]));
        }
        return out.join(QStringLiteral("  "));
    }
    case pdffix::ColorSpaceKind::None:
    case pdffix::ColorSpaceKind::Other: {
        QStringList out;
        for (float v : c) out << number(v);
        return out.join(QStringLiteral("  "));
    }
    }
    return QObject::tr("—");
}

QString colorStatus(const pdffix::Property<pdffix::ObjColor>& color) {
    switch (color.state) {
    case pdffix::PropertyState::Known:
        return color.value.present ? QObject::tr("Present") : QObject::tr("None");
    case pdffix::PropertyState::Mixed:
    case pdffix::PropertyState::Unknown:
    case pdffix::PropertyState::NotApplicable:
        return stateText(color.state);
    }
    return stateText(color.state);
}

QString colorSpace(const pdffix::Property<pdffix::ObjColor>& color) {
    if (color.state != pdffix::PropertyState::Known) return stateText(color.state);
    if (!color.value.present) return QObject::tr("None");
    const QString name = QString::fromStdString(color.value.csName);
    if (color.value.kind == pdffix::ColorSpaceKind::Separation &&
        !color.value.colorants.empty()) {
        return QStringLiteral("%1 · %2").arg(
            name, QString::fromStdString(color.value.colorants.front()));
    }
    return name.isEmpty() ? QObject::tr("Unknown") : name;
}

QString colorComponents(const pdffix::Property<pdffix::ObjColor>& color) {
    if (color.state != pdffix::PropertyState::Known) return stateText(color.state);
    if (!color.value.present) return QObject::tr("None");
    return componentsText(color.value);
}

QPixmap swatchPixmap(const pdffix::Property<pdffix::ObjColor>& color,
                     const pdffix::CmykDisplayTransform* display, bool* available) {
    *available = false;
    if (color.state != pdffix::PropertyState::Known || !color.value.present ||
        color.value.kind != pdffix::ColorSpaceKind::Cmyk ||
        color.value.csName != "DeviceCMYK" || color.value.comps.size() != 4 || !display) {
        return {};
    }
    const auto& c = color.value.comps;
    for (float v : c)
        if (!std::isfinite(v) || v < 0 || v > 1) return {};
    float rgb[3] = {};
    display->toRgb(c[0], c[1], c[2], c[3], rgb);
    QImage image(18, 18, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(ThemeManager::instance().tokens().borderStrong);
    painter.setBrush(QColor::fromRgbF(rgb[0], rgb[1], rgb[2]));
    painter.drawRoundedRect(QRectF(1, 1, 16, 16), 2, 2);
    *available = true;
    return QPixmap::fromImage(image);
}

void setSwatch(QLabel* label, const pdffix::Property<pdffix::ObjColor>& color,
               const pdffix::CmykDisplayTransform* display) {
    bool available = false;
    const QPixmap pixmap = swatchPixmap(color, display, &available);
    if (available) {
        label->setPixmap(pixmap);
        label->setText(QString());
        label->setToolTip(QObject::tr("ICC soft-proof display preview; not printing ink values"));
        label->setAccessibleName(QObject::tr("Colour display swatch"));
        label->setAccessibleDescription(
            QObject::tr("ICC-managed display preview. Not an ink measurement."));
    } else {
        label->clear();
        label->setText(QStringLiteral("—"));
        label->setToolTip(QObject::tr(
            "No ICC-managed preview swatch for this colour space or without a display profile"));
        label->setAccessibleName(QObject::tr("Colour display swatch unavailable"));
        label->setAccessibleDescription(
            QObject::tr("Unavailable. Original colour components are shown as text."));
    }
}

bool hasImageMetadata(const pdffix::ObjectPropertySummary& s) {
    const pdffix::PropertyState states[] = {
        s.imageWidthPx.state, s.imageHeightPx.state, s.imagePpiX.state,
        s.imagePpiY.state, s.imageColorspace.state, s.imageBitsPerComponent.state};
    for (auto state : states)
        if (state != pdffix::PropertyState::NotApplicable) return true;
    return false;
}

}  // namespace

ObjectPropertiesPanel::ObjectPropertiesPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("objectPropertiesPanel"));
    setAccessibleName(tr("Object properties"));
    setAccessibleDescription(tr(
        "Read-only properties of the current object selection. "
        "Selection never opens, closes or resizes this panel."));
    buildUi();
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this](ResolvedTheme, ThemeMode) {
                updateTheme();
                refresh();
            });
    clear();
}

QSize ObjectPropertiesPanel::sizeHint() const { return QSize(300, 520); }

QSize ObjectPropertiesPanel::minimumSizeHint() const { return QSize(220, 160); }

QWidget* ObjectPropertiesPanel::inkInspectorSlot() const { return inkInspectorSlot_; }

void ObjectPropertiesPanel::setReplacementAction(QAction* action) {
    auto* button = new QToolButton(inkInspectorSlot_);
    button->setObjectName(QStringLiteral("propertiesReplaceMatchingColour"));
    button->setDefaultAction(action);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setFocusPolicy(Qt::StrongFocus);
    ActionRegistry::applyAccessibility(button, action);
    inkInspectorSlot_->contentLayout()->addWidget(button, 0, Qt::AlignLeft);
}

QLabel* ObjectPropertiesPanel::addRow(QVBoxLayout* layout, const QString& label,
                                      const QString& valueName) {
    auto* row = new QWidget(this);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(8);
    auto* name = new QLabel(label, row);
    name->setProperty("lxPropertyLabel", true);
    name->setToolTip(label);
    auto* value = new QLabel(QStringLiteral("—"), row);
    value->setObjectName(valueName);
    value->setProperty("lxPropertyValue", true);
    value->setAlignment(Qt::AlignRight | Qt::AlignTop);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    value->setAccessibleName(label);
    value->setWordWrap(true);
    rowLayout->addWidget(name);
    rowLayout->addStretch(1);
    rowLayout->addWidget(value, 0, Qt::AlignRight | Qt::AlignTop);
    layout->addWidget(row);
    return value;
}

void ObjectPropertiesPanel::buildUi() {
    const auto& tokens = ThemeManager::instance().tokens();
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(tokens.spaceSm);

    // --- selection summary -------------------------------------------------
    auto* summaryRow = new QHBoxLayout();
    summaryRow->setSpacing(6);
    summaryLabel_ = new QLabel(this);
    summaryLabel_->setObjectName(QStringLiteral("oe1aSummary"));
    summaryLabel_->setProperty("lxSectionTitle", true);
    summaryLabel_->setWordWrap(true);
    summaryLabel_->setAccessibleName(tr("Selection summary"));
    summaryRow->addWidget(summaryLabel_, 1);

    clearButton_ = new QToolButton(this);
    clearButton_->setObjectName(QStringLiteral("oe1aClearSelection"));
    clearButton_->setProperty("lxPanelAction", true);
    clearButton_->setIcon(IconProvider::instance().icon(QStringLiteral("circle-x")));
    clearButton_->setIconSize(QSize(14, 14));
    clearButton_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    clearButton_->setToolTip(tr("Clear selection (Esc)"));
    clearButton_->setAccessibleName(tr("Clear selection"));
    clearButton_->setFocusPolicy(Qt::StrongFocus);
    summaryRow->addWidget(clearButton_);
    root->addLayout(summaryRow);
    connect(clearButton_, &QToolButton::clicked, this,
            &ObjectPropertiesPanel::clearSelectionRequested);

    emptyLabel_ = new QLabel(tr("Select an object to inspect its properties."), this);
    emptyLabel_->setObjectName(QStringLiteral("oe1aEmpty"));
    emptyLabel_->setProperty("lxPanelEmptyState", true);
    emptyLabel_->setWordWrap(true);
    emptyLabel_->setAlignment(Qt::AlignCenter);
    emptyLabel_->setContentsMargins(10, 14, 10, 14);
    root->addWidget(emptyLabel_);

    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("oe1aScroll"));
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setFocusPolicy(Qt::NoFocus);
    auto* content = new QWidget(scroll_);
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(4);

    // --- geometry ----------------------------------------------------------
    geometrySection_ = new CollapsibleSection(tr("Geometry"),
                                              QStringLiteral("properties.geometry"), true, content);
    geometrySection_->setObjectName(QStringLiteral("oe1aSectionGeometry"));
    geometrySection_->setToolTip(tr(
        "Clipped scanner paint bounds from the displayed rotated CropBox top-left; "
        "approximate display page-space values, not editable source geometry."));
    xValue_ = addRow(geometrySection_->contentLayout(), tr("X"), QStringLiteral("oe1aValueX"));
    yValue_ = addRow(geometrySection_->contentLayout(), tr("Y"), QStringLiteral("oe1aValueY"));
    widthValue_ = addRow(geometrySection_->contentLayout(), tr("Width"),
                         QStringLiteral("oe1aValueWidth"));
    heightValue_ = addRow(geometrySection_->contentLayout(), tr("Height"),
                          QStringLiteral("oe1aValueHeight"));
    boundsValue_ = addRow(geometrySection_->contentLayout(), tr("Bounds"),
                          QStringLiteral("oe1aValueBounds"));
    auto* unitsRow = new QWidget(content);
    auto* unitsLayout = new QHBoxLayout(unitsRow);
    unitsLayout->setContentsMargins(0, 0, 0, 0);
    unitsLayout->setSpacing(8);
    auto* unitsLabel = new QLabel(tr("Units"), unitsRow);
    unitsLabel->setProperty("lxPropertyLabel", true);
    units_ = new QComboBox(unitsRow);
    units_->setObjectName(QStringLiteral("oe1aUnits"));
    units_->setAccessibleName(tr("Display measurement units"));
    units_->setToolTip(tr(
        "Display units only. Bounds are approximate scanner paint bounds, not editable dimensions."));
    units_->addItems({tr("mm"), tr("pt"), tr("in")});
    unitsLayout->addWidget(unitsLabel);
    unitsLayout->addStretch(1);
    unitsLayout->addWidget(units_);
    geometrySection_->contentLayout()->addWidget(unitsRow);
    contentLayout->addWidget(geometrySection_);
    connect(units_, &QComboBox::currentIndexChanged, this, [this] { refresh(); });

    // --- fill --------------------------------------------------------------
    fillSection_ = new CollapsibleSection(tr("Fill"), QStringLiteral("properties.fill"), true,
                                         content);
    fillSection_->setObjectName(QStringLiteral("oe1aSectionFill"));
    fillStatus_ = addRow(fillSection_->contentLayout(), tr("Status"),
                         QStringLiteral("oe1aFillStatus"));
    fillSpace_ = addRow(fillSection_->contentLayout(), tr("Colour space"),
                        QStringLiteral("oe1aFillSpace"));
    fillComponents_ = addRow(fillSection_->contentLayout(), tr("Components"),
                             QStringLiteral("oe1aFillComponents"));
    auto* fillSwatchRow = new QWidget(fillSection_);
    auto* fillSwatchLayout = new QHBoxLayout(fillSwatchRow);
    fillSwatchLayout->setContentsMargins(0, 0, 0, 0);
    auto* fillSwatchLabel = new QLabel(tr("Display swatch"), fillSwatchRow);
    fillSwatchLabel->setProperty("lxPropertyLabel", true);
    fillSwatch_ = new QLabel(fillSwatchRow);
    fillSwatch_->setObjectName(QStringLiteral("oe1aFillSwatch"));
    fillSwatch_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    fillSwatchLayout->addWidget(fillSwatchLabel);
    fillSwatchLayout->addStretch(1);
    fillSwatchLayout->addWidget(fillSwatch_);
    fillSection_->contentLayout()->addWidget(fillSwatchRow);
    contentLayout->addWidget(fillSection_);

    // --- stroke ------------------------------------------------------------
    strokeSection_ = new CollapsibleSection(tr("Stroke"), QStringLiteral("properties.stroke"), true,
                                           content);
    strokeSection_->setObjectName(QStringLiteral("oe1aSectionStroke"));
    strokeStatus_ = addRow(strokeSection_->contentLayout(), tr("Status"),
                           QStringLiteral("oe1aStrokeStatus"));
    strokeSpace_ = addRow(strokeSection_->contentLayout(), tr("Colour space"),
                          QStringLiteral("oe1aStrokeSpace"));
    strokeComponents_ = addRow(strokeSection_->contentLayout(), tr("Components"),
                               QStringLiteral("oe1aStrokeComponents"));
    strokeWidth_ = addRow(strokeSection_->contentLayout(), tr("Width"),
                          QStringLiteral("oe1aStrokeWidth"));
    auto* strokeSwatchRow = new QWidget(strokeSection_);
    auto* strokeSwatchLayout = new QHBoxLayout(strokeSwatchRow);
    strokeSwatchLayout->setContentsMargins(0, 0, 0, 0);
    auto* strokeSwatchLabel = new QLabel(tr("Display swatch"), strokeSwatchRow);
    strokeSwatchLabel->setProperty("lxPropertyLabel", true);
    strokeSwatch_ = new QLabel(strokeSwatchRow);
    strokeSwatch_->setObjectName(QStringLiteral("oe1aStrokeSwatch"));
    strokeSwatch_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    strokeSwatchLayout->addWidget(strokeSwatchLabel);
    strokeSwatchLayout->addStretch(1);
    strokeSwatchLayout->addWidget(strokeSwatch_);
    strokeSection_->contentLayout()->addWidget(strokeSwatchRow);
    contentLayout->addWidget(strokeSection_);

    // --- overprint ---------------------------------------------------------
    overprintSection_ = new CollapsibleSection(tr("Overprint"),
                                               QStringLiteral("properties.overprint"), true,
                                               content);
    overprintSection_->setObjectName(QStringLiteral("oe1aSectionOverprint"));
    overprintSection_->setToolTip(tr(
        "Effective values observed at the paint callback, read-only. "
        "The shared OPM is not split into fill and stroke OPM."));
    fillOverprint_ = addRow(overprintSection_->contentLayout(), tr("Fill OP"),
                            QStringLiteral("oe1aFillOp"));
    strokeOverprint_ = addRow(overprintSection_->contentLayout(), tr("Stroke OP"),
                              QStringLiteral("oe1aStrokeOp"));
    sharedOpm_ = addRow(overprintSection_->contentLayout(), tr("OPM"),
                        QStringLiteral("oe1aOpm"));
    contentLayout->addWidget(overprintSection_);

    // --- appearance --------------------------------------------------------
    appearanceSection_ = new CollapsibleSection(tr("Appearance"),
                                                QStringLiteral("properties.appearance"), true,
                                                content);
    appearanceSection_->setObjectName(QStringLiteral("oe1aSectionAppearance"));
    opacity_ = addRow(appearanceSection_->contentLayout(), tr("Opacity"),
                      QStringLiteral("oe1aOpacity"));
    blendMode_ = addRow(appearanceSection_->contentLayout(), tr("Blend mode"),
                        QStringLiteral("oe1aBlendMode"));
    contentLayout->addWidget(appearanceSection_);

    // --- image -------------------------------------------------------------
    imageSection_ = new CollapsibleSection(tr("Image"), QStringLiteral("properties.image"), true,
                                           content);
    imageSection_->setObjectName(QStringLiteral("oe1aSectionImage"));
    imageSection_->setToolTip(tr(
        "Image metadata from the existing object scan. No additional scan or render is started."));
    imagePixels_ = addRow(imageSection_->contentLayout(), tr("Pixel size"),
                          QStringLiteral("oe1aImagePixels"));
    imagePpiX_ = addRow(imageSection_->contentLayout(), tr("Effective PPI X"),
                        QStringLiteral("oe1aImagePpiX"));
    imagePpiY_ = addRow(imageSection_->contentLayout(), tr("Effective PPI Y"),
                        QStringLiteral("oe1aImagePpiY"));
    imageSpace_ = addRow(imageSection_->contentLayout(), tr("Colour space"),
                         QStringLiteral("oe1aImageSpace"));
    imageBits_ = addRow(imageSection_->contentLayout(), tr("Bits/component"),
                        QStringLiteral("oe1aImageBits"));
    contentLayout->addWidget(imageSection_);

    // OE-2 occupies the accepted extension point, inside the existing scroll
    // area. It is not another dock and never participates in canvas layout.
    auto* inkSection = new CollapsibleSection(tr("Ink Components"),
                                              QStringLiteral("properties.inkComponents"), true, content);
    inkInspectorSlot_ = inkSection;
    inkInspectorSlot_->setObjectName(QStringLiteral("oe1aInkInspectorSlot"));
    inkInspector_ = new InkComponentInspector(inkSection);
    inkSection->contentLayout()->addWidget(inkInspector_);
    inkInspectorSlot_->hide();
    contentLayout->insertWidget(0, inkInspectorSlot_);

    contentLayout->addStretch(1);
    scroll_->setWidget(content);
    root->addWidget(scroll_, 1);
    updateTheme();
}

void ObjectPropertiesPanel::updateTheme() {
    const auto& tokens = ThemeManager::instance().tokens();
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, tokens.surface);
    palette.setColor(QPalette::WindowText, tokens.text);
    setPalette(palette);
    setAutoFillBackground(true);
}

void ObjectPropertiesPanel::clear() {
    if (inkInspector_) inkInspector_->clear();
    if (inkInspectorSlot_) inkInspectorSlot_->hide();
    valid_ = false;
    summary_ = {};
    display_ = nullptr;
    summaryLabel_->setText(tr("No selection"));
    clearButton_->setEnabled(false);
    clearButton_->setVisible(false);
    emptyLabel_->setVisible(true);
    scroll_->setVisible(false);
    const QString empty = tr("Select an object to inspect its properties.");
    emptyLabel_->setText(empty);
    emptyLabel_->setAccessibleName(tr("No object selection"));
    emptyLabel_->setAccessibleDescription(empty);
    setAccessibleDescription(empty);
}

QString ObjectPropertiesPanel::summaryText() const { return summaryLabel_->text(); }

void ObjectPropertiesPanel::setInkInspection(
    const pdffix::InkSelectionInspection& inspection,
    const pdffix::InkInspectionInventory& inventory,
    const pdffix::CmykDisplayTransform* display, double profileLimit) {
    if (!valid_ || !(summary_.context == inspection.context) || inspection.observationIds.empty() ||
        static_cast<size_t>(summary_.count) != inspection.observationIds.size()) {
        inkInspector_->clear();
        inkInspectorSlot_->hide();
        return;
    }
    inkInspector_->setInspection(inspection, inventory, display, profileLimit);
    inkInspectorSlot_->show();
}

QString ObjectPropertiesPanel::emptyText() const { return emptyLabel_->text(); }

QString ObjectPropertiesPanel::detailsText() const {
    QStringList parts;
    const QLabel* labels[] = {
        xValue_, yValue_, widthValue_, heightValue_, boundsValue_,
        fillStatus_, fillSpace_, fillComponents_,
        strokeStatus_, strokeSpace_, strokeComponents_, strokeWidth_,
        fillOverprint_, strokeOverprint_, sharedOpm_, opacity_, blendMode_,
        imagePixels_, imagePpiX_, imagePpiY_, imageSpace_, imageBits_};
    for (const QLabel* label : labels) {
        if (!label || label->text().isEmpty() || label->text() == QStringLiteral("—")) continue;
        if (!label->isVisibleTo(this)) continue;
        parts << label->text();
    }
    return parts.join(QStringLiteral("; "));
}

int ObjectPropertiesPanel::unitIndex() const { return units_->currentIndex(); }

void ObjectPropertiesPanel::setUnitIndex(int index) {
    if (index >= 0 && index < units_->count()) units_->setCurrentIndex(index);
}

void ObjectPropertiesPanel::setSummary(const pdffix::ObjectPropertySummary& summary,
                                       const pdffix::CmykDisplayTransform* display) {
    summary_ = summary;
    display_ = display;
    valid_ = summary.count > 0;
    if (!valid_) {
        clear();
        return;
    }
    emptyLabel_->setVisible(false);
    scroll_->setVisible(true);
    clearButton_->setVisible(true);
    clearButton_->setEnabled(true);
    refresh();
}

void ObjectPropertiesPanel::refresh() {
    if (!valid_) return;
    const auto& s = summary_;

    QStringList types;
    for (auto kind : s.types) types << kindText(kind);
    summaryLabel_->setText(tr("%1 selected · %2").arg(s.count).arg(types.join(tr(", "))));

    const double scale = units_->currentIndex() == 0 ? 25.4 / 72.0
                         : units_->currentIndex() == 2 ? 1.0 / 72.0
                                                       : 1.0;
    const QString unit = units_->currentText();
    auto coordinate = [scale, &unit](float value) {
        return QStringLiteral("%1 %2").arg(QString::number(value * scale, 'f', 2), unit);
    };
    // Geometry is always Known for a successfully aggregated non-empty selection.
    xValue_->setText(coordinate(s.x0));
    yValue_->setText(coordinate(s.y0));
    widthValue_->setText(coordinate(s.x1 - s.x0));
    heightValue_->setText(coordinate(s.y1 - s.y0));
    boundsValue_->setText(s.selectionBounds ? tr("Combined selection") : tr("Paint bounds"));
    boundsValue_->setToolTip(tr(
        "Combined clipped scanner paint bounds. Not a shared editable object size."));
    xValue_->setToolTip(tr("Approximate clipped scanner paint bound from the rotated CropBox."));
    xValue_->setAccessibleDescription(xValue_->toolTip());

    fillStatus_->setText(colorStatus(s.fill));
    fillSpace_->setText(colorSpace(s.fill));
    fillComponents_->setText(colorComponents(s.fill));
    fillComponents_->setToolTip(
        s.fill.state == pdffix::PropertyState::Known
            ? tr("Original colour components; not derived from a display colour.")
            : tr("No single original colour component value applies."));
    fillComponents_->setAccessibleDescription(fillComponents_->toolTip());
    setSwatch(fillSwatch_, s.fill, display_);

    strokeStatus_->setText(colorStatus(s.stroke));
    strokeSpace_->setText(colorSpace(s.stroke));
    strokeComponents_->setText(colorComponents(s.stroke));
    strokeComponents_->setToolTip(
        s.stroke.state == pdffix::PropertyState::Known
            ? tr("Original colour components; never inferred from the fill.")
            : tr("No single original stroke component value applies."));
    strokeComponents_->setAccessibleDescription(strokeComponents_->toolTip());
    const QString widthText = stateOr(
        s.strokeWidthPt,
        QStringLiteral("%1 %2").arg(QString::number(s.strokeWidthPt.value * scale, 'f', 2),
                                    unit));
    strokeWidth_->setText(widthText);
    setSwatch(strokeSwatch_, s.stroke, display_);

    auto onOff = [](const pdffix::Property<bool>& p) {
        return stateOr(p, p.value ? tr("On") : tr("Off"));
    };
    fillOverprint_->setText(onOff(s.fillOverprint));
    strokeOverprint_->setText(onOff(s.strokeOverprint));
    sharedOpm_->setText(stateOr(s.sharedOpm, QString::number(s.sharedOpm.value)));
    fillOverprint_->setToolTip(tr(
        "Effective fill overprint observed at the fill paint callback."));
    strokeOverprint_->setToolTip(tr(
        "Effective stroke overprint observed at the stroke paint callback."));
    sharedOpm_->setToolTip(tr(
        "Shared overprint mode observed at the paint callback. Not split by channel."));

    opacity_->setText(stateOr(
        s.opacity,
        QStringLiteral("%1%").arg(QString::number(s.opacity.value * 100.0, 'f', 1))));
    blendMode_->setText(stateOr(s.blendMode, QString::fromStdString(s.blendMode.value)));
    blendMode_->setToolTip(tr(
        "Blend mode is shown only when available; it remains Unknown where the scanner "
        "does not establish an effective value."));

    const bool showImage = hasImageMetadata(s);
    imageSection_->setVisible(showImage);
    if (showImage) {
        imagePixels_->setText(
            s.imageWidthPx.state == pdffix::PropertyState::Known &&
                    s.imageHeightPx.state == pdffix::PropertyState::Known
                ? tr("%1 × %2 px").arg(s.imageWidthPx.value).arg(s.imageHeightPx.value)
                : stateText(s.imageWidthPx.state == s.imageHeightPx.state
                                ? s.imageWidthPx.state
                                : pdffix::PropertyState::Mixed));
        imagePpiX_->setText(stateOr(
            s.imagePpiX, QStringLiteral("%1 ppi").arg(QString::number(s.imagePpiX.value, 'f', 1))));
        imagePpiY_->setText(stateOr(
            s.imagePpiY, QStringLiteral("%1 ppi").arg(QString::number(s.imagePpiY.value, 'f', 1))));
        imageSpace_->setText(stateOr(s.imageColorspace,
                                     QString::fromStdString(s.imageColorspace.value)));
        imageBits_->setText(stateOr(
            s.imageBitsPerComponent,
            QStringLiteral("%1 bit").arg(s.imageBitsPerComponent.value)));
    }

    // Fill/stroke sections remain visible even when not applicable so the
    // read-only state is explicit and the panel never reshapes for selection.
    fillSection_->setVisible(true);
    strokeSection_->setVisible(true);

    const QString details = detailsText();
    setAccessibleDescription(summaryLabel_->text() + QStringLiteral(". ") + details);
}
}  // namespace librexpress::ui
