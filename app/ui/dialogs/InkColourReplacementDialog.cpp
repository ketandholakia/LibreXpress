#include "ui/dialogs/InkColourReplacementDialog.h"

#include "CmykDisplay.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/InkPresentation.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>

namespace librexpress::ui {
namespace {
QLabel* information(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    return label;
}

// Refuses keystrokes and pastes that would put a percentage outside 0-100.
// QDoubleValidator only marks 200 as unfinished input, so it stays in the field.
class PercentValidator final : public QValidator {
public:
    explicit PercentValidator(QWidget* field) : QValidator(field), field_(field) {}

    State validate(QString& input, int&) const override {
        QLocale numbers = field_->locale();
        numbers.setNumberOptions(QLocale::RejectGroupSeparator);
        const QString text = input.trimmed();
        bool parsed = false;
        const double percent = numbers.toDouble(text, &parsed);
        if (parsed) return percent >= 0 && percent <= 100 ? Acceptable : Invalid;
        // Unfinished input such as an empty field or a lone decimal separator.
        const QString allowed = numbers.decimalPoint() + numbers.exponential() + QStringLiteral("+-");
        const bool unfinished = !text.startsWith(u'-') &&
            std::all_of(text.begin(), text.end(), [&](QChar c) { return c.isDigit() || allowed.contains(c, Qt::CaseInsensitive); });
        return unfinished ? Intermediate : Invalid;
    }

private:
    QWidget* field_;
};

QColor proofColor(const pdffix::CmykDisplayTransform& transform, const pdffix::CmykComponents& v) {
    float rgb[3]{};
    transform.toRgb(v[0], v[1], v[2], v[3], rgb);
    return QColor::fromRgbF(rgb[0], rgb[1], rgb[2]);
}
}

InkColourReplacementDialog::InkColourReplacementDialog(
    std::vector<Sample> samples, const pdffix::InkInspectionInventory& inventory,
    std::shared_ptr<const pdffix::CmykDisplayTransform> display, double profileLimit,
    float tolerance, QWidget* parent, QString sourceRestriction, pdffix::SpotTintEligibility spot,
    QString overprintRestriction, std::optional<pdffix::SpotInkReport> spotInks)
    : QDialog(parent), samples_(std::move(samples)), inventory_(inventory),
      display_(std::move(display)), profileLimit_(profileLimit), tolerance_(tolerance),
      sourceRestriction_(std::move(sourceRestriction)),
      overprintRestriction_(std::move(overprintRestriction)), spot_(std::move(spot)),
      spotInks_(std::move(spotInks)) {
    setObjectName(QStringLiteral("inkColourReplacementDialog"));
    setWindowTitle(tr("Replace Matching Colour"));
    auto* outer = new QVBoxLayout(this);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget(scroll);
    auto* body = new QVBoxLayout(content);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);
    auto* warning = information(
        tr("Replaces matching colours within the selected scope. Other objects using the matching colour may also change."),
        content);
    auto font = warning->font();
    font.setBold(true);
    warning->setFont(font);
    body->addWidget(warning);

    sourceChannel_ = new QComboBox(content);
    sourceChannel_->setObjectName(QStringLiteral("replacementSourceChannel"));
    auto* sampleLabel = new QLabel(tr("Source &sample:"), content);
    sampleLabel->setBuddy(sourceChannel_);
    sourceChannel_->setAccessibleName(tr("Source paint sample"));
    sourceChannel_->addItem(samples_.empty() ? tr("No selection") : tr("Choose a source paint"));
    for (const auto& sample : samples_) sourceChannel_->addItem(sample.label);
    if (samples_.size() == 1) openingIndex_ = 1;
    auto* sampleRow = new QHBoxLayout;
    sampleRow->addWidget(sampleLabel);
    sampleRow->addWidget(sourceChannel_, 1);
    body->addLayout(sampleRow);
    sourceSpace_ = information({}, content);
    body->addWidget(sourceSpace_);
    observedOverprint_ = information({}, content);
    observedOverprint_->setObjectName(QStringLiteral("replacementObservedOverprint"));
    body->addWidget(observedOverprint_);

