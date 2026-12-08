#include "ui/panels/FixupsPanel.h"

#include "ui/icons/IconProvider.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/CollapsibleSection.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace librexpress::ui {

FixupsPanel::FixupsPanel(QWidget* parent) : QWidget(parent) {
    setMinimumWidth(220);

    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(0);

    auto* scroll = new QScrollArea(this);
    scroll->setProperty("lxPanelScroll", true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outerLayout->addWidget(scroll);

    auto* content = new QWidget(scroll);
    content->setProperty("lxPanelScrollContent", true);
    scroll->setWidget(content);

    auto* rootLayout = new QVBoxLayout(content);
    const auto& t = ThemeManager::instance().tokens();
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(t.spaceSm);

    auto* scope = new QLabel(tr("Document-wide fix-ups — applies to all pages."), content);
    scope->setProperty("lxPanelMuted", true);
    scope->setWordWrap(true);
    rootLayout->addWidget(scope);

    // === 1. Fix-ups ==========================================================
    fixupsSection_ = new CollapsibleSection(tr("Fix-ups"), QStringLiteral("fixups"), true, content);
    auto* fixupsLayout = fixupsSection_->contentLayout();
    fixHairlines_ = new QCheckBox(tr("Thicken hairlines to the profile minimum"), fixupsSection_);
    fixHairlines_->setObjectName(QStringLiteral("fixHairlines"));
    fixHairlines_->setToolTip(tr("Widen hairline strokes to the profile's minimum line width"));
    fixBlackText_ = new QCheckBox(tr("Overprint 100% K text"), fixupsSection_);
    fixBlackText_->setToolTip(tr("Set pure black text to overprint to avoid registration issues"));
    fixDielines_ = new QCheckBox(tr("Overprint technical die-line spots"), fixupsSection_);
    fixDielines_->setToolTip(tr("Set technical die-line spot objects to overprint"));
    fixSpots_ = new QCheckBox(tr("Apply explicit spot name mappings"), fixupsSection_);
    fixSpots_->setToolTip(tr("Rename spot inks using exact source = destination mappings"));
    for (QCheckBox* box : {fixHairlines_, fixBlackText_, fixDielines_, fixSpots_}) {
        fixupsLayout->addWidget(box);
        connect(box, &QCheckBox::toggled, this, [this](bool) { emit fixupCheckToggled(); });
    }
    spotMappingEdit_ = new QPlainTextEdit(fixupsSection_);
    spotMappingEdit_->setObjectName(QStringLiteral("spotMappingEdit"));
    spotMappingEdit_->setPlaceholderText(tr("One mapping per line: source spot = destination spot"));
    spotMappingEdit_->setMaximumHeight(65);
    spotMappingEdit_->setToolTip(
        tr("Enter exact source and destination names. No automatic spot matching."));
    spotMappingEdit_->setAccessibleName(tr("Spot name mappings"));
    fixupsLayout->addWidget(spotMappingEdit_);
    connect(spotMappingEdit_, &QPlainTextEdit::textChanged, this,
            [this]() { emit spotMappingChanged(); });
    rootLayout->addWidget(fixupsSection_);

    // === 2. Bleed ============================================================
    bleedSection_ = new CollapsibleSection(tr("Bleed"), QStringLiteral("fixupsBleed"), true, content);
    auto* bleedLayout = bleedSection_->contentLayout();
    fixBleed_ = new QCheckBox(tr("Add bleed (whole document)"), bleedSection_);
    fixBleed_->setToolTip(tr("Mirrors or extends the edge artwork into the bleed area. "
                             "The amount comes from the active profile's minimum bleed."));
    bleedLayout->addWidget(fixBleed_);
    auto* bleedModeRow = new QHBoxLayout();
    bleedModeRow->setContentsMargins(0, 0, 0, 0);
    auto* modeLabel = new QLabel(tr("Mode:"), bleedSection_);
    modeLabel->setProperty("lxPanelMuted", true);
    bleedModeRow->addWidget(modeLabel);
    bleedModeCombo_ = new QComboBox(bleedSection_);
    bleedModeCombo_->setObjectName(QStringLiteral("bleedModeCombo"));
    bleedModeCombo_->setAccessibleName(tr("Automatic bleed mode"));
    bleedModeCombo_->addItem(tr("Mirror edges"));
    bleedModeCombo_->addItem(tr("Extend edge colors"));
    bleedModeCombo_->addItem(tr("Scale artwork (changes the trim content)"));
    bleedModeRow->addWidget(bleedModeCombo_, 1);
    bleedLayout->addLayout(bleedModeRow);
    bleedAmountLabel_ = new QLabel(bleedSection_);
    bleedAmountLabel_->setWordWrap(true);
    bleedAmountLabel_->hide();
    bleedLayout->addWidget(bleedAmountLabel_);
    previewFixupsButton_ = new QPushButton(tr("Preview all pages"), bleedSection_);
    previewFixupsButton_->setToolTip(
        tr("Count candidate and skipped objects on every page without writing a file"));
    saveFixupsButton_ = new QPushButton(tr("Save fixed PDF as..."), bleedSection_);
    saveFixupsButton_->setToolTip(
        tr("Write a new PDF applying the selected fix-ups; the original is never modified"));
    bleedLayout->addWidget(previewFixupsButton_);
    bleedLayout->addWidget(saveFixupsButton_);
    bleedPreviewButton_ = new QPushButton(tr("Preview bleed in viewer..."), bleedSection_);
    bleedPreviewButton_->setToolTip(tr("Writes the bleed result to a temporary file, shows it "
                                       "with the TrimBox and BleedBox overlays, and deletes the "
                                       "temporary file when the window closes."));
    bleedLayout->addWidget(bleedPreviewButton_);
    connect(fixBleed_, &QCheckBox::toggled, this, [this](bool) { emit bleedToggled(); });
    connect(bleedModeCombo_, &QComboBox::currentIndexChanged, this,
            [this](int index) { emit bleedModeChanged(index); });
    connect(previewFixupsButton_, &QPushButton::clicked, this,
            &FixupsPanel::previewAllPagesRequested);
    connect(saveFixupsButton_, &QPushButton::clicked, this, &FixupsPanel::saveFixedPdfRequested);
    connect(bleedPreviewButton_, &QPushButton::clicked, this,
            &FixupsPanel::previewBleedInViewerRequested);
    rootLayout->addWidget(bleedSection_);

    // === 3. Report ===========================================================
    reportSection_ = new CollapsibleSection(tr("Report"), QStringLiteral("fixupsReport"), true, content);
    auto* reportLayout = reportSection_->contentLayout();
    fixupReportEdit_ = new QPlainTextEdit(reportSection_);
    fixupReportEdit_->setObjectName(QStringLiteral("fixupReportEdit"));
    fixupReportEdit_->setReadOnly(true);
    fixupReportEdit_->setMinimumHeight(64);
    fixupReportEdit_->setMaximumHeight(110);
    fixupReportEdit_->setPlaceholderText(
        tr("Preview counts, skipped items and verification will appear here."));
    fixupReportEdit_->setAccessibleName(tr("Fix-up preview report"));
    reportLayout->addWidget(fixupReportEdit_);
    copyFixupsButton_ = new QPushButton(IconProvider::instance().icon(QStringLiteral("copy")),
                                        tr("Copy fix-up report"), reportSection_);
    reportLayout->addWidget(copyFixupsButton_);
    connect(copyFixupsButton_, &QPushButton::clicked, this, &FixupsPanel::copyReportRequested);
    rootLayout->addWidget(reportSection_);

    // === 4. Legacy replacement rules =========================================
    legacySection_ = new CollapsibleSection(tr("Legacy colour-replacement rules"),
                                            QStringLiteral("fixupsLegacy"), true, content);
    auto* legacyLayout = legacySection_->contentLayout();
    auto* legacyHint = new QLabel(tr("Separate Save As — rules apply top to bottom; the first "
                                     "matching rule wins."), legacySection_);
    legacyHint->setProperty("lxPanelMuted", true);
    legacyHint->setWordWrap(true);
    legacyLayout->addWidget(legacyHint);
    rulesList_ = new QListWidget(legacySection_);
    rulesList_->setObjectName(QStringLiteral("rulesList"));
    rulesList_->setWordWrap(true);
    rulesList_->setMinimumHeight(60);
    rulesList_->setMaximumHeight(110);
    rulesList_->setToolTip(tr("Rules are applied top to bottom; the first matching rule wins."));
    rulesList_->setAccessibleName(tr("Colour replacement rules"));
    legacyLayout->addWidget(rulesList_);
    allPagesCheck_ = new QCheckBox(tr("Apply to all pages"), legacySection_);
    allPagesCheck_->setChecked(true);
    legacyLayout->addWidget(allPagesCheck_);
    auto* ruleButtons = new QHBoxLayout();
    ruleButtons->setSpacing(4);
    removeRuleButton_ = new QPushButton(tr("Remove"), legacySection_);
    removeRuleButton_->setToolTip(tr("Remove the selected replacement rule"));
    clearRulesButton_ = new QPushButton(tr("Clear"), legacySection_);
    clearRulesButton_->setToolTip(tr("Remove every replacement rule"));
    saveButton_ = new QPushButton(tr("Save as..."), legacySection_);
    saveButton_->setToolTip(tr("Writes a new PDF. The original file is never modified."));
    ruleButtons->addWidget(removeRuleButton_, 1);
    ruleButtons->addWidget(clearRulesButton_, 1);
    ruleButtons->addWidget(saveButton_, 1);
    legacyLayout->addLayout(ruleButtons);
    auto* rulesHint = new QLabel(
        tr("Replacements change every use of a color (fills and strokes), not single objects."),
        legacySection_);
    rulesHint->setProperty("lxPanelMuted", true);
    rulesHint->setWordWrap(true);
    legacyLayout->addWidget(rulesHint);
    connect(allPagesCheck_, &QCheckBox::toggled, this, [this](bool) { emit allPagesToggled(); });
    connect(removeRuleButton_, &QPushButton::clicked, this, &FixupsPanel::removeRuleRequested);
    connect(clearRulesButton_, &QPushButton::clicked, this, &FixupsPanel::clearRulesRequested);
    connect(saveButton_, &QPushButton::clicked, this, &FixupsPanel::saveReplacementsRequested);
    rootLayout->addWidget(legacySection_);

    rootLayout->addStretch(1);
}

FixupsPanel::FixupCheckState FixupsPanel::fixupChecks() const {
    FixupCheckState out;
    out.hairlines = fixHairlines_->isChecked();
    out.blackText = fixBlackText_->isChecked();
    out.dielines = fixDielines_->isChecked();
    out.spotMapping = fixSpots_->isChecked();
    out.bleed = fixBleed_->isChecked();
    return out;
}

void FixupsPanel::setFixupChecks(const FixupCheckState& state) {
    fixHairlines_->setChecked(state.hairlines);
    fixBlackText_->setChecked(state.blackText);
    fixDielines_->setChecked(state.dielines);
    fixSpots_->setChecked(state.spotMapping);
    fixBleed_->setChecked(state.bleed);
}

QString FixupsPanel::spotMappingText() const { return spotMappingEdit_->toPlainText(); }

void FixupsPanel::setSpotMappingText(const QString& text) { spotMappingEdit_->setPlainText(text); }

int FixupsPanel::bleedModeIndex() const { return bleedModeCombo_->currentIndex(); }

void FixupsPanel::setBleedModeIndex(int index) { bleedModeCombo_->setCurrentIndex(index); }

void FixupsPanel::setBleedAmountText(const QString& text) {
    bleedAmountLabel_->setText(text);
    bleedAmountLabel_->setVisible(!text.isEmpty());
}

QString FixupsPanel::bleedAmountText() const { return bleedAmountLabel_->text(); }

void FixupsPanel::setReportText(const QString& text) {
    fixupReportEdit_->setPlainText(text);
    pendingPreview_ = false;
    updatePendingBadge();
}

QString FixupsPanel::reportText() const { return fixupReportEdit_->toPlainText(); }

void FixupsPanel::clearReport() {
    fixupReportEdit_->clear();
    pendingPreview_ = false;
    updatePendingBadge();
}

void FixupsPanel::setPendingPreviewIndicator(bool pending) {
    pendingPreview_ = pending;
    updatePendingBadge();
}

void FixupsPanel::setRuleLines(const QStringList& lines) {
    rulesList_->clear();
    rulesList_->addItems(lines);
}

QStringList FixupsPanel::ruleLines() const {
    QStringList out;
    out.reserve(rulesList_->count());
    for (int i = 0; i < rulesList_->count(); ++i) {
        out.append(rulesList_->item(i)->text());
    }
    return out;
}

int FixupsPanel::currentRuleRow() const { return rulesList_->currentRow(); }

bool FixupsPanel::applyToAllPages() const { return allPagesCheck_->isChecked(); }

void FixupsPanel::updatePendingBadge() {
    reportSection_->setBadge(pendingPreview_ ? tr("pending changes") : QString());
}

}  // namespace librexpress::ui
