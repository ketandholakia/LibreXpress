#pragma once

#include <QString>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

namespace librexpress::ui {

class CollapsibleSection;

/**
 * Document-wide fix-ups panel with four persisted collapsible sections:
 * Fix-ups (checkboxes + spot mappings), Bleed, Report, and Legacy replacement
 * rules. Every control, workflow, and pending-preview indication from the
 * previous single-column layout is preserved; no fix-up algorithms live here.
 */
class FixupsPanel : public QWidget {
    Q_OBJECT
public:
    struct FixupCheckState {
        bool hairlines = false;
        bool blackText = false;
        bool dielines = false;
        bool spotMapping = false;
        bool bleed = false;
    };

    explicit FixupsPanel(QWidget* parent = nullptr);

    // --- Fix-ups section ----------------------------------------------------
    FixupCheckState fixupChecks() const;
    void setFixupChecks(const FixupCheckState& state);
    QString spotMappingText() const;
    void setSpotMappingText(const QString& text);

    // --- Bleed section ------------------------------------------------------
    int bleedModeIndex() const;  // 0=mirror, 1=extend, 2=scale
    void setBleedModeIndex(int index);
    void setBleedAmountText(const QString& text);
    QString bleedAmountText() const;

    // --- Report section -----------------------------------------------------
    void setReportText(const QString& text);
    QString reportText() const;
    void clearReport();
    void setPendingPreviewIndicator(bool pending);

    // --- Legacy replacement rules -------------------------------------------
    void setRuleLines(const QStringList& lines);
    QStringList ruleLines() const;
    int currentRuleRow() const;
    bool applyToAllPages() const;

    CollapsibleSection* fixupsSection() const { return fixupsSection_; }
    CollapsibleSection* bleedSection() const { return bleedSection_; }
    CollapsibleSection* reportSection() const { return reportSection_; }
    CollapsibleSection* legacySection() const { return legacySection_; }

signals:
    void fixupCheckToggled();
    void spotMappingChanged();
    void bleedToggled();
    void bleedModeChanged(int index);
    void allPagesToggled();
    void previewAllPagesRequested();
    void saveFixedPdfRequested();
    void previewBleedInViewerRequested();
    void copyReportRequested();
    void removeRuleRequested();
    void clearRulesRequested();
    void saveReplacementsRequested();

private:
    void updatePendingBadge();

    CollapsibleSection* fixupsSection_ = nullptr;
    CollapsibleSection* bleedSection_ = nullptr;
    CollapsibleSection* reportSection_ = nullptr;
    CollapsibleSection* legacySection_ = nullptr;

    QCheckBox* fixHairlines_ = nullptr;
    QCheckBox* fixBlackText_ = nullptr;
    QCheckBox* fixDielines_ = nullptr;
    QCheckBox* fixSpots_ = nullptr;
    QPlainTextEdit* spotMappingEdit_ = nullptr;

    QCheckBox* fixBleed_ = nullptr;
    QComboBox* bleedModeCombo_ = nullptr;
    QLabel* bleedAmountLabel_ = nullptr;
    QPushButton* previewFixupsButton_ = nullptr;
    QPushButton* saveFixupsButton_ = nullptr;
    QPushButton* bleedPreviewButton_ = nullptr;

    QPlainTextEdit* fixupReportEdit_ = nullptr;
    QPushButton* copyFixupsButton_ = nullptr;
    bool pendingPreview_ = false;

    QListWidget* rulesList_ = nullptr;
    QCheckBox* allPagesCheck_ = nullptr;
    QPushButton* removeRuleButton_ = nullptr;
    QPushButton* clearRulesButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
};

}  // namespace librexpress::ui
