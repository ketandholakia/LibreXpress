#include "ui/dialogs/CropPagesDialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace librexpress::ui {

namespace {
constexpr double kPtPerInch = 72.0;
constexpr double kMmPerInch = 25.4;
constexpr double kBoxTolPt = 0.025;
}  // namespace

// ---------------------------------------------------------------------------
// CropPagesPreview
// ---------------------------------------------------------------------------

CropPagesPreview::CropPagesPreview(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("cropPreview"));
    setMinimumSize(200, 180);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void CropPagesPreview::setPage(const QImage& image, const QSizeF& pageSizePt) {
    page_ = image;
    pageSizePt_ = pageSizePt;
    update();
}

void CropPagesPreview::setMarginsPt(double leftPt, double topPt, double rightPt, double bottomPt, bool valid) {
    leftPt_ = leftPt;
    topPt_ = topPt;
    rightPt_ = rightPt;
    bottomPt_ = bottomPt;
    valid_ = valid;
    update();
}

void CropPagesPreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), palette().color(QPalette::Window));

    const double pageW = pageSizePt_.width();
    const double pageH = pageSizePt_.height();
    if (pageW <= 0.0 || pageH <= 0.0) {
        p.setPen(palette().color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter, tr("No preview available"));
        return;
    }

    const QRectF bounds = QRectF(rect()).adjusted(14, 14, -14, -14);
    const double scale = std::min(bounds.width() / pageW, bounds.height() / pageH);
    const double drawW = pageW * scale;
    const double drawH = pageH * scale;
    const QRectF pageRect(bounds.center().x() - drawW / 2.0,
                          bounds.center().y() - drawH / 2.0,
                          drawW, drawH);

    // Paper background and border.
    p.fillRect(pageRect, Qt::white);
    if (!page_.isNull()) {
        p.drawImage(pageRect, page_);
    }

    // Proposed CropBox rectangle inside pageRect.
    const double cx0 = pageRect.left() + leftPt_ * scale;
    const double cy0 = pageRect.top() + topPt_ * scale;
    const double cx1 = pageRect.right() - rightPt_ * scale;
    const double cy1 = pageRect.bottom() - bottomPt_ * scale;
    const QRectF cropRect(QPointF(cx0, cy0), QPointF(cx1, cy1));

    // Light translucent mask over cropped-out areas when valid.
    if (valid_ && cropRect.width() > 0.0 && cropRect.height() > 0.0) {
        const QRectF clipped = cropRect.intersected(pageRect);
        p.save();
        QPainterPath outer;
        outer.addRect(pageRect);
        QPainterPath inner;
        inner.addRect(clipped);
        p.fillPath(outer.subtracted(inner), QColor(200, 40, 40, 55));
        p.restore();
    }

    // Original page border (blue, like Acrobat's reference outline).
    p.setPen(QPen(QColor(30, 80, 180), 1.25));
    p.setBrush(Qt::NoBrush);
    p.drawRect(pageRect);

    // Proposed crop rectangle outline.
    QPen cropPen(valid_ ? QColor(20, 20, 20) : QColor(200, 30, 30), 1.5,
                 valid_ ? Qt::SolidLine : Qt::DashLine);
    p.setPen(cropPen);
    p.drawRect(cropRect.normalized());
}

// ---------------------------------------------------------------------------
// CropPagesDialog
// ---------------------------------------------------------------------------