    processPanel_ = new QWidget(content);
    auto* processLayout = new QVBoxLayout(processPanel_);
    processLayout->setContentsMargins(0, 0, 0, 0);
    auto* grid = new QGridLayout;
    grid->addWidget(new QLabel(tr("Ink"), content), 1, 0, 1, 2);
    grid->addWidget(new QLabel(tr("Source %"), content), 1, 2, Qt::AlignRight);
    grid->addWidget(new QLabel(tr("Replacement %"), content), 1, 3, Qt::AlignRight);
    sourceSwatch_ = new QLabel(content);
    sourceSwatch_->setAccessibleName(tr("Source colour proof swatch"));
    targetSwatch_ = new QLabel(content);
    targetSwatch_->setAccessibleName(tr("Replacement colour proof swatch"));
    grid->addWidget(sourceSwatch_, 0, 2, Qt::AlignRight);
    grid->addWidget(targetSwatch_, 0, 3, Qt::AlignRight);
    const QString names[] = {tr("Cyan"), tr("Magenta"), tr("Yellow"), tr("Black")};
    for (int i = 0; i < 4; ++i) {
        auto* name = new QLabel(names[i], content);
        inkSwatches_[i] = new QLabel(content);
        sourceValues_[i] = new QLabel(content);
        sourceValues_[i]->setAccessibleName(tr("Source %1 percentage").arg(names[i]));
        sourceValues_[i]->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        targetValues_[i] = new QLineEdit(content);
        targetValues_[i]->setObjectName(QStringLiteral("replacementInk%1").arg(i));
        targetValues_[i]->setAccessibleName(tr("Replacement %1 percentage").arg(names[i]));
        targetValues_[i]->setAlignment(Qt::AlignRight);
        targetValues_[i]->setInputMethodHints(Qt::ImhFormattedNumbersOnly);
        targetValues_[i]->setValidator(new PercentValidator(targetValues_[i]));
        targetValues_[i]->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        targetValues_[i]->setMinimumWidth(fontMetrics().horizontalAdvance(QLatin1String("100.0000")) + 18);
        name->setBuddy(targetValues_[i]);
        grid->addWidget(inkSwatches_[i], i + 2, 0);
        grid->addWidget(name, i + 2, 1);
        grid->addWidget(sourceValues_[i], i + 2, 2);
        grid->addWidget(targetValues_[i], i + 2, 3);
        connect(targetValues_[i], &QLineEdit::textChanged, this, &InkColourReplacementDialog::updateDraft);
    }
    grid->setColumnStretch(1, 2);
    grid->setColumnStretch(2, 1);
    grid->setColumnStretch(3, 1);
    processLayout->addLayout(grid);
    processLayout->addWidget(information(display_
        ? tr("Process CMYK mode. ICC proof swatches: %1.").arg(QString::fromStdString(display_->name()))
        : tr("Process CMYK mode. Proof swatches unavailable without an active CMYK display profile."), processPanel_));
    spotPanel_ = new QWidget(content);
    auto* spotLayout = new QGridLayout(spotPanel_);
    spotLayout->setContentsMargins(0, 0, 0, 0);
    spotIdentity_ = information({}, spotPanel_);
    spotIdentity_->setObjectName(QStringLiteral("replacementSpotIdentity"));
    spotBefore_ = information({}, spotPanel_);
    spotBefore_->setObjectName(QStringLiteral("replacementSpotSource"));
    spotTarget_ = new QLineEdit(spotPanel_);
    spotTarget_->setObjectName(QStringLiteral("replacementSpotTint"));
    spotTarget_->setAccessibleName(tr("Replacement spot tint percentage"));
    spotTarget_->setInputMethodHints(Qt::ImhFormattedNumbersOnly);
    spotTarget_->setValidator(new PercentValidator(spotTarget_));
    spotTintLabel_ = new QLabel(tr("Replacement &tint (%)"), spotPanel_);
    spotTintLabel_->setBuddy(spotTarget_);
    spotAction_ = new QComboBox(spotPanel_);
    spotAction_->setObjectName(QStringLiteral("replacementSpotAction"));
    spotAction_->setAccessibleName(tr("What to change about this spot"));
    spotAction_->addItems({tr("Tint of this spot"), tr("CMYK values instead of the spot")});
    spotActionLabel_ = new QLabel(tr("Chan&ge to:"), spotPanel_);
    spotActionLabel_->setBuddy(spotAction_);
    spotLayout->addWidget(spotIdentity_, 0, 0, 1, 2);
    spotLayout->addWidget(spotActionLabel_, 1, 0);
    spotLayout->addWidget(spotAction_, 1, 1);
    spotLayout->addWidget(spotBefore_, 2, 0, 1, 2);
    spotLayout->addWidget(spotTintLabel_, 4, 0);
    spotLayout->addWidget(spotTarget_, 4, 1);
    spotReason_ = information({}, spotPanel_);
    spotReason_->setObjectName(QStringLiteral("replacementSpotReason"));
    spotLayout->addWidget(spotReason_, 5, 0, 1, 2);
    spotLayout->setColumnStretch(1, 1);
    body->addWidget(spotPanel_);
    body->addWidget(processPanel_);
    connect(spotAction_, &QComboBox::currentIndexChanged, this, [this] {
        updateSpotAction();
        updateDraft();
    });
    connect(spotTarget_, &QLineEdit::textChanged, this, &InkColourReplacementDialog::updateDraft);

