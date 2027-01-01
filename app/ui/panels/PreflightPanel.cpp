#include "ui/panels/PreflightPanel.h"

#include "ui/icons/IconProvider.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/CollapsibleSection.h"
#include "ui/widgets/SectionHeader.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace librexpress::ui {

namespace {

constexpr int kFindingSeverityRole = Qt::UserRole + 2;

QColor tokenSeverityColor(pdffix::Severity severity) {
    const auto& t = ThemeManager::instance().tokens();
    switch (severity) {
        case pdffix::Severity::Error:
            return t.error;
        case pdffix::Severity::Warning:
            return t.warning;
        default:
            return t.info;
    }
}

}  // namespace

PreflightPanel::PreflightPanel(QWidget* parent) : QWidget(parent) {
    setMinimumWidth(220);

    auto* rootLayout = new QVBoxLayout(this);
    const auto& t = ThemeManager::instance().tokens();
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(t.spaceSm);

    // --- 1. Limits & TAC (collapsible) --------------------------------------
    limitsSection_ = new CollapsibleSection(tr("Limits && TAC"), QStringLiteral("preflightLimits"),
                                            true, this);
    auto* limitsLayout = limitsSection_->contentLayout();

    tacCheck_ = new QCheckBox(tr("Highlight total ink above limit"), limitsSection_);
    tacCheck_->setObjectName(QStringLiteral("tacHighlight"));
    tacCheck_->setToolTip(tr("Highlight page areas whose total CMYK ink meets or exceeds the TAC limit"));
    limitsLayout->addWidget(tacCheck_);

    auto* form = new QFormLayout();
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(4);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

    tacSpin_ = new QDoubleSpinBox(limitsSection_);
    tacSpin_->setRange(100.0, 400.0);
    tacSpin_->setSingleStep(5.0);
    tacSpin_->setDecimals(0);
    tacSpin_->setValue(300.0);
    tacSpin_->setSuffix(QStringLiteral(" %"));
    tacSpin_->setAccessibleName(tr("Total ink coverage limit"));
    tacSpin_->setToolTip(tr("Maximum allowed total CMYK ink percentage"));
    form->addRow(tr("TAC limit"), tacSpin_);

    toleranceSpin_ = new QDoubleSpinBox(limitsSection_);
    toleranceSpin_->setRange(0.0, 10.0);
    toleranceSpin_->setSingleStep(0.1);
    toleranceSpin_->setDecimals(1);
    toleranceSpin_->setValue(0.5);
    toleranceSpin_->setSuffix(QStringLiteral(" %"));
    toleranceSpin_->setAccessibleName(tr("Color matching tolerance"));
    toleranceSpin_->setToolTip(tr("How close two colors must be for \"select same color\"."));
    form->addRow(tr("Color tolerance"), toleranceSpin_);

    lineSpin_ = new QDoubleSpinBox(limitsSection_);
    lineSpin_->setRange(0.0, 5.0);
    lineSpin_->setSingleStep(0.05);
    lineSpin_->setDecimals(2);
    lineSpin_->setValue(0.25);
    lineSpin_->setSuffix(QStringLiteral(" pt"));
    lineSpin_->setAccessibleName(tr("Minimum line width"));
    lineSpin_->setToolTip(tr("Minimum stroke width in points (0 pt hairlines always fail)"));
    form->addRow(tr("Min line width"), lineSpin_);

    // One control per existing profile threshold; the range matches the full Limits dialog.
    auto makePpiSpin = [this](int value, const QString& accessibleName, const QString& tip) {
        auto* spin = new QSpinBox(limitsSection_);
        spin->setRange(10, 2400);
        spin->setSingleStep(10);
        spin->setValue(value);
        spin->setSuffix(QStringLiteral(" ppi"));
        spin->setAccessibleName(accessibleName);
        spin->setToolTip(tip);
        return spin;
    };
    colorPpiSpin_ = makePpiSpin(300, tr("Minimum color image resolution"),
                                tr("Minimum effective resolution of color images, in pixels per inch"));
    grayPpiSpin_ = makePpiSpin(300, tr("Minimum grayscale image resolution"),
                               tr("Minimum effective resolution of grayscale images, in pixels per inch"));
    bitmapPpiSpin_ = makePpiSpin(600, tr("Minimum 1-bit image resolution"),
                                 tr("Minimum effective resolution of 1-bit (bitmap) images, in pixels per inch"));
    form->addRow(tr("Color images"), colorPpiSpin_);
    form->addRow(tr("Gray images"), grayPpiSpin_);
    form->addRow(tr("1-bit images"), bitmapPpiSpin_);

    bleedSpin_ = new QDoubleSpinBox(limitsSection_);
    bleedSpin_->setRange(0.0, 20.0);
    bleedSpin_->setSingleStep(0.5);
    bleedSpin_->setDecimals(1);
    bleedSpin_->setValue(3.0);
    bleedSpin_->setSuffix(QStringLiteral(" mm"));
    bleedSpin_->setAccessibleName(tr("Minimum bleed"));
    bleedSpin_->setToolTip(tr("Minimum bleed beyond the TrimBox. 0 turns the bleed checks off."));
    form->addRow(tr("Min bleed"), bleedSpin_);

    limitsLayout->addLayout(form);

    rgbCheck_ = new QCheckBox(tr("Flag RGB colors and images"), limitsSection_);
    rgbCheck_->setChecked(true);
    limitsLayout->addWidget(rgbCheck_);

    rootLayout->addWidget(limitsSection_);

    // --- 2. Findings header, summary & severity filter chips ----------------
    findingsHeader_ = new SectionHeader(tr("Findings"), this);
    rootLayout->addWidget(findingsHeader_);

    summaryLabel_ = new QLabel(tr("Open a PDF to run the checks."), this);
    summaryLabel_->setObjectName(QStringLiteral("preflightSummary"));
    summaryLabel_->setWordWrap(true);
    rootLayout->addWidget(summaryLabel_);

    filterRow_ = new QWidget(this);
    auto* filterLayout = new QHBoxLayout(filterRow_);
    filterLayout->setContentsMargins(0, 0, 0, 0);
    filterLayout->setSpacing(4);
    auto* filterGroup = new QButtonGroup(this);
    filterGroup->setExclusive(true);

    auto makeFilterChip = [&](const QString& objName, const QString& tip, const QString& accName,
                              SeverityFilter f) {
        auto* btn = new QToolButton(filterRow_);
        btn->setObjectName(objName);
        btn->setProperty("lxFilterChip", true);
        btn->setCheckable(true);
        btn->setFocusPolicy(Qt::StrongFocus);
        btn->setToolTip(tip);
        btn->setAccessibleName(accName);
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        filterGroup->addButton(btn);
        filterLayout->addWidget(btn);
        connect(btn, &QToolButton::clicked, this, [this, f]() { setSeverityFilter(f); });
        return btn;
    };

    filterAllButton_ = makeFilterChip(QStringLiteral("filterAll"), tr("Show all findings"),
                                      tr("Filter: all findings"), SeverityFilter::All);
    filterErrorsButton_ = makeFilterChip(QStringLiteral("filterErrors"), tr("Show errors only"),
                                         tr("Filter: errors only"), SeverityFilter::Error);
    filterWarningsButton_ = makeFilterChip(QStringLiteral("filterWarnings"), tr("Show warnings only"),
                                           tr("Filter: warnings only"), SeverityFilter::Warning);
    filterInfoButton_ = makeFilterChip(QStringLiteral("filterInfo"), tr("Show notes only"),
                                       tr("Filter: notes only"), SeverityFilter::Info);
    filterAllButton_->setChecked(true);
    rootLayout->addWidget(filterRow_);

    findingsTree_ = new QTreeWidget(this);
    findingsTree_->setObjectName(QStringLiteral("findingsTree"));
    findingsTree_->setHeaderHidden(true);
    findingsTree_->setRootIsDecorated(false);
    findingsTree_->setTextElideMode(Qt::ElideNone);
    findingsTree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    findingsTree_->header()->setStretchLastSection(false);
    findingsTree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    findingsTree_->setToolTip(tr("Double-click a finding to select the objects it refers to."));
    findingsTree_->setAccessibleName(tr("Preflight findings"));
    rootLayout->addWidget(findingsTree_, 1);

    emptyStateLabel_ = new QLabel(tr("Open a PDF to run preflight checks."), this);
    emptyStateLabel_->setProperty("lxPanelEmptyState", true);
    emptyStateLabel_->setWordWrap(true);
    emptyStateLabel_->setAlignment(Qt::AlignCenter);
    rootLayout->addWidget(emptyStateLabel_, 1);

    // --- 3. Report actions (responsive down to 260 px) ----------------------
    auto* reportRow = new QHBoxLayout();
    reportRow->setSpacing(4);
    copyButton_ = new QPushButton(IconProvider::instance().icon(QStringLiteral("copy")),
                                  tr("Copy report"), this);
    copyButton_->setToolTip(tr("Copy plain-text preflight report to the clipboard"));
    exportButton_ = new QPushButton(IconProvider::instance().icon(QStringLiteral("download")),
                                    tr("Export..."), this);
    exportButton_->setToolTip(tr("Export preflight report as HTML or CSV"));
    reportRow->addWidget(copyButton_, 1);
    reportRow->addWidget(exportButton_, 1);
    rootLayout->addLayout(reportRow);

    allPagesButton_ = new QPushButton(tr("Check all pages..."), this);
    allPagesButton_->setToolTip(tr("Run preflight checks across every page in the document"));
    rootLayout->addWidget(allPagesButton_);

    pdfxButton_ = new QPushButton(tr("Check PDF/X-4..."), this);
    pdfxButton_->setObjectName(QStringLiteral("pdfxCheckButton"));
    pdfxButton_->setToolTip(tr("List what in the saved PDF breaks PDF/X-4 rules (experimental)"));
    rootLayout->addWidget(pdfxButton_);

    // --- Signal wiring ------------------------------------------------------
    // Each control reports exactly which limit the user edited (Phase 7.1 fix: a change to one
    // setting must never rewrite another, in particular the three independent image-resolution limits).
    using Field = pdffix::PreflightLimitField;
    auto emitEdited = [this](Field field) {
        if (syncing_) return;
        emit limitEdited(field);
        emit limitsChanged();
    };
    connect(lineSpin_, &QDoubleSpinBox::valueChanged, this, [emitEdited]() { emitEdited(Field::MinLineWidthPt); });
    connect(colorPpiSpin_, &QSpinBox::valueChanged, this, [emitEdited]() { emitEdited(Field::MinColorImagePpi); });
    connect(grayPpiSpin_, &QSpinBox::valueChanged, this, [emitEdited]() { emitEdited(Field::MinGrayImagePpi); });
    connect(bitmapPpiSpin_, &QSpinBox::valueChanged, this, [emitEdited]() { emitEdited(Field::MinBitmapImagePpi); });
    connect(rgbCheck_, &QCheckBox::toggled, this, [emitEdited]() { emitEdited(Field::FlagRgb); });
    connect(tacSpin_, &QDoubleSpinBox::valueChanged, this, [this, emitEdited]() {
        if (!syncing_) {
            emitEdited(Field::MaxTacPercent);
            if (tacCheck_->isChecked()) emit tacHighlightChanged();
        }
    });
    connect(bleedSpin_, &QDoubleSpinBox::valueChanged, this, [emitEdited]() { emitEdited(Field::MinBleedPt); });
    connect(tacCheck_, &QCheckBox::toggled, this, [this](bool) { emit tacHighlightChanged(); });

    connect(findingsTree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        if (!item) return;
        emit findingActivated(item->data(0, Qt::UserRole).toInt());
    });
    connect(copyButton_, &QPushButton::clicked, this, &PreflightPanel::copyReportRequested);
    connect(allPagesButton_, &QPushButton::clicked, this, &PreflightPanel::checkAllPagesRequested);
    connect(exportButton_, &QPushButton::clicked, this, &PreflightPanel::exportReportRequested);
    connect(pdfxButton_, &QPushButton::clicked, this, &PreflightPanel::pdfxCheckRequested);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this](ResolvedTheme, ThemeMode) { recolorItems(); });

    updateFilterLabels();
    updateStateDisplay();
}