CropPagesDialog::CropPagesDialog(int pageCount,
                                 int initialPageIndex,
                                 const std::vector<pdffix::PageGeometry>& pageGeometries,
                                 PagePreviewProvider previewProvider,
                                 bool allowInPlace,
                                 QWidget* parent)
    : QDialog(parent),
      pageCount_(std::max(1, pageCount)),
      geometries_(pageGeometries),
      previewProvider_(std::move(previewProvider)) {
    setObjectName(QStringLiteral("cropPagesDialog"));
    setWindowTitle(tr("Crop Pages"));
    setMinimumWidth(640);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(10);

    // --- Top group: Page Boxes (Units + Margin Controls | Preview) ----------
    auto* boxesGroup = new QGroupBox(tr("Page Boxes"), this);
    auto* boxesLayout = new QHBoxLayout(boxesGroup);
    boxesLayout->setSpacing(14);

    // Left column
    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(8);

    auto* unitRow = new QHBoxLayout();
    unitRow->addWidget(new QLabel(tr("Units:"), boxesGroup));
    unitCombo_ = new QComboBox(boxesGroup);
    unitCombo_->setObjectName(QStringLiteral("cropUnitCombo"));
    unitCombo_->addItem(tr("Millimetres"), static_cast<int>(Unit::Millimetres));
    unitCombo_->addItem(tr("Inches"), static_cast<int>(Unit::Inches));
    unitCombo_->setCurrentIndex(0);  // Default: mm (matches editPageBoxes())
    unitRow->addWidget(unitCombo_, 1);
    leftCol->addLayout(unitRow);

    auto* marginGroup = new QGroupBox(tr("Margin Controls"), boxesGroup);
    auto* marginLayout = new QVBoxLayout(marginGroup);
    marginLayout->setSpacing(6);

    auto* form = new QFormLayout();
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(6);

    applyToBoxCombo_ = new QComboBox(marginGroup);
    applyToBoxCombo_->setObjectName(QStringLiteral("cropApplyToBoxCombo"));
    applyToBoxCombo_->addItem(tr("CropBox"));
    applyToBoxCombo_->setEnabled(false);  // Stage 1: CropBox only
    applyToBoxCombo_->setToolTip(tr("Stage 1 edits CropBox only. Use Edit page boxes... for Trim, Bleed, or Art boxes."));
    form->addRow(tr("Apply to:"), applyToBoxCombo_);

    auto makeMarginSpin = [&](const QString& objName) {
        auto* spin = new QDoubleSpinBox(marginGroup);
        spin->setObjectName(objName);
        spin->setRange(-10000.0, 10000.0);
        spin->setDecimals(3);
        spin->setSingleStep(1.0);
        spin->setSuffix(unitSuffix(currentUnit_));
        spin->setValue(0.0);
        return spin;
    };

    topSpin_ = makeMarginSpin(QStringLiteral("cropTopSpin"));
    bottomSpin_ = makeMarginSpin(QStringLiteral("cropBottomSpin"));
    leftSpin_ = makeMarginSpin(QStringLiteral("cropLeftSpin"));
    rightSpin_ = makeMarginSpin(QStringLiteral("cropRightSpin"));

    form->addRow(tr("Top:"), topSpin_);
    form->addRow(tr("Bottom:"), bottomSpin_);
    form->addRow(tr("Left:"), leftSpin_);
    form->addRow(tr("Right:"), rightSpin_);
    marginLayout->addLayout(form);

    constrainCheck_ = new QCheckBox(tr("Constrain Proportions"), marginGroup);
    constrainCheck_->setObjectName(QStringLiteral("cropConstrainCheck"));
    marginLayout->addWidget(constrainCheck_);

    auto* marginButtons = new QHBoxLayout();
    zeroButton_ = new QPushButton(tr("Set To Zero"), marginGroup);
    zeroButton_->setObjectName(QStringLiteral("cropSetZeroButton"));
    revertButton_ = new QPushButton(tr("Revert To Selection"), marginGroup);
    revertButton_->setObjectName(QStringLiteral("cropRevertButton"));
    marginButtons->addWidget(zeroButton_);
    marginButtons->addWidget(revertButton_);
    marginLayout->addLayout(marginButtons);

    leftCol->addWidget(marginGroup);
    leftCol->addStretch(1);
    boxesLayout->addLayout(leftCol, 0);

    // Right column: preview + cropped page size
    auto* rightCol = new QVBoxLayout();
    rightCol->setSpacing(6);
    preview_ = new CropPagesPreview(boxesGroup);
    rightCol->addWidget(preview_, 1);

    sizeLabel_ = new QLabel(boxesGroup);
    sizeLabel_->setObjectName(QStringLiteral("cropSizeLabel"));
    sizeLabel_->setAlignment(Qt::AlignCenter);
    rightCol->addWidget(sizeLabel_);
    boxesLayout->addLayout(rightCol, 1);

    root->addWidget(boxesGroup, 1);

    // --- Bottom section: Page Range ----------------------------------------
    auto* rangeGroup = new QGroupBox(tr("Page Range"), this);
    auto* rangeGrid = new QGridLayout(rangeGroup);
    rangeGrid->setHorizontalSpacing(10);
    rangeGrid->setVerticalSpacing(6);

    allPagesRadio_ = new QRadioButton(tr("All"), rangeGroup);
    allPagesRadio_->setObjectName(QStringLiteral("cropAllPagesRadio"));
    allPagesRadio_->setChecked(true);
    rangeGrid->addWidget(allPagesRadio_, 0, 0, 1, 4);

    rangePagesRadio_ = new QRadioButton(tr("From:"), rangeGroup);
    rangePagesRadio_->setObjectName(QStringLiteral("cropRangePagesRadio"));
    rangeGrid->addWidget(rangePagesRadio_, 1, 0);

    const int init1Based = std::clamp(initialPageIndex + 1, 1, pageCount_);
    fromSpin_ = new QSpinBox(rangeGroup);
    fromSpin_->setObjectName(QStringLiteral("cropFromSpin"));
    fromSpin_->setRange(1, pageCount_);
    fromSpin_->setValue(init1Based);
    rangeGrid->addWidget(fromSpin_, 1, 1);

    rangeGrid->addWidget(new QLabel(tr("To:"), rangeGroup), 1, 2);
    toSpin_ = new QSpinBox(rangeGroup);
    toSpin_->setObjectName(QStringLiteral("cropToSpin"));
    toSpin_->setRange(1, pageCount_);
    toSpin_->setValue(init1Based);
    rangeGrid->addWidget(toSpin_, 1, 3);

    rangeGrid->addWidget(new QLabel(tr("of %1").arg(pageCount_), rangeGroup), 1, 4);

    rangeGrid->addWidget(new QLabel(tr("Apply to:"), rangeGroup), 2, 0);
    evenOddCombo_ = new QComboBox(rangeGroup);
    evenOddCombo_->setObjectName(QStringLiteral("cropEvenOddCombo"));
    evenOddCombo_->addItem(tr("Even and Odd Pages"), static_cast<int>(EvenOdd::EvenAndOdd));
    evenOddCombo_->addItem(tr("Even Pages Only"), static_cast<int>(EvenOdd::EvenOnly));
    evenOddCombo_->addItem(tr("Odd Pages Only"), static_cast<int>(EvenOdd::OddOnly));
    rangeGrid->addWidget(evenOddCombo_, 2, 1, 1, 3);

    rangeGrid->setColumnStretch(5, 1);
    root->addWidget(rangeGroup);

    // --- Validation message ------------------------------------------------
    errorLabel_ = new QLabel(this);
    errorLabel_->setObjectName(QStringLiteral("cropErrorLabel"));
    errorLabel_->setWordWrap(true);
    errorLabel_->setStyleSheet(QStringLiteral("color: #c62828; font-weight: 500;"));
    errorLabel_->hide();
    root->addWidget(errorLabel_);

    // --- Save target choice (matches editPageBoxes()) ----------------------
    if (allowInPlace) {
        auto* targetRow = new QHBoxLayout();
        targetRow->addWidget(new QLabel(tr("Save:"), this));
        updateThisFileRadio_ = new QRadioButton(tr("Update this file (keeps original backup)"), this);
        updateThisFileRadio_->setObjectName(QStringLiteral("cropUpdateThisFileRadio"));
        saveNewFileRadio_ = new QRadioButton(tr("Save as a new PDF..."), this);
        saveNewFileRadio_->setObjectName(QStringLiteral("cropSaveNewFileRadio"));
        updateThisFileRadio_->setChecked(true);
        auto* targetGroup = new QButtonGroup(this);
        targetGroup->addButton(updateThisFileRadio_);
        targetGroup->addButton(saveNewFileRadio_);
        targetRow->addWidget(updateThisFileRadio_);
        targetRow->addWidget(saveNewFileRadio_);
        targetRow->addStretch(1);
        root->addLayout(targetRow);
    }

    // --- OK / Cancel buttons -----------------------------------------------
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    okButton_ = buttons->button(QDialogButtonBox::Ok);
    okButton_->setObjectName(QStringLiteral("cropOkButton"));
    cancelButton_ = buttons->button(QDialogButtonBox::Cancel);
    cancelButton_->setObjectName(QStringLiteral("cropCancelButton"));
    root->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // --- Wiring ------------------------------------------------------------
    connect(unitCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &CropPagesDialog::onUnitChanged);
    connect(topSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double v) { onMarginChanged(0, v); });
    connect(bottomSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double v) { onMarginChanged(1, v); });
    connect(leftSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double v) { onMarginChanged(2, v); });
    connect(rightSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double v) { onMarginChanged(3, v); });
    connect(constrainCheck_, &QCheckBox::toggled, this, &CropPagesDialog::onConstrainToggled);
    connect(zeroButton_, &QPushButton::clicked, this, &CropPagesDialog::onSetToZero);
    connect(revertButton_, &QPushButton::clicked, this, &CropPagesDialog::onRevertToSelection);

    connect(allPagesRadio_, &QRadioButton::toggled, this, &CropPagesDialog::onRangeChanged);
    connect(rangePagesRadio_, &QRadioButton::toggled, this, &CropPagesDialog::onRangeChanged);
    connect(fromSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &CropPagesDialog::onRangeChanged);
    connect(toSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &CropPagesDialog::onRangeChanged);
    connect(evenOddCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &CropPagesDialog::onRangeChanged);

    onRangeChanged();
}