    auto* opPanel = new QWidget(content);
    auto* opGrid = new QGridLayout(opPanel);
    opGrid->setContentsMargins(0, 0, 0, 0);
    auto addOpCombo = [&](int row, const QString& labelText, const QString& objName,
                          const QString& accName, std::initializer_list<std::pair<QString, int>> items) {
        auto* lbl = new QLabel(labelText, opPanel);
        auto* box = new QComboBox(opPanel);
        box->setObjectName(objName);
        box->setAccessibleName(accName);
        for (const auto& item : items) box->addItem(item.first, item.second);
        lbl->setBuddy(box);
        opGrid->addWidget(lbl, row, 0);
        opGrid->addWidget(box, row, 1);
        connect(box, &QComboBox::currentIndexChanged, this, &InkColourReplacementDialog::updateDraft);
        return box;
    };
    using OpCh = pdffix::ReplaceRule::OverprintChange;
    using OpmCh = pdffix::ReplaceRule::OpmChange;
    using ScopeCh = pdffix::ReplaceRule::ChannelScope;
    fillOverprint_ = addOpCombo(0, tr("&Fill overprint:"), QStringLiteral("replacementFillOverprint"),
                                tr("Fill overprint setting"),
                                {{tr("Preserve"), static_cast<int>(OpCh::Preserve)},
                                 {tr("Enable"), static_cast<int>(OpCh::Enable)},
                                 {tr("Disable"), static_cast<int>(OpCh::Disable)}});
    strokeOverprint_ = addOpCombo(1, tr("&Stroke overprint:"), QStringLiteral("replacementStrokeOverprint"),
                                  tr("Stroke overprint setting"),
                                  {{tr("Preserve"), static_cast<int>(OpCh::Preserve)},
                                   {tr("Enable"), static_cast<int>(OpCh::Enable)},
                                   {tr("Disable"), static_cast<int>(OpCh::Disable)}});
    opmMode_ = addOpCombo(2, tr("&OPM (shared):"), QStringLiteral("replacementOpm"),
                          tr("Shared overprint mode (OPM)"),
                          {{tr("Preserve"), static_cast<int>(OpmCh::Preserve)},
                           {tr("OPM 0"), static_cast<int>(OpmCh::Zero)},
                           {tr("OPM 1"), static_cast<int>(OpmCh::One)}});
    channelScope_ = addOpCombo(3, tr("&Matching channels:"), QStringLiteral("replacementChannelScope"),
                               tr("Matching channel scope"),
                               {{tr("Fill and stroke"), static_cast<int>(ScopeCh::FillAndStroke)},
                                {tr("Fill only"), static_cast<int>(ScopeCh::FillOnly)},
                                {tr("Stroke only"), static_cast<int>(ScopeCh::StrokeOnly)}});
    opGrid->setColumnStretch(1, 1);
    body->addWidget(opPanel);

    rows_ = new QTreeWidget(content);
    rows_->setObjectName(QStringLiteral("replacementInkInventory"));
    rows_->setAccessibleName(tr("Read-only source components and cached inks"));
    rows_->setHeaderLabels({tr("Other components / inks"), tr("Source"), tr("Replacement")});
    rows_->setRootIsDecorated(false);
    rows_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    rows_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rows_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    rows_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    rows_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    rows_->setMinimumHeight(100);
    rows_->setMaximumHeight(150);
    body->addWidget(rows_);
    body->addWidget(information(QString::fromStdString(inventory_.scope), content));
    sum_ = information({}, content);
    sum_->setObjectName(QStringLiteral("replacementProcessSum"));
    body->addWidget(sum_);
    criteria_ = information({}, content);
    body->addWidget(criteria_);
    body->setAlignment(Qt::AlignTop);