void PreflightPanel::setLimits(const LimitsData& limits) {
    syncing_ = true;
    tacSpin_->setValue(limits.maxTacPercent);
    lineSpin_->setValue(limits.minLineWidthPt);
    colorPpiSpin_->setValue(limits.minColorImagePpi);
    grayPpiSpin_->setValue(limits.minGrayImagePpi);
    bitmapPpiSpin_->setValue(limits.minBitmapImagePpi);
    rgbCheck_->setChecked(limits.flagRgb);
    bleedSpin_->setValue(limits.minBleedMm);
    syncing_ = false;
}

PreflightPanel::LimitsData PreflightPanel::limits() const {
    LimitsData out;
    out.maxTacPercent = tacSpin_->value();
    out.minLineWidthPt = lineSpin_->value();
    out.minColorImagePpi = colorPpiSpin_->value();
    out.minGrayImagePpi = grayPpiSpin_->value();
    out.minBitmapImagePpi = bitmapPpiSpin_->value();
    out.minBleedMm = bleedSpin_->value();
    out.flagRgb = rgbCheck_->isChecked();
    return out;
}

double PreflightPanel::LimitsData::profileValue(pdffix::PreflightLimitField field) const {
    using Field = pdffix::PreflightLimitField;
    switch (field) {
        case Field::MaxTacPercent: return maxTacPercent;
        case Field::MinLineWidthPt: return minLineWidthPt;
        case Field::MinColorImagePpi: return minColorImagePpi;
        case Field::MinGrayImagePpi: return minGrayImagePpi;
        case Field::MinBitmapImagePpi: return minBitmapImagePpi;
        case Field::MinBleedPt: return minBleedMm * 72.0 / 25.4;
        case Field::FlagRgb: return flagRgb ? 1.0 : 0.0;
    }
    return 0.0;
}