double CropPagesDialog::ptToUnit(double pt, Unit u) {
    return u == Unit::Inches ? pt / kPtPerInch : pt * kMmPerInch / kPtPerInch;
}

double CropPagesDialog::unitToPt(double val, Unit u) {
    return u == Unit::Inches ? val * kPtPerInch : val * kPtPerInch / kMmPerInch;
}

QString CropPagesDialog::unitSuffix(Unit u) {
    return u == Unit::Inches ? tr(" in") : tr(" mm");
}

CropPagesDialog::Unit CropPagesDialog::unit() const {
    return currentUnit_;
}

CropPagesDialog::MarginsPt CropPagesDialog::marginsPt() const {
    MarginsPt m;
    m.top = unitToPt(topSpin_->value(), currentUnit_);
    m.bottom = unitToPt(bottomSpin_->value(), currentUnit_);
    m.left = unitToPt(leftSpin_->value(), currentUnit_);
    m.right = unitToPt(rightSpin_->value(), currentUnit_);
    return m;
}

std::vector<int> CropPagesDialog::selectedPageIndices() const {
    const int from1 = allPagesRadio_->isChecked() ? 1 : fromSpin_->value();
    const int to1 = allPagesRadio_->isChecked() ? pageCount_ : toSpin_->value();
    const auto filter = static_cast<EvenOdd>(evenOddCombo_->currentData().toInt());
    std::vector<int> out;
    if (from1 < 1 || to1 > pageCount_ || from1 > to1) return out;
    for (int p1 = from1; p1 <= to1; ++p1) {
        if (filter == EvenOdd::EvenOnly && (p1 % 2) != 0) continue;
        if (filter == EvenOdd::OddOnly && (p1 % 2) == 0) continue;
        out.push_back(p1 - 1);
    }
    return out;
}