    validation_ = information({}, this);
    validation_->setObjectName(QStringLiteral("replacementValidation"));
    outer->addWidget(validation_);
    outer->addWidget(information(tr("Apply adds one pending rule. Use Before/After to preview pending edits."), this));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Reset | QDialogButtonBox::Cancel, this);
    apply_ = buttons->addButton(tr("&Apply rule"), QDialogButtonBox::AcceptRole);
    apply_->setObjectName(QStringLiteral("replacementApply"));
    apply_->setAccessibleName(tr("Apply to pending rules"));
    apply_->setDefault(true);
    connect(buttons->button(QDialogButtonBox::Reset), &QPushButton::clicked, this, &InkColourReplacementDialog::reset);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { if (rule_) accept(); });
    outer->addWidget(buttons);
    connect(sourceChannel_, &QComboBox::currentIndexChanged, this, &InkColourReplacementDialog::updateSample);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this] { updateDraft(); });
    const auto available = screen()->availableGeometry().size();
    reset();
    resize(qMin(580, available.width()), qMin(processPanel_->isHidden() ? 520 : 660, available.height() - 55));
}

QString InkColourReplacementDialog::formatPercent(float value) const {
    QLocale numbers = locale();
    numbers.setNumberOptions(QLocale::OmitGroupSeparator);
    QString text;
    for (int decimals = 0; decimals <= 12; ++decimals) {
        text = numbers.toString(pdffix::replacementPercent(value), 'f', decimals);
        if (pdffix::replacementNativeValue(numbers.toDouble(text)) == value) return text;
    }
    return numbers.toString(pdffix::replacementPercent(value), 'g', std::numeric_limits<float>::max_digits10 + 1);
}

void InkColourReplacementDialog::reset() {
    {
        const QSignalBlocker blocker(sourceChannel_);
        sourceChannel_->setCurrentIndex(openingIndex_);
    }
    {
        const QSignalBlocker b1(fillOverprint_);
        const QSignalBlocker b2(strokeOverprint_);
        const QSignalBlocker b3(opmMode_);
        const QSignalBlocker b4(channelScope_);
        fillOverprint_->setCurrentIndex(0);
        strokeOverprint_->setCurrentIndex(0);
        opmMode_->setCurrentIndex(0);
        channelScope_->setCurrentIndex(0);
    }
    updateSample();
}

