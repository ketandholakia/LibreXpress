#include "ui/widgets/StatusInfoBar.h"

#include "ui/widgets/ZoomControl.h"

#include <QDir>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QResizeEvent>

#include <cmath>

namespace librexpress::ui {

StatusInfoBar::StatusInfoBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("statusInfoBar"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 1, 4, 1);
    layout->setSpacing(6);

    // Left: high-frequency cursor readout & temporary messages.
    // Horizontal size policy Ignored guarantees text updates NEVER trigger layout churn.
    readoutLabel_ = new QLabel(this);
    readoutLabel_->setObjectName(QStringLiteral("statusReadout"));
    readoutLabel_->setProperty("lxStatusSegment", true);
    readoutLabel_->setTextFormat(Qt::PlainText);
    readoutLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    readoutLabel_->setMinimumWidth(80);
    readoutLabel_->setAccessibleName(tr("Status and ink readout"));
    layout->addWidget(readoutLabel_, 1);

    // Preview warning banner (preserves exact QLabel#previewBanner selector & contrast).
    previewBanner_ = new QLabel(this);
    previewBanner_->setObjectName(QStringLiteral("previewBanner"));
    previewBanner_->setTextFormat(Qt::PlainText);
    previewBanner_->setAccessibleName(tr("Preview status"));
    previewBanner_->hide();
    layout->addWidget(previewBanner_);

    pageDivider_ = makeDivider();
    layout->addWidget(pageDivider_);
    pageLabel_ = new QLabel(this);
    pageLabel_->setObjectName(QStringLiteral("statusPage"));
    pageLabel_->setProperty("lxStatusSegment", true);
    pageLabel_->setTextFormat(Qt::PlainText);
    pageLabel_->setAccessibleName(tr("Page count"));
    layout->addWidget(pageLabel_);

    dimsDivider_ = makeDivider();
    layout->addWidget(dimsDivider_);
    dimsLabel_ = new QLabel(this);
    dimsLabel_->setObjectName(QStringLiteral("statusDims"));
    dimsLabel_->setProperty("lxStatusMuted", true);
    dimsLabel_->setTextFormat(Qt::PlainText);
    dimsLabel_->setAccessibleName(tr("Page dimensions"));
    layout->addWidget(dimsLabel_);

    cmykDivider_ = makeDivider();
    layout->addWidget(cmykDivider_);
    cmykLabel_ = new QLabel(this);
    cmykLabel_->setObjectName(QStringLiteral("statusCmykProof"));
    cmykLabel_->setProperty("lxStatusChip", true);
    cmykLabel_->setTextFormat(Qt::PlainText);
    cmykLabel_->setMaximumWidth(160);
    cmykLabel_->setAccessibleName(tr("CMYK display proof profile"));
    layout->addWidget(cmykLabel_);

    detailDivider_ = makeDivider();
    layout->addWidget(detailDivider_);
    detailLabel_ = new QLabel(this);
    detailLabel_->setObjectName(QStringLiteral("statusDetailPpi"));
    detailLabel_->setProperty("lxStatusMuted", true);
    detailLabel_->setTextFormat(Qt::PlainText);
    detailLabel_->setAccessibleName(tr("Detail raster resolution"));
    layout->addWidget(detailLabel_);

    layout->addWidget(makeDivider());

    zoomControl_ = new ZoomControl(this);
    layout->addWidget(zoomControl_);

    messageTimer_.setSingleShot(true);
    connect(&messageTimer_, &QTimer::timeout, this, &StatusInfoBar::clearMessage);

    clearDocumentInfo();
    setCmykDisplayProfile(QString(), QString(), true);
}

QFrame* StatusInfoBar::makeDivider() {
    auto* div = new QFrame(this);
    div->setProperty("lxStatusDivider", true);
    div->setFixedHeight(14);
    return div;
}

void StatusInfoBar::setReadout(const QString& text) {
    if (text == readoutText_) return;
    readoutText_ = text;
    if (tempMessage_.isEmpty()) {
        refreshReadoutDisplay();
    }
}

void StatusInfoBar::showMessage(const QString& text, int timeoutMs) {
    messageTimer_.stop();
    tempMessage_ = text;
    if (timeoutMs > 0 && !text.isEmpty()) {
        messageTimer_.start(timeoutMs);
    }
    refreshReadoutDisplay();
}

void StatusInfoBar::clearMessage() {
    messageTimer_.stop();
    if (tempMessage_.isEmpty()) return;
    tempMessage_.clear();
    refreshReadoutDisplay();
}

QString StatusInfoBar::currentDisplayMessage() const {
    return tempMessage_.isEmpty() ? readoutText_ : tempMessage_;
}

