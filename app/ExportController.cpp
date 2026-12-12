#include "ExportController.h"

#include <exception>

#include <QDir>
#include <QPointer>
#include <QtConcurrent/QtConcurrent>

using namespace pdffix::pexport;

ExportController::ExportController(const pdffix::GenerationCounter* generations, QObject* parent)
    : QObject(parent), generations_(generations) {
    qRegisterMetaType<Inspection>();
    qRegisterMetaType<ExportProgress>();
    qRegisterMetaType<ExportResult>();
    connect(&inspectWatcher_, &QFutureWatcher<std::shared_ptr<Inspection>>::finished,
            this, &ExportController::onInspectionFinished);
    connect(&jobWatcher_, &QFutureWatcher<ExportResult>::finished,
            this, &ExportController::onExportFinished);
}

ExportController::~ExportController() {
    cancelAndWait();
    if (job_) job_->detachCallbacks();
}

void ExportController::inspect(const SourceRef& source) {
    if (isRunning()) return;
    inspection_.reset();
    cancellation_ = pdffix::CancellationSource();
    const pdffix::CancellationToken token = cancellation_.token();
    const std::uint64_t requestId = nextRequestId_++;
    const std::string tempRoot = QDir::tempPath().toUtf8().toStdString();
    const auto* generations = generations_;
    inspectWatcher_.setFuture(QtConcurrent::run([source, tempRoot, generations, token, requestId]() {
        auto result = std::make_shared<Inspection>();
        result->requestId = requestId;
        try {
            std::unique_ptr<SourceSnapshot> uniqueSnapshot;
            std::string error;
            const SnapshotStatus ss = acquireSnapshot(makeWinFileOps(), source, tempRoot, generations,
                                                      token, &uniqueSnapshot, &error);
            if (ss != SnapshotStatus::Ok) {
                result->errorCode = std::string("source.") + toString(ss);
                result->error = std::move(error);
                return result;
            }
            result->snapshot = std::shared_ptr<SourceSnapshot>(std::move(uniqueSnapshot));
            result->source = result->snapshot->identity();
            ExportSettings settings;
            settings.source = source;
            settings.source.path = result->snapshot->path();
            settings.source.expectedSha256 = result->source.sha256;
            TiffExportBackend backend;
            const BackendStatus status = backend.inspect(result->snapshot->path(), settings,
                                                         &result->facts, token);
            result->issues = backend.takeWarnings();
            if (!status.isOk()) {
                result->errorCode = status.code;
                result->error = status.message;
                result->snapshot.reset();
                return result;
            }
            result->ok = true;
        } catch (const std::exception& e) {
            result->errorCode = "inspection.exception";
            result->error = e.what();
            result->snapshot.reset();
        } catch (...) {
            result->errorCode = "inspection.exception";
            result->error = "Unknown exception while inspecting the export source.";
            result->snapshot.reset();
        }
        return result;
    }));
}

bool ExportController::startExport(const ExportSettings& requested) {
    if (isRunning() || !inspection_ || !inspection_->ok || !inspection_->snapshot ||
        !inspectionCurrent()) return false;

    ExportSettings settings = requested;
    // ExportJob creates its own verified snapshot from this already immutable, inspected source.
    // It deliberately has no viewer-generation pointer: after this snapshot was accepted, page
    // navigation or preview replacement cannot change the pixels this request names.
    settings.source.path = inspection_->snapshot->path();
    settings.source.expectedSha256 = inspection_->source.sha256;
    cancellation_ = pdffix::CancellationSource();

    ExportJobConfig config;
    config.settings = settings;
    config.backend = std::make_shared<TiffExportBackend>();
    config.tempRoot = QDir::tempPath().toUtf8().toStdString();
    config.generations = nullptr;
    config.jobId = inspection_->requestId;
    QPointer<ExportController> self(this);
    config.onProgress = [self](const ExportProgress& progress) {
        if (self) emit self->progressUpdated(progress);
    };
    job_ = std::make_shared<ExportJob>(std::move(config));
    const auto job = job_;
    jobWatcher_.setFuture(QtConcurrent::run([job]() { return job->run(); }));
    return true;
}

bool ExportController::inspectionCurrent() const {
    return inspection_ && (!generations_ || inspection_->source.generation == generations_->current());
}

void ExportController::cancel() {
    cancellation_.requestCancel();
    if (job_) job_->cancel();
}

void ExportController::cancelAndWait() {
    cancel();
    if (inspectWatcher_.isRunning()) {
        inspectWatcher_.blockSignals(true);
        inspectWatcher_.waitForFinished();
        inspectWatcher_.blockSignals(false);
        const auto result = inspectWatcher_.future().result();
        if (result) result->snapshot.reset();
    }
    if (jobWatcher_.isRunning()) {
        jobWatcher_.blockSignals(true);
        jobWatcher_.waitForFinished();
        jobWatcher_.blockSignals(false);
        if (job_) job_->detachCallbacks();
    }
    job_.reset();
    inspection_.reset();
}

void ExportController::onInspectionFinished() {
    auto result = inspectWatcher_.result();
    if (!result) return;
    if (result->requestId + 1 != nextRequestId_) return;
    if (result->ok && generations_ && result->source.generation != generations_->current()) {
        result->ok = false;
        result->errorCode = "source.stale_generation";
        result->error = "The document changed during source inspection. Close and reopen Export for Print.";
        result->snapshot.reset();
    }
    if (result->ok) inspection_ = result;
    emit inspectionFinished(*result);
}

void ExportController::onExportFinished() {
    const ExportResult result = jobWatcher_.result();
    if (job_) job_->detachCallbacks();
    job_.reset();
    emit exportFinished(result);
}