void InkColourReplacementDialog::updateSample() {
    const int selected = sourceChannel_->currentIndex() - 1;
    const auto* paint = selected < 0 ? nullptr : &samples_[static_cast<size_t>(selected)].paint;
    const auto observed = paint ? pdffix::replacementSample(*paint) : std::nullopt;
    const bool spotMode = paint && !paint->mixedSpaces &&
                          paint->space == pdffix::ObservedSpaceClass::Separation;
    spotSample_ = spotMode ? pdffix::spotReplacementSample(*paint) : nullptr;
    spotRestriction_.clear();
    {
        const auto mixed = [](const pdffix::InkComponent& ink) {
            return ink.state == pdffix::InkValueState::Mixed || ink.state == pdffix::InkValueState::MixedPresence;
        };
        const QSignalBlocker blocker(spotTarget_);
        if (spotMode) {
            if (paint->mixedSpaces ||
                std::any_of(paint->components.begin(), paint->components.end(), mixed)) {
                spotRestriction_ = tr("Mixed source paint. Choose a uniform channel or select one object.");
            } else if (!spot_.eligible()) {
                spotRestriction_ = tr("Spot tint replacement is unavailable: %1").arg(
                    QString::fromStdString(spot_.reason.empty() ? "the original PDF was not qualified." : spot_.reason));
            } else if (spotSample_) {
                std::string reason;
                const float probeTarget = spotSample_->value == 0 ? 1.f : 0.f;
                if (!pdffix::makeSpotTintReplacement(*spotSample_, probeTarget, spot_, &reason))
                    spotRestriction_ = QString::fromStdString(reason);
            } else {
                spotRestriction_ = tr("Choose a uniform, ordinary Separation tint.");
            }
        }
        spotTarget_->setText(spotSample_ ? formatPercent(static_cast<float>(spotSample_->value)) : QString());
        spotTarget_->setEnabled(spotMode && spotRestriction_.isEmpty());
    }
    // CMYK values replace every tint, so a selection with different tints of one ink will do.
    spotName_.clear();
    if (spotMode) {
        int named = 0;
        for (const auto& ink : paint->components)
            if (ink.index == 0 && ink.kind == pdffix::InkComponentKind::Named) {
                ++named;
                spotName_ = ink.name;
            }
        if (named != 1) spotName_.clear();
    }
    const bool cmykOffered = spotInks_ && !spotInks_->substitutesDeviceCmyk && spotInks_->inks.count(spotName_) > 0;
    QString hint;
    if (spotMode && !cmykOffered && !spotRestriction_.isEmpty() && !spotName_.empty()) {
        hint = QStringLiteral("\n") + (spotInks_
            ? tr("CMYK values are not available either: this PDF gives them another meaning (DefaultCMYK).")
            : tr("To give this spot your own CMYK values, turn on Edit > Allow replacing spot colours with CMYK "
                 "and open this window again."));
    }
    {
        const QSignalBlocker blocker(spotAction_);
        spotAction_->setCurrentIndex(cmykOffered && !spotRestriction_.isEmpty() ? 1 : 0);
    }
    spotAction_->setVisible(cmykOffered);
    spotActionLabel_->setVisible(cmykOffered);
    spotBefore_->setText(spotSample_ ? tr("Source tint: %1%").arg(formatPercent(static_cast<float>(spotSample_->value)))
                                    : tr("Source tint: unavailable"));
    spotReason_->setText(spotRestriction_ + hint);
    spotPanel_->setVisible(spotMode);
    if (!spotMode) criteria_->setText(
        tr("Scope: Entire document — page content streams. Current page is unavailable because recursive "
             "resources can be shared. Explicit DeviceCMYK colour settings match within ±%1 percentage points "
             "per component, for both fill and stroke. Earlier pending rules take precedence.\n"
             "Overprint: Preserve   ·   OPM: Preserve. Dependent artwork can inherit a changed page colour.")
             .arg(locale().toString(pdffix::replacementPercent(tolerance_), 'g', 4)));
    source_ = observed;
    sourceSpace_->setText(paint
        ? tr("Observed source: %1. %2").arg(QString::fromStdString(paint->description),
                                             QString::fromStdString(paint->explanation))
        : samples_.empty() ? tr("Select a fill or stroke on the Before page, then reopen this dialog.")
                           : tr("Choose which selected paint supplies the matching values."));
    const auto fmtOp = [&](const pdffix::Property<bool>& prop) -> QString {
        switch (prop.state) {
            case pdffix::PropertyState::Known: return prop.value ? tr("On") : tr("Off");
            case pdffix::PropertyState::Mixed: return tr("Mixed");
            case pdffix::PropertyState::NotApplicable: return tr("Not applicable");
            case pdffix::PropertyState::Unknown: default: return tr("Unknown");
        }
    };
    const auto fmtOpm = [&](const pdffix::Property<int>& prop) -> QString {
        switch (prop.state) {
            case pdffix::PropertyState::Known: return QString::number(prop.value);
            case pdffix::PropertyState::Mixed: return tr("Mixed");
            case pdffix::PropertyState::NotApplicable: return tr("Not applicable");
            case pdffix::PropertyState::Unknown: default: return tr("Unknown");
        }
    };
    observedOverprint_->setText(paint
        ? tr("Observed overprint: %1  ·  Shared OPM: %2").arg(fmtOp(paint->overprint), fmtOpm(paint->opm))
        : tr("Observed overprint: Unknown  ·  Shared OPM: Unknown"));
    const bool colourAllowed = sourceRestriction_.isEmpty();
    const bool overprintAllowed = overprintRestriction_.isEmpty();
    const bool spotEdit = spotMode && spotSample_ && spotRestriction_.isEmpty();
    const bool cmykOverprintEdit = !spotMode && overprintAllowed && source_.has_value();
    const bool canEdit = spotEdit || cmykOverprintEdit;
    fillOverprint_->setEnabled(canEdit);
    strokeOverprint_->setEnabled(canEdit);
    opmMode_->setEnabled(canEdit);
    channelScope_->setEnabled(spotEdit || (source_.has_value() && (colourAllowed || overprintAllowed)));
    for (size_t i = 0; i < targetValues_.size(); ++i) {
        const QSignalBlocker blocker(targetValues_[i]);
        sourceValues_[i]->setText(observed ? formatPercent((*observed)[i]) : QStringLiteral("—"));
        targetValues_[i]->setEnabled(!spotMode && source_.has_value() && colourAllowed);
        targetValues_[i]->setText(source_ ? formatPercent((*source_)[i]) : QString());
    }
    rows_->clear();
    const auto addRow = [this](const std::string& name, const QString& value, const QString& details,
                               bool hasRgb, const pdffix::RgbF& rgb) {
        const auto exact = inkDisplayName(name);
        auto* row = new QTreeWidgetItem(rows_, {exact, value, tr("Unavailable")});
        const bool rgbValid = hasRgb && rgb.r >= 0 && rgb.r <= 1 && rgb.g >= 0 && rgb.g <= 1 &&
                              rgb.b >= 0 && rgb.b <= 1;
        row->setIcon(0, QIcon(inkSwatch(rows_, rgbValid, rgbValid ? QColor::fromRgbF(rgb.r,rgb.g,rgb.b) : QColor())));
        row->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        for (int i = 0; i < 3; ++i) {
            row->setToolTip(i, exact + QStringLiteral("\n") + details);
            row->setData(i, Qt::AccessibleTextRole, tr("%1: %2. Replacement unavailable. %3").arg(exact, value, details));
        }
    };
    if (paint) {
        std::vector<const pdffix::InkComponent*> readOnly;
        for (const auto& ink : paint->components) {
            if (!spotMode && ink.processIndex >= 0 &&
                (ink.index < 0 || paint->space == pdffix::ObservedSpaceClass::DeviceCMYK))
                continue;
            readOnly.push_back(&ink);
        }
        if (paint->space == pdffix::ObservedSpaceClass::DeviceN) {
            std::stable_sort(readOnly.begin(), readOnly.end(), [](const auto* a, const auto* b) {
                if (a->index < 0 || b->index < 0) return a->index >= 0;
                return a->index < b->index;
            });
        }
        for (const auto* row : readOnly) {
            const auto& ink = *row;
            const auto state = QString::fromLatin1(pdffix::inkValueStateName(ink.state));
            QString value = state;
            if (ink.state == pdffix::InkValueState::Known || ink.state == pdffix::InkValueState::Zero)
                value = ink.percentage ? formatPercent(static_cast<float>(ink.value)) + QStringLiteral("%")
                                       : locale().toString(ink.value, 'g', 9);
            if (ink.state == pdffix::InkValueState::Absent) value = QStringLiteral("—");
            QString details = state + QStringLiteral(". ") + QString::fromStdString(ink.reason);
            if (ink.index >= 0 && ink.spaceIdentity)
                details += tr("\nNative component %1, observed mapping %2.").arg(ink.index + 1).arg(ink.spaceIdentity);
            addRow(ink.name, value, details, ink.hasIdentificationRgb, ink.identificationRgb);
        }
    } else {
        for (const auto& ink : inventory_.inks)
            if (ink.processIndex < 0)
                addRow(ink.name, QStringLiteral("—"), tr("Cached identification only; no source sample."),
                       ink.hasDisplayRgb, ink.displayRgb);
    }
    rows_->setVisible(rows_->topLevelItemCount() > 0);
    updateSpotAction();
    updateDraft();
}

