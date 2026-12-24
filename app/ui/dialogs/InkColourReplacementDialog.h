#pragma once

#include "ColourReplacementEditorModel.h"
#include "SpotInkUse.h"

#include <QDialog>
#include <memory>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

namespace pdffix { class CmykDisplayTransform; }

namespace librexpress::ui {

class InkColourReplacementDialog : public QDialog {
    Q_OBJECT
public:
    struct Sample {
        QString label;
        pdffix::InkChannelInspection paint;
    };

    InkColourReplacementDialog(std::vector<Sample> samples,
                               const pdffix::InkInspectionInventory& inventory,
                               std::shared_ptr<const pdffix::CmykDisplayTransform> display,
                               double profileLimit, float tolerance, QWidget* parent,
                               QString sourceRestriction = {}, pdffix::SpotTintEligibility spot = {},
                               QString overprintRestriction = {},
                               std::optional<pdffix::SpotInkReport> spotInks = {});
    const std::optional<pdffix::ReplaceRule>& rule() const { return rule_; }

private:
    void reset();
    void updateSample();
    /** Shows the fields for the chosen spot edit: its tint, or CMYK values instead of the ink. */
    void updateSpotAction();
    bool replacesSpotWithCmyk() const;
    void updateDraft();
    void updateSwatches(const std::optional<pdffix::CmykComponents>& target);
    QString formatPercent(float value) const;

    std::vector<Sample> samples_;
    pdffix::InkInspectionInventory inventory_;
    std::shared_ptr<const pdffix::CmykDisplayTransform> display_;
    double profileLimit_;
    float tolerance_;
    QString sourceRestriction_;
    QString overprintRestriction_;
    pdffix::SpotTintEligibility spot_;
    const pdffix::InkComponent* spotSample_ = nullptr;
    QWidget* processPanel_ = nullptr;
    QWidget* spotPanel_ = nullptr;
    QLabel* spotIdentity_ = nullptr;
    QLabel* spotBefore_ = nullptr;
    QLabel* criteria_ = nullptr;
    QLineEdit* spotTarget_ = nullptr;
    QLabel* spotReason_ = nullptr;
    QLabel* spotTintLabel_ = nullptr;
    QLabel* spotActionLabel_ = nullptr;
    QComboBox* spotAction_ = nullptr;
    /** Set only while Edit > Allow replacing spot colours with CMYK is on. */
    std::optional<pdffix::SpotInkReport> spotInks_;
    std::string spotName_;
    std::optional<pdffix::CmykComponents> spotSolid_;
    QString spotRestriction_;
    std::optional<pdffix::CmykComponents> source_;
    std::optional<pdffix::ReplaceRule> rule_;
    std::array<QLabel*, 4> sourceValues_{};
    std::array<QLabel*, 4> inkSwatches_{};
    std::array<QLineEdit*, 4> targetValues_{};
    QComboBox* sourceChannel_ = nullptr;
    QLabel* sourceSpace_ = nullptr;
    QLabel* observedOverprint_ = nullptr;
    QComboBox* fillOverprint_ = nullptr;
    QComboBox* strokeOverprint_ = nullptr;
    QComboBox* opmMode_ = nullptr;
    QComboBox* channelScope_ = nullptr;
    QLabel* sourceSwatch_ = nullptr;
    QLabel* targetSwatch_ = nullptr;
    QLabel* sum_ = nullptr;
    QLabel* validation_ = nullptr;
    QTreeWidget* rows_ = nullptr;
    QPushButton* apply_ = nullptr;
    int openingIndex_ = 0;
};

} // namespace librexpress::ui
