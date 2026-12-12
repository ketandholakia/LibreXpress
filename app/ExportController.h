#pragma once

#include <memory>
#include <string>

#include "Cancellation.h"
#include "export/ExportJob.h"
#include "export/ExportSource.h"
#include "export/TiffExportBackend.h"

#include <QObject>
#include <QFutureWatcher>

class ExportController final : public QObject {
    Q_OBJECT
public:
    struct Inspection {
        bool ok = false;
        std::uint64_t requestId = 0;
        pdffix::pexport::SourceIdentity source;
        pdffix::pexport::DocumentFacts facts;
        std::vector<pdffix::pexport::ExportIssue> issues;
        std::string errorCode;
        std::string error;
        std::shared_ptr<pdffix::pexport::SourceSnapshot> snapshot;
    };

    explicit ExportController(const pdffix::GenerationCounter* generations,
                              QObject* parent = nullptr);
    ~ExportController() override;

    bool isInspecting() const { return inspectWatcher_.isRunning(); }
    bool isExporting() const { return jobWatcher_.isRunning(); }
    bool isRunning() const { return isInspecting() || isExporting(); }
    const Inspection* inspection() const { return inspection_.get(); }
    bool inspectionCurrent() const;

    void inspect(const pdffix::pexport::SourceRef& source);
    bool startExport(const pdffix::pexport::ExportSettings& settings);
    void cancel();
    void cancelAndWait();

signals:
    void inspectionFinished(const ExportController::Inspection& inspection);
    void progressUpdated(const pdffix::pexport::ExportProgress& progress);
    void exportFinished(const pdffix::pexport::ExportResult& result);

private slots:
    void onInspectionFinished();
    void onExportFinished();

private:
    const pdffix::GenerationCounter* generations_ = nullptr; // borrowed; owner outlives this controller
    std::uint64_t nextRequestId_ = 1;
    pdffix::CancellationSource cancellation_;
    QFutureWatcher<std::shared_ptr<Inspection>> inspectWatcher_;
    QFutureWatcher<pdffix::pexport::ExportResult> jobWatcher_;
    std::shared_ptr<Inspection> inspection_;
    std::shared_ptr<pdffix::pexport::ExportJob> job_;
};

Q_DECLARE_METATYPE(ExportController::Inspection)
Q_DECLARE_METATYPE(pdffix::pexport::ExportProgress)
Q_DECLARE_METATYPE(pdffix::pexport::ExportResult)