bool InkColourReplacementDialog::replacesSpotWithCmyk() const {
    return !spotName_.empty() && spotAction_->currentIndex() == 1;
}

void InkColourReplacementDialog::updateSpotAction() {
    const int channel = sourceChannel_->currentIndex() - 1;
    const bool spotMode = channel >= 0 && !samples_[static_cast<size_t>(channel)].paint.mixedSpaces &&
        samples_[static_cast<size_t>(channel)].paint.space == pdffix::ObservedSpaceClass::Separation;
    const bool toCmyk = spotMode && replacesSpotWithCmyk();
    for (QWidget* field : {static_cast<QWidget*>(spotBefore_), static_cast<QWidget*>(spotTintLabel_),
                           static_cast<QWidget*>(spotTarget_)})
        field->setVisible(!toCmyk);
    spotReason_->setVisible(!toCmyk && !spotRestriction_.isEmpty());
    processPanel_->setVisible(!spotMode || toCmyk);
    sum_->setVisible(!spotMode || toCmyk);
    spotSolid_.reset();
    if (!spotMode) return;
    const QString mode = toCmyk ? tr("Spot to CMYK mode") : tr("Spot tint mode");
    spotIdentity_->setText(spotName_.empty() ? mode
                                             : tr("%1 · %2").arg(mode, inkDisplayName(spotName_)));
    const bool tintEdit = !toCmyk && spotSample_ && spotRestriction_.isEmpty();
    for (QComboBox* box : {fillOverprint_, strokeOverprint_, opmMode_, channelScope_}) {
        const QSignalBlocker blocker(box);
        if (toCmyk) box->setCurrentIndex(0);
        box->setEnabled(tintEdit);
    }
    if (!toCmyk) {
        criteria_->setText(tr(
            "Scope: Entire qualified Form-free vector PDF. Explicit tints of this same Separation match within "
            "±0.5 percentage points for fill and stroke. Ink identity, alternate, tint transform, overprint and "
            "OPM are preserved. Earlier pending rules take precedence. Cached swatches identify inks."));
        return;
    }
    const auto& ink = spotInks_->inks.at(spotName_);
    if (ink.hasSolidCmyk) spotSolid_ = ink.solidCmyk;
    for (size_t i = 0; i < targetValues_.size(); ++i) {
        const QSignalBlocker blocker(targetValues_[i]);
        sourceValues_[i]->setText(spotSolid_ ? formatPercent((*spotSolid_)[i]) : QStringLiteral("—"));
        targetValues_[i]->setText(spotSolid_ ? formatPercent((*spotSolid_)[i]) : QString());
        targetValues_[i]->setEnabled(true);
    }
    criteria_->setText(tr(
        "Scope: Entire document, including grouped artwork. The values are for 100% of the spot; lighter tints get "
        "proportionally lighter values. Source % is the CMYK equivalent stored in the PDF. Overprint settings stay "
        "as they are."));
}

