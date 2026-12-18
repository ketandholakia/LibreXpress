#pragma once

#include <QDialog>
#include <QJsonObject>
#include <functional>

#include "ExportController.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;

namespace librexpress::ui {

/** Focused native TIFF export dialog. The Qt-free planner/backend remain authoritative. */
class ExportForPrintDialog final : public QDialog {
    Q_OBJECT
public:
    struct Sources {
        pdffix::pexport::SourceRef original;
        bool previewAvailable = false;
        pdffix::pexport::SourceRef acceptedPreview;
        int currentPageIndex = 0;
    };

    ExportForPrintDialog(const Sources& sources, const pdffix::GenerationCounter* generations,
                         QWidget* parent = nullptr);
    ~ExportForPrintDialog() override;

    void setVisibleViewerInks(const std::vector<pdffix::pexport::InkIdentity>& inks);
    void cancelAndWait();

protected:
    void reject() override;

private slots:
    void beginInspection();
    void onInspectionFinished(const ExportController::Inspection& result);
    void onProgress(const pdffix::pexport::ExportProgress& progress);
    void onExportFinished(const pdffix::pexport::ExportResult& result);

private:
    pdffix::pexport::ExportSettings settingsFromControls() const;
    void updateModeControls();
    void updatePlan();
    void showResult(const pdffix::pexport::ExportResult& result);
    void setBusyText(const QString& text);
    void updateInkRows();
    QString sourceDescription() const;

    Sources sources_;
    ExportController* controller_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QWidget* settingsPage_ = nullptr;
    QWidget* progressPage_ = nullptr;
    QWidget* resultPage_ = nullptr;
    QComboBox* sourceCombo_ = nullptr;
    QComboBox* presetCombo_ = nullptr;
    QLabel* presetDescriptionLabel_ = nullptr;
    QPushButton* deletePresetButton_ = nullptr;
    QString activePresetId_;
    QString activePresetDisplay_;
    QString activePresetBaseDesc_;
    QJsonObject activePresetSnapshot_;
    std::function<QJsonObject()> currentPresetValues_;
    QRadioButton* currentPage_ = nullptr;
    QRadioButton* allPages_ = nullptr;
    QRadioButton* rangePages_ = nullptr;
    QLineEdit* rangeEdit_ = nullptr;
    QLabel* pageSummary_ = nullptr;
    QComboBox* boxCombo_ = nullptr;
    QComboBox* colorCombo_ = nullptr;
    QComboBox* layoutCombo_ = nullptr;
    QComboBox* depthCombo_ = nullptr;
    QSpinBox* thresholdSpin_ = nullptr;
    QComboBox* compressionCombo_ = nullptr;
    QComboBox* containerCombo_ = nullptr;
    QComboBox* strategyCombo_ = nullptr;
    QSpinBox* dpiSpin_ = nullptr;
    QComboBox* polarityCombo_ = nullptr;
    QComboBox* photoCombo_ = nullptr;
    QCheckBox* negativeCheck_ = nullptr;
    QCheckBox* mirrorHCheck_ = nullptr;
    QCheckBox* mirrorVCheck_ = nullptr;
    QCheckBox* aaCheck_ = nullptr;
    QComboBox* techInkPolicyCombo_ = nullptr;
    QCheckBox* ackTechFoldCheck_ = nullptr;
    QString ackTechFoldKey_;
    QString pendingTechFoldKey_;
    QComboBox* missingInkCombo_ = nullptr;
    QTableWidget* inkTable_ = nullptr;
    QLineEdit* folderEdit_ = nullptr;
    QLineEdit* baseNameEdit_ = nullptr;
    QLabel* planSummary_ = nullptr;
    QLabel* planFiles_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QPushButton* cancelButton_ = nullptr;
    QPushButton* exportButton_ = nullptr;
    QPushButton* closeButton_ = nullptr;
    QPushButton* browseButton_ = nullptr;
    bool closingAfterCancel_ = false;
    std::vector<pdffix::pexport::InkIdentity> viewerInks_;
};

}  // namespace librexpress::ui