bool PreflightPanel::isTacHighlightEnabled() const { return tacCheck_->isChecked(); }

double PreflightPanel::tacThresholdPercent() const { return tacSpin_->value(); }

double PreflightPanel::colorTolerancePercent() const { return toleranceSpin_->value(); }

void PreflightPanel::setState(State state) {
    state_ = state;
    updateStateDisplay();
}

void PreflightPanel::setFindings(int pageNumber, const QVector<PreflightFindingRow>& rows) {
    pageNumber_ = pageNumber;
    errorCount_ = 0;
    warningCount_ = 0;
    infoCount_ = 0;

    findingsTree_->setUpdatesEnabled(false);
    findingsTree_->clear();
    for (int i = 0; i < rows.size(); ++i) {
        const PreflightFindingRow& r = rows[i];
        QString prefix;
        switch (r.severity) {
            case pdffix::Severity::Error:
                ++errorCount_;
                prefix = tr("Error");
                break;
            case pdffix::Severity::Warning:
                ++warningCount_;
                prefix = tr("Warning");
                break;
            default:
                ++infoCount_;
                prefix = tr("Info");
                break;
        }
        auto* item = new QTreeWidgetItem(findingsTree_);
        const QString fullText = prefix + QStringLiteral(": ") + r.message;
        item->setText(0, fullText);
        item->setForeground(0, tokenSeverityColor(r.severity));
        item->setData(0, Qt::UserRole, i);
        item->setData(0, kFindingSeverityRole, static_cast<int>(r.severity));
        item->setToolTip(
            0, r.objectCount == 0
                   ? tr("Page-level note")
                   : tr("%1 object(s). Double-click to select.").arg(r.objectCount));
    }
    findingsTree_->setUpdatesEnabled(true);

    state_ = State::Ready;
    updateFilterLabels();
    applyFilter();
    updateStateDisplay();
}

