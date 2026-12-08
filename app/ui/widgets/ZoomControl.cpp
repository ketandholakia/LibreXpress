#include "ui/widgets/ZoomControl.h"

#include "ui/icons/IconProvider.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace librexpress::ui {

ZoomControl::ZoomControl(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("zoomControl"));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);

    auto makeButton = [&](const QString& objName, const QString& iconId, const QString& tip,
                          const QString& accName) {
        auto* btn = new QToolButton(this);
        btn->setObjectName(objName);
        btn->setProperty("lxZoomButton", true);
        btn->setIcon(IconProvider::instance().icon(iconId));
        btn->setIconSize(QSize(14, 14));
        btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
        btn->setAutoRaise(true);
        btn->setFocusPolicy(Qt::StrongFocus);
        btn->setToolTip(tip);
        btn->setAccessibleName(accName);
        layout->addWidget(btn);
        return btn;
    };

    zoomOutButton_ = makeButton(QStringLiteral("zoomOutButton"), QStringLiteral("zoom-out"),
                                tr("Zoom out (Ctrl+-)"), tr("Zoom out"));

    zoomSlider_ = new QSlider(Qt::Horizontal, this);
    zoomSlider_->setObjectName(QStringLiteral("zoomSlider"));
    zoomSlider_->setProperty("lxZoomSlider", true);
    zoomSlider_->setRange(0, kSliderMax);
    zoomSlider_->setFixedWidth(64);
    zoomSlider_->setFocusPolicy(Qt::StrongFocus);
    zoomSlider_->setToolTip(tr("Display zoom (logarithmic 1% to 6400%)"));
    zoomSlider_->setAccessibleName(tr("Zoom level"));
    layout->addWidget(zoomSlider_);

    zoomInButton_ = makeButton(QStringLiteral("zoomInButton"), QStringLiteral("zoom-in"),
                               tr("Zoom in (Ctrl+=)"), tr("Zoom in"));

    zoomCombo_ = new QComboBox(this);
    zoomCombo_->setObjectName(QStringLiteral("zoomCombo"));
    zoomCombo_->setEditable(true);
    zoomCombo_->setInsertPolicy(QComboBox::NoInsert);
    zoomCombo_->setFixedWidth(74);
    zoomCombo_->setFocusPolicy(Qt::StrongFocus);
    zoomCombo_->setAccessibleName(tr("Zoom percentage"));
    zoomCombo_->setToolTip(
        tr("Display zoom percentage (1%–6400%). Press Enter to apply or pick a preset."));
    for (int pct : {25, 50, 75, 100, 150, 200, 400, 800}) {
        zoomCombo_->addItem(QStringLiteral("%1%").arg(pct), pct / 100.0);
    }
    if (QLineEdit* edit = zoomCombo_->lineEdit()) {
        edit->setAlignment(Qt::AlignRight);
        edit->setAccessibleName(tr("Zoom percentage input"));
        connect(edit, &QLineEdit::returnPressed, this, &ZoomControl::commitEditedText);
        connect(edit, &QLineEdit::editingFinished, this, &ZoomControl::commitEditedText);
    }
    layout->addWidget(zoomCombo_);

    fitWindowButton_ = makeButton(QStringLiteral("zoomFitButton"), QStringLiteral("maximize-2"),
                                  tr("Fit to window (Ctrl+0)"), tr("Fit to window"));
    fitWidthButton_ =
        makeButton(QStringLiteral("zoomFitWidthButton"), QStringLiteral("move-horizontal"),
                   tr("Fit page width"), tr("Fit width"));
    actualSizeButton_ =
        makeButton(QStringLiteral("zoomActualButton"), QStringLiteral("scan-search"),
                   tr("Actual pixels 1:1 raster scale (Ctrl+1)"), tr("Actual pixels"));

    connect(zoomOutButton_, &QToolButton::clicked, this, &ZoomControl::zoomOutRequested);
    connect(zoomInButton_, &QToolButton::clicked, this, &ZoomControl::zoomInRequested);
    connect(fitWindowButton_, &QToolButton::clicked, this, &ZoomControl::fitToWindowRequested);
    connect(fitWidthButton_, &QToolButton::clicked, this, &ZoomControl::fitToWidthRequested);
    connect(actualSizeButton_, &QToolButton::clicked, this, &ZoomControl::actualSizeRequested);

    connect(zoomSlider_, &QSlider::valueChanged, this, [this](int value) {
        if (syncing_ || !enabled_) return;
        const double next = sliderToScale(value);
        currentScale_ = next;
        syncing_ = true;
        {
            QSignalBlocker b(zoomCombo_);
            zoomCombo_->setEditText(formatZoomPercent(next));
        }
        syncing_ = false;
        emit zoomRequested(next);
    });

    connect(zoomCombo_, &QComboBox::activated, this, [this](int index) {
        if (syncing_ || !enabled_ || index < 0) return;
        const QVariant v = zoomCombo_->itemData(index);
        if (!v.isValid()) return;
        const double target = std::clamp(v.toDouble(), kMinScale, kMaxScale);
        if (std::fabs(target - currentScale_) < 1e-6) {
            syncDisplay();
            return;
        }
        currentScale_ = target;
        syncDisplay();
        emit zoomRequested(target);
    });

    connect(&IconProvider::instance(), &IconProvider::iconsInvalidated, this, [this]() {
        update();
    });

    syncDisplay();
    setControlsEnabled(false);
}