void InkColourReplacementDialog::updateDraft() {
    std::optional<pdffix::CmykComponents> target;
    rule_.reset();
    QString message;
    const int channel = sourceChannel_->currentIndex() - 1;
    const bool spotMode = channel >= 0 &&
        !samples_[static_cast<size_t>(channel)].paint.mixedSpaces &&
        samples_[static_cast<size_t>(channel)].paint.space == pdffix::ObservedSpaceClass::Separation;
    const auto scope = static_cast<pdffix::ReplaceRule::ChannelScope>(channelScope_->currentData().toInt());
    const bool colourAllowed = sourceRestriction_.isEmpty();
    const bool overprintAllowed = overprintRestriction_.isEmpty() || spotMode;
    const bool canEdit = (spotMode && !replacesSpotWithCmyk() && spotSample_ && spotRestriction_.isEmpty()) ||
                         (!spotMode && overprintAllowed && source_.has_value());
    {
        const QSignalBlocker b1(fillOverprint_);
        const QSignalBlocker b2(strokeOverprint_);
        if (scope == pdffix::ReplaceRule::ChannelScope::FillOnly) strokeOverprint_->setCurrentIndex(0);
        if (scope == pdffix::ReplaceRule::ChannelScope::StrokeOnly) fillOverprint_->setCurrentIndex(0);
        fillOverprint_->setEnabled(canEdit && scope != pdffix::ReplaceRule::ChannelScope::StrokeOnly);
        strokeOverprint_->setEnabled(canEdit && scope != pdffix::ReplaceRule::ChannelScope::FillOnly);
    }
    const auto fillOp = overprintAllowed
        ? static_cast<pdffix::ReplaceRule::OverprintChange>(fillOverprint_->currentData().toInt())
        : pdffix::ReplaceRule::OverprintChange::Preserve;
    const auto strokeOp = overprintAllowed
        ? static_cast<pdffix::ReplaceRule::OverprintChange>(strokeOverprint_->currentData().toInt())
        : pdffix::ReplaceRule::OverprintChange::Preserve;
    const auto opm = overprintAllowed
        ? static_cast<pdffix::ReplaceRule::OpmChange>(opmMode_->currentData().toInt())
        : pdffix::ReplaceRule::OpmChange::Preserve;

    if (spotMode && replacesSpotWithCmyk()) {
        pdffix::CmykComponents components{};
        QLocale numbers = locale();
        numbers.setNumberOptions(QLocale::RejectGroupSeparator);
        for (size_t i = 0; i < components.size(); ++i) {
            bool parsed = false;
            const double percent = numbers.toDouble(targetValues_[i]->text().trimmed(), &parsed);
            const auto native = parsed ? pdffix::replacementNativeValue(percent) : std::nullopt;
            if (native) components[i] = *native;
            else if (message.isEmpty())
                message = tr("%1: enter a number from 0 to 100.").arg(targetValues_[i]->accessibleName());
        }
        if (message.isEmpty()) {
            target = components;
            pdffix::ReplaceRule rule;
            rule.mode = pdffix::ReplaceRule::Mode::SetCmyk;
            rule.anyTint = true;
            rule.source.present = true;
            rule.source.kind = pdffix::ColorSpaceKind::Separation;
            rule.source.colorants = {spotName_};
            rule.source.comps = {1.f};
            std::copy(components.begin(), components.end(), rule.cmyk);
            rule_ = std::move(rule);
            const auto& ink = spotInks_->inks.at(spotName_);
            if (ink.outsideReplacement())
                message = tr("%1 is also used in: %2. Those keep the spot, so its plate stays.")
                              .arg(inkDisplayName(spotName_),
                                   QString::fromStdString(pdffix::describeUsesOutsideReplacement(ink)));
        }
    } else if (spotMode) {
        message = spotRestriction_;
        if (spotSample_ && message.isEmpty()) {
            QLocale numbers = locale();
            numbers.setNumberOptions(QLocale::RejectGroupSeparator);
            bool parsed = false;
            const auto value = numbers.toDouble(spotTarget_->text().trimmed(), &parsed);
            const auto native = parsed ? pdffix::replacementNativeValue(value) : std::nullopt;
            if (!native) {
                message = tr("Replacement tint: enter a number from 0 to 100.");
            } else {
                std::string reason;
                rule_ = pdffix::makeIntegratedSpotRule(*spotSample_, native, spot_, fillOp, strokeOp, opm, scope, &reason);
                message = QString::fromStdString(reason);
            }
        }
    } else if (source_) {
        pdffix::CmykComponents components = *source_;
        if (colourAllowed) {
            QLocale numbers = locale();
            numbers.setNumberOptions(QLocale::RejectGroupSeparator);
            for (size_t i = 0; i < components.size(); ++i) {
                bool parsed = false;
                const double percent = numbers.toDouble(targetValues_[i]->text().trimmed(), &parsed);
                const auto native = parsed ? pdffix::replacementNativeValue(percent) : std::nullopt;
                if (!native) {
                    if (message.isEmpty()) message = tr("%1: enter a number from 0 to 100.").arg(targetValues_[i]->accessibleName());
                } else {
                    components[i] = *native;
                }
            }
        }
        if (message.isEmpty()) {
            target = components;
            std::string reason;
            rule_ = pdffix::makeIntegratedCmykRule(*source_, components, tolerance_, fillOp, strokeOp, opm, scope, &reason);
            if (!rule_ && !colourAllowed) message = sourceRestriction_;
            else if (!rule_ && !overprintAllowed) message = overprintRestriction_;
            else if (!rule_) message = reason.empty() ? tr("Change a replacement component or overprint setting.") : QString::fromStdString(reason);
            if (rule_ && !colourAllowed) message = sourceRestriction_;
        }
    } else {
        if (!sourceRestriction_.isEmpty()) {
            message = sourceRestriction_;
        } else if (channel >= 0) {
            const auto& paint = samples_[static_cast<size_t>(channel)].paint;
            const auto mixed = [](const pdffix::InkComponent& ink) {
                return ink.state == pdffix::InkValueState::Mixed || ink.state == pdffix::InkValueState::MixedPresence;
            };
            message = paint.mixedSpaces || std::any_of(paint.components.begin(), paint.components.end(), mixed)
                ? tr("Mixed source paint. Choose a uniform channel or select one object.")
                : tr("This paint is unavailable as a DeviceCMYK match sample.");
        } else {
            message = tr("A uniform observed DeviceCMYK sample is required.");
        }
    }
    apply_->setEnabled(rule_.has_value());
    validation_->setText(message);
    if (spotMode && !replacesSpotWithCmyk()) return;
    QString sum = tr("Nominal process component sum: %1").arg(target
        ? locale().toString(pdffix::replacementProcessSum(*target), 'g', 7) + QStringLiteral("%")
        : QStringLiteral("—"));
    if (profileLimit_ > 0) sum += tr(" / Profile limit: %1%").arg(locale().toString(profileLimit_, 'g', 6));
    sum += tr(". This sum is not final page TAC.");
    const bool overLimit = target && profileLimit_ > 0 && pdffix::replacementProcessSum(*target) > profileLimit_;
    if (overLimit)
        sum += tr("\nAbove profile limit (informational).");
    auto palette = this->palette();
    if (overLimit) palette.setColor(QPalette::WindowText, ThemeManager::instance().tokens().warning);
    sum_->setPalette(palette);
    sum_->setText(sum);
    updateSwatches(target);
}

void InkColourReplacementDialog::updateSwatches(const std::optional<pdffix::CmykComponents>& target) {
    const auto set = [this](QLabel* label, const std::optional<pdffix::CmykComponents>& value, QSize size) {
        const bool proof = display_ && value;
        const auto color = proof ? proofColor(*display_, *value) : QColor();
        label->setPixmap(inkSwatch(label, proof, color, size));
        label->setAccessibleDescription(proof ? tr("ICC proof: %1").arg(color.name()) : tr("Proof unavailable"));
    };
    set(sourceSwatch_, replacesSpotWithCmyk() ? spotSolid_ : source_, QSize(72, 20));
    set(targetSwatch_, target, QSize(72, 20));
    for (size_t i = 0; i < inkSwatches_.size(); ++i) {
        pdffix::CmykComponents solid{};
        solid[i] = 1;
        set(inkSwatches_[i], solid, QSize(16,16));
    }
}
} // namespace librexpress::ui