void PreflightPanel::clearFindings(State nextState) {
    findingsTree_->clear();
    pageNumber_ = 0;
    errorCount_ = 0;
    warningCount_ = 0;
    infoCount_ = 0;
    state_ = nextState;
    filter_ = SeverityFilter::All;
    filterAllButton_->setChecked(true);
    updateFilterLabels();
    updateStateDisplay();
}

void PreflightPanel::setInkCheckPending(bool pending) {
    if (inkCheckPending_ == pending) return;
    inkCheckPending_ = pending;
    updateStateDisplay();
}

void PreflightPanel::setSeverityFilter(SeverityFilter filter) {
    filter_ = filter;
    filterAllButton_->setChecked(filter == SeverityFilter::All);
    filterErrorsButton_->setChecked(filter == SeverityFilter::Error);
    filterWarningsButton_->setChecked(filter == SeverityFilter::Warning);
    filterInfoButton_->setChecked(filter == SeverityFilter::Info);
    applyFilter();
}

int PreflightPanel::visibleFindingCount() const {
    int count = 0;
    for (int i = 0; i < findingsTree_->topLevelItemCount(); ++i) {
        if (!findingsTree_->topLevelItem(i)->isHidden()) ++count;
    }
    return count;
}

int PreflightPanel::totalFindingCount() const { return findingsTree_->topLevelItemCount(); }