void ZoomControl::setZoomScale(double scale) {
    if (!std::isfinite(scale)) return;
    currentScale_ = std::clamp(scale, kMinScale, kMaxScale);
    syncDisplay();
}

void ZoomControl::setControlsEnabled(bool enabled) {
    enabled_ = enabled;
    zoomOutButton_->setEnabled(enabled);
    zoomSlider_->setEnabled(enabled);
    zoomInButton_->setEnabled(enabled);
    zoomCombo_->setEnabled(enabled);
    fitWindowButton_->setEnabled(enabled);
    fitWidthButton_->setEnabled(enabled);
    actualSizeButton_->setEnabled(enabled);
}

bool ZoomControl::parseZoomPercent(const QString& text, double* outScale) {
    QString cleaned = text.trimmed();
    if (cleaned.endsWith(QLatin1Char('%'))) cleaned.chop(1);
    cleaned = cleaned.trimmed();
    if (cleaned.isEmpty()) return false;
    bool ok = false;
    const double pct = cleaned.toDouble(&ok);
    if (!ok || !std::isfinite(pct) || pct <= 0.0) return false;
    if (outScale) {
        *outScale = std::clamp(pct / 100.0, kMinScale, kMaxScale);
    }
    return true;
}

QString ZoomControl::formatZoomPercent(double scale) {
    const double clamped = std::clamp(scale, kMinScale, kMaxScale);
    const long pct = std::max(1L, std::lround(clamped * 100.0));
    return QStringLiteral("%1%").arg(pct);
}

int ZoomControl::scaleToSlider(double scale) {
    const double clamped = std::clamp(scale, kMinScale, kMaxScale);
    const double ratio = std::log(clamped / kMinScale) / std::log(kMaxScale / kMinScale);
    return std::clamp(static_cast<int>(std::lround(ratio * kSliderMax)), 0, kSliderMax);
}

double ZoomControl::sliderToScale(int sliderPos) {
    const int clamped = std::clamp(sliderPos, 0, kSliderMax);
    const double t = static_cast<double>(clamped) / kSliderMax;
    return std::clamp(kMinScale * std::pow(kMaxScale / kMinScale, t), kMinScale, kMaxScale);
}

void ZoomControl::commitEditedText() {
    if (syncing_ || !enabled_) return;
    double parsed = 1.0;
    if (!parseZoomPercent(zoomCombo_->currentText(), &parsed)) {
        syncDisplay();  // reject invalid input cleanly and restore authoritative zoom
        return;
    }
    if (std::fabs(parsed - currentScale_) < 1e-6) {
        syncDisplay();
        return;
    }
    currentScale_ = parsed;
    syncDisplay();
    emit zoomRequested(parsed);
}

void ZoomControl::syncDisplay() {
    syncing_ = true;
    {
        QSignalBlocker sb(zoomSlider_);
        zoomSlider_->setValue(scaleToSlider(currentScale_));
    }
    {
        QSignalBlocker cb(zoomCombo_);
        zoomCombo_->setEditText(formatZoomPercent(currentScale_));
    }
    syncing_ = false;
}

}  // namespace librexpress::ui
