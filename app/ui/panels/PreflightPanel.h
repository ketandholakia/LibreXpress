#pragma once

#include <QString>
#include <QVector>
#include <QWidget>

#include "Preflight.h"
#include "PreflightLimitEdit.h"

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QToolButton;
class QTreeWidget;

namespace librexpress::ui {

class CollapsibleSection;
class SectionHeader;

/** Typed presentation row for one preflight finding. */
struct PreflightFindingRow {
    pdffix::Severity severity = pdffix::Severity::Info;
    QString message;
    int objectCount = 0;
};

/**
 * Preflight panel separating configurable limits (collapsible) from findings,
 * real severity counts/filtering (no synthetic "Passed" count), explicit empty/
 * checking/clean states, and report actions.
 *
 * Host (MainWindow) keeps full ownership of preflight algorithms, profile state,
 * selection updates, and report export.
 */
class PreflightPanel : public QWidget {
    Q_OBJECT
public:
    enum class State {
        NoDocument,
        NotChecked,
        Checking,
        NoObjects,
        Ready,
    };

    enum class SeverityFilter {
        All,
        Error,
        Warning,
        Info,
    };

    struct LimitsData {
        double maxTacPercent = 300.0;
        double minLineWidthPt = 0.25;
        // Three independent image-resolution limits (Phase 7.1: no single control may overwrite the others).
        int minColorImagePpi = 300;
        int minGrayImagePpi = 300;
        int minBitmapImagePpi = 600;
        double minBleedMm = 3.0;
        bool flagRgb = true;

        /** The value of one field in profile units (bleed converted from mm to points). */
        double profileValue(pdffix::PreflightLimitField field) const;
    };

    explicit PreflightPanel(QWidget* parent = nullptr);

    void setLimits(const LimitsData& limits);
    LimitsData limits() const;

    bool isTacHighlightEnabled() const;
    double tacThresholdPercent() const;
    double colorTolerancePercent() const;

    void setState(State state);
    State state() const { return state_; }

    /** Replaces the displayed findings for `pageNumber` (1-based). */
    void setFindings(int pageNumber, const QVector<PreflightFindingRow>& rows);
    void clearFindings(State nextState = State::NoDocument);
    /** The shown findings are preliminary: ink coverage is still being measured. */
    void setInkCheckPending(bool pending);
    bool isInkCheckPending() const { return inkCheckPending_; }

    void setSeverityFilter(SeverityFilter filter);
    SeverityFilter severityFilter() const { return filter_; }
    int visibleFindingCount() const;
    int totalFindingCount() const;
    int errorCount() const { return errorCount_; }
    int warningCount() const { return warningCount_; }
    int infoCount() const { return infoCount_; }

    CollapsibleSection* limitsSection() const { return limitsSection_; }

signals:
    /** Emitted after any user edit of a limit (kept for listeners that only need "something changed"). */
    void limitsChanged();
    /** Emitted first, for the single limit the user edited. Not emitted by setLimits(). */
    void limitEdited(pdffix::PreflightLimitField field);
    void tacHighlightChanged();
    void findingActivated(int findingIndex);
    void copyReportRequested();
    void checkAllPagesRequested();
    void exportReportRequested();
    void pdfxCheckRequested();

private:
    void applyFilter();
    void recolorItems();
    void updateFilterLabels();
    void updateStateDisplay();

    bool syncing_ = false;
    State state_ = State::NoDocument;
    SeverityFilter filter_ = SeverityFilter::All;
    int pageNumber_ = 0;
    bool inkCheckPending_ = false;
    int errorCount_ = 0;
    int warningCount_ = 0;
    int infoCount_ = 0;

    CollapsibleSection* limitsSection_ = nullptr;
    QCheckBox* tacCheck_ = nullptr;
    QDoubleSpinBox* tacSpin_ = nullptr;
    QDoubleSpinBox* toleranceSpin_ = nullptr;
    QDoubleSpinBox* lineSpin_ = nullptr;
    QSpinBox* colorPpiSpin_ = nullptr;
    QSpinBox* grayPpiSpin_ = nullptr;
    QSpinBox* bitmapPpiSpin_ = nullptr;
    QDoubleSpinBox* bleedSpin_ = nullptr;
    QCheckBox* rgbCheck_ = nullptr;

    SectionHeader* findingsHeader_ = nullptr;
    QLabel* summaryLabel_ = nullptr;
    QWidget* filterRow_ = nullptr;
    QToolButton* filterAllButton_ = nullptr;
    QToolButton* filterErrorsButton_ = nullptr;
    QToolButton* filterWarningsButton_ = nullptr;
    QToolButton* filterInfoButton_ = nullptr;
    QTreeWidget* findingsTree_ = nullptr;
    QLabel* emptyStateLabel_ = nullptr;

    QPushButton* copyButton_ = nullptr;
    QPushButton* allPagesButton_ = nullptr;
    QPushButton* pdfxButton_ = nullptr;
    QPushButton* exportButton_ = nullptr;
};

}  // namespace librexpress::ui