void PreflightPanel::applyFilter() {
    for (int i = 0; i < findingsTree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = findingsTree_->topLevelItem(i);
        const auto sev =
            static_cast<pdffix::Severity>(item->data(0, kFindingSeverityRole).toInt());
        bool match = true;
        switch (filter_) {
            case SeverityFilter::All:
                match = true;
                break;
            case SeverityFilter::Error:
                match = (sev == pdffix::Severity::Error);
                break;
            case SeverityFilter::Warning:
                match = (sev == pdffix::Severity::Warning);
                break;
            case SeverityFilter::Info:
                match = (sev == pdffix::Severity::Info);
                break;
        }
        item->setHidden(!match);
    }
}

void PreflightPanel::recolorItems() {
    for (int i = 0; i < findingsTree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = findingsTree_->topLevelItem(i);
        const auto sev =
            static_cast<pdffix::Severity>(item->data(0, kFindingSeverityRole).toInt());
        item->setForeground(0, tokenSeverityColor(sev));
    }
}

void PreflightPanel::updateFilterLabels() {
    const int total = errorCount_ + warningCount_ + infoCount_;
    filterAllButton_->setText(tr("All %1").arg(total));
    filterErrorsButton_->setText(tr("Err %1").arg(errorCount_));
    filterWarningsButton_->setText(tr("Warn %1").arg(warningCount_));
    filterInfoButton_->setText(tr("Info %1").arg(infoCount_));
}

void PreflightPanel::updateStateDisplay() {
    const int total = errorCount_ + warningCount_ + infoCount_;
    const bool hasDoc = (state_ != State::NoDocument);
    const bool checking = (state_ == State::Checking);
    const bool showTree = (state_ == State::Ready && total > 0);

    findingsHeader_->setBadge(state_ == State::Ready && pageNumber_ > 0
                                  ? tr("Page %1").arg(pageNumber_)
                                  : QString());
    filterRow_->setVisible(showTree);
    findingsTree_->setVisible(showTree);
    emptyStateLabel_->setVisible(!showTree);

    switch (state_) {
        case State::NoDocument:
            summaryLabel_->setText(tr("Open a PDF to run the checks."));
            emptyStateLabel_->setText(tr("Open a PDF to run preflight checks."));
            break;
        case State::NotChecked:
            summaryLabel_->setText(tr("Page not checked yet."));
            emptyStateLabel_->setText(tr("Waiting for page render to run preflight checks."));
            break;
        case State::Checking:
            summaryLabel_->setText(tr("Checking all pages..."));
            emptyStateLabel_->setText(tr("Checking document pages..."));
            break;
        case State::NoObjects:
            summaryLabel_->setText(tr("No objects were found on this page."));
            emptyStateLabel_->setText(tr("No objects were found on this page."));
            break;
        case State::Ready:
            if (total == 0) {
                summaryLabel_->setText(
                    tr("Page %1: 0 error(s), 0 warning(s), 0 note(s).").arg(pageNumber_));
                emptyStateLabel_->setText(
                    inkCheckPending_ ? tr("No findings on page %1 so far.").arg(pageNumber_)
                                     : tr("No findings reported on page %1.").arg(pageNumber_));
            } else {
                summaryLabel_->setText(tr("Page %1: %2 error(s), %3 warning(s), %4 note(s).")
                                           .arg(pageNumber_)
                                           .arg(errorCount_)
                                           .arg(warningCount_)
                                           .arg(infoCount_));
            }
            if (inkCheckPending_)
                summaryLabel_->setText(summaryLabel_->text() + QLatin1Char(' ') + tr("Still measuring ink coverage..."));
            break;
    }

    copyButton_->setEnabled(hasDoc && !checking);
    allPagesButton_->setEnabled(hasDoc && !checking);
    pdfxButton_->setEnabled(hasDoc && !checking);
    exportButton_->setEnabled(hasDoc && !checking);
}

}  // namespace librexpress::ui