void StatusInfoBar::setDocumentInfo(const QString& fileName, int pageNumber1Based, int pageCount,
                                    double widthPt, double heightPt) {
    const bool valid = pageCount > 0;
    pageDivider_->setVisible(valid);
    pageLabel_->setVisible(valid);
    dimsDivider_->setVisible(valid && widthPt > 0.0 && heightPt > 0.0);
    dimsLabel_->setVisible(valid && widthPt > 0.0 && heightPt > 0.0);
    zoomControl_->setControlsEnabled(valid);

    if (!valid) {
        pageLabel_->clear();
        dimsLabel_->clear();
        setDetailPpi(0);
        return;
    }

    pageLabel_->setText(tr("Page %1 / %2").arg(pageNumber1Based).arg(pageCount));
    pageLabel_->setToolTip(fileName.isEmpty() ? pageLabel_->text()
                                              : tr("%1 — Page %2 of %3")
                                                    .arg(fileName)
                                                    .arg(pageNumber1Based)
                                                    .arg(pageCount));

    if (widthPt > 0.0 && heightPt > 0.0) {
        const double wMm = widthPt * 25.4 / 72.0;
        const double hMm = heightPt * 25.4 / 72.0;
        dimsLabel_->setText(QStringLiteral("%1 x %2 pt")
                                .arg(widthPt, 0, 'f', 1)
                                .arg(heightPt, 0, 'f', 1));
        dimsLabel_->setToolTip(tr("Page size: %1 x %2 pt (%3 x %4 mm)")
                                   .arg(widthPt, 0, 'f', 1)
                                   .arg(heightPt, 0, 'f', 1)
                                   .arg(wMm, 0, 'f', 1)
                                   .arg(hMm, 0, 'f', 1));
    }
}

void StatusInfoBar::clearDocumentInfo() {
    pageDivider_->hide();
    pageLabel_->hide();
    pageLabel_->clear();
    dimsDivider_->hide();
    dimsLabel_->hide();
    dimsLabel_->clear();
    setDetailPpi(0);
    setPreviewBanner(QString());
    zoomControl_->setControlsEnabled(false);
    setReadout(tr("No document"));
}

void StatusInfoBar::setCmykDisplayProfile(const QString& profileName, const QString& fullPath,
                                          bool isSimple) {
    if (isSimple || profileName.isEmpty()) {
        fullProofText_ = tr("Proof: simple");
        cmykLabel_->setToolTip(
            tr("CMYK display soft-proofing is off; process plate colors are approximate."));
    } else {
        fullProofText_ = tr("Proof: %1").arg(profileName);
        cmykLabel_->setToolTip(
            tr("CMYK display soft-proof profile (display only):\n%1")
                .arg(QDir::toNativeSeparators(fullPath)));
    }
    updateProofElision();
}

void StatusInfoBar::setPreviewBanner(const QString& text) {
    if (text.isEmpty()) {
        previewBanner_->hide();
        previewBanner_->clear();
        return;
    }
    previewBanner_->setText(text);
    previewBanner_->setToolTip(text);
    previewBanner_->show();
}

QString StatusInfoBar::previewBannerText() const { return previewBanner_->text(); }

bool StatusInfoBar::isPreviewBannerVisible() const { return previewBanner_->isVisible(); }

void StatusInfoBar::setPreviewState(bool showingAfter, bool liveEnabled) {
    if (!previewBanner_->isVisible()) return;
    const QString modeNote =
        showingAfter ? tr("Showing temporary After preview (original file unchanged).")
                     : tr("Showing original Before view.");
    const QString liveNote =
        liveEnabled ? tr("Live preview is enabled.") : tr("Live preview is off.");
    previewBanner_->setToolTip(modeNote + QLatin1Char(' ') + liveNote);
}

void StatusInfoBar::setDetailPpi(int ppi) {
    const bool show = ppi > 0;
    detailDivider_->setVisible(show);
    detailLabel_->setVisible(show);
    if (show) {
        detailLabel_->setText(tr("detail %1 ppi").arg(ppi));
        detailLabel_->setToolTip(
            tr("Sharp-zoom viewport region re-rendered at approximately %1 ppi").arg(ppi));
    } else {
        detailLabel_->clear();
    }
}

QString StatusInfoBar::pageInfoText() const { return pageLabel_->text(); }

QString StatusInfoBar::dimensionsText() const { return dimsLabel_->text(); }

QString StatusInfoBar::cmykProfileText() const { return fullProofText_; }

QString StatusInfoBar::detailText() const { return detailLabel_->text(); }

void StatusInfoBar::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    refreshReadoutDisplay();
    updateProofElision();
}

void StatusInfoBar::refreshReadoutDisplay() {
    const QString raw = currentDisplayMessage();
    const int avail = std::max(40, readoutLabel_->width() - 8);
    const QFontMetrics fm(readoutLabel_->font());
    const QString shown = fm.elidedText(raw, Qt::ElideRight, avail);
    if (readoutLabel_->text() != shown) {
        readoutLabel_->setText(shown);
    }
    if (readoutLabel_->toolTip() != raw) {
        readoutLabel_->setToolTip(raw);
    }
}

void StatusInfoBar::updateProofElision() {
    const int maxTextW = std::max(40, cmykLabel_->maximumWidth() - 14);
    const QFontMetrics fm(cmykLabel_->font());
    cmykLabel_->setText(fm.elidedText(fullProofText_, Qt::ElideRight, maxTextW));
}

}  // namespace librexpress::ui