int CropPagesDialog::firstSelectedPageIndex() const {
    const auto pages = selectedPageIndices();
    return pages.empty() ? -1 : pages.front();
}

QString CropPagesDialog::validationMessage() const {
    return errorLabel_ ? errorLabel_->text() : QString();
}

CropPagesDialog::Result CropPagesDialog::result() const {
    Result r;
    r.marginsPt = marginsPt();
    r.targetPages = selectedPageIndices();
    r.updateThisFile = updateThisFileRadio_ ? updateThisFileRadio_->isChecked() : false;
    return r;
}

void CropPagesDialog::onUnitChanged(int index) {
    const auto newUnit = static_cast<Unit>(unitCombo_->itemData(index).toInt());
    if (newUnit == currentUnit_) return;
    const MarginsPt m = marginsPt();
    currentUnit_ = newUnit;
    const int decimals = currentUnit_ == Unit::Inches ? 4 : 3;
    const double step = currentUnit_ == Unit::Inches ? 0.1 : 1.0;
    const QString suffix = unitSuffix(currentUnit_);
    updatingMargins_ = true;
    QDoubleSpinBox* spins[4] = {topSpin_, bottomSpin_, leftSpin_, rightSpin_};
    const double vals[4] = {m.top, m.bottom, m.left, m.right};
    for (int i = 0; i < 4; ++i) {
        QSignalBlocker b(spins[i]);
        spins[i]->setDecimals(decimals);
        spins[i]->setSingleStep(step);
        spins[i]->setSuffix(suffix);
        spins[i]->setValue(ptToUnit(vals[i], currentUnit_));
    }
    updatingMargins_ = false;
    revalidate();
}

void CropPagesDialog::onMarginChanged(int changedIndex, double newValue) {
    if (updatingMargins_) return;
    if (constrainCheck_->isChecked()) {
        // Keep the proportions between the four margins: scale the other three by the same factor.
        // If the edited margin was zero there is no ratio to keep, so all four take the new value.
        const double oldValue = marginSnapshot_[changedIndex];
        const double factor = oldValue > 0.0 ? newValue / oldValue : 0.0;
        QDoubleSpinBox* spins[4] = {topSpin_, bottomSpin_, leftSpin_, rightSpin_};
        updatingMargins_ = true;
        for (int i = 0; i < 4; ++i) {
            if (i == changedIndex) continue;
            const double target = oldValue > 0.0 ? marginSnapshot_[i] * factor : newValue;
            QSignalBlocker b(spins[i]);
            spins[i]->setValue(target);
        }
        updatingMargins_ = false;
    }
    revalidate();
}

void CropPagesDialog::onConstrainToggled(bool checked) {
    // Turning the lock on keeps the current proportions; the values themselves do not change.
    Q_UNUSED(checked);
    revalidate();
}

void CropPagesDialog::onSetToZero() {
    updatingMargins_ = true;
    QDoubleSpinBox* spins[4] = {topSpin_, bottomSpin_, leftSpin_, rightSpin_};
    for (auto* s : spins) {
        QSignalBlocker b(s);
        s->setValue(0.0);
    }
    updatingMargins_ = false;
    revalidate();
}

void CropPagesDialog::onRevertToSelection() {
    updatingMargins_ = true;
    QDoubleSpinBox* spins[4] = {topSpin_, bottomSpin_, leftSpin_, rightSpin_};
    const double vals[4] = {
        initialMarginsPt_.top, initialMarginsPt_.bottom,
        initialMarginsPt_.left, initialMarginsPt_.right
    };
    for (int i = 0; i < 4; ++i) {
        QSignalBlocker b(spins[i]);
        spins[i]->setValue(ptToUnit(vals[i], currentUnit_));
    }
    updatingMargins_ = false;
    revalidate();
}

void CropPagesDialog::onRangeChanged() {
    const bool useRange = rangePagesRadio_->isChecked();
    fromSpin_->setEnabled(useRange);
    toSpin_->setEnabled(useRange);
    refreshPreview();
    revalidate();
}

void CropPagesDialog::refreshPreview() {
    const int first = firstSelectedPageIndex();
    if (first < 0) {
        lastPreviewPage_ = -1;
        preview_->setPage(QImage(), QSizeF());
        return;
    }
    if (first == lastPreviewPage_) return;
    lastPreviewPage_ = first;
    QSizeF pagePt;
    if (first < static_cast<int>(geometries_.size()) && geometries_[first].available) {
        pagePt = QSizeF(geometries_[first].cropWidthPt, geometries_[first].cropHeightPt);
    }
    QImage img = previewProvider_ ? previewProvider_(first) : QImage();
    preview_->setPage(img, pagePt);
}

void CropPagesDialog::revalidate() {
    QString err;
    const auto pages = selectedPageIndices();
    const MarginsPt m = marginsPt();

    if (!std::isfinite(m.top) || !std::isfinite(m.bottom) ||
        !std::isfinite(m.left) || !std::isfinite(m.right)) {
        err = tr("Margins must be finite numbers.");
    } else if (rangePagesRadio_->isChecked() &&
               (fromSpin_->value() < 1 || toSpin_->value() > pageCount_ ||
                fromSpin_->value() > toSpin_->value())) {
        err = tr("Page range must be between 1 and %1 with From \u2264 To.").arg(pageCount_);
    } else if (pages.empty()) {
        err = tr("The selected page range and even/odd filter match no pages.");
    } else {
        for (int idx : pages) {
            if (idx < 0 || idx >= static_cast<int>(geometries_.size()) || !geometries_[idx].available) {
                err = tr("Page geometry is unavailable for page %1.").arg(idx + 1);
                break;
            }
            const auto& g = geometries_[idx];
            const double x0 = m.left;
            const double y0 = m.top;
            const double x1 = g.cropWidthPt - m.right;
            const double y1 = g.cropHeightPt - m.bottom;
            if (x1 <= x0 || y1 <= y0) {
                err = tr("Crop margins leave no printable page area (page %1).").arg(idx + 1);
                break;
            }
            if (x0 < g.media[0] - kBoxTolPt || y0 < g.media[1] - kBoxTolPt ||
                x1 > g.media[2] + kBoxTolPt || y1 > g.media[3] + kBoxTolPt) {
                err = tr("CropBox falls outside the page's MediaBox (page %1).").arg(idx + 1);
                break;
            }
        }
    }

    valid_ = err.isEmpty();
    if (valid_) {
        errorLabel_->clear();
        errorLabel_->hide();
    } else {
        errorLabel_->setText(err);
        errorLabel_->show();
    }
    okButton_->setEnabled(valid_);

    // Record the margins as they now are, so the next edit can scale from them.
    QDoubleSpinBox* snapSpins[4] = {topSpin_, bottomSpin_, leftSpin_, rightSpin_};
    for (int i = 0; i < 4; ++i) marginSnapshot_[i] = snapSpins[i]->value();

    // Update preview and cropped page size readout using the first selected page.
    const int first = firstSelectedPageIndex();
    if (first >= 0 && first < static_cast<int>(geometries_.size()) && geometries_[first].available) {
        const auto& g = geometries_[first];
        const double wPt = g.cropWidthPt - m.left - m.right;
        const double hPt = g.cropHeightPt - m.top - m.bottom;
        const int decimals = currentUnit_ == Unit::Inches ? 3 : 2;
        const QString suffix = currentUnit_ == Unit::Inches ? tr("in") : tr("mm");
        sizeLabel_->setText(
            tr("Cropped page size: %1 \u00d7 %2 %3")
                .arg(ptToUnit(std::max(0.0, wPt), currentUnit_), 0, 'f', decimals)
                .arg(ptToUnit(std::max(0.0, hPt), currentUnit_), 0, 'f', decimals)
                .arg(suffix));
        preview_->setMarginsPt(m.left, m.top, m.right, m.bottom, valid_);
    } else {
        sizeLabel_->setText(tr("Cropped page size: \u2014"));
        preview_->setMarginsPt(0.0, 0.0, 0.0, 0.0, false);
    }
}

}  // namespace librexpress::ui
