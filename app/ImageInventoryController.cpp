// See ImageInventoryController.h for the contract.
#include "ImageInventoryController.h"

#include <QtConcurrent/QtConcurrent>

using namespace pdffix;


namespace {
// Metadata is the document-inventory mode (identity + declared dictionary metadata; the adapter
// and the reader fall back per page exactly as in the single-page scans).
ScanOptions inventoryScanOptions() {
    ScanOptions options;
    options.imageDetail = ImageDetail::Metadata;
    return options;
}
}  // namespace

ImageInventoryController::ImageInventoryController(PdfSeparationEngine* engine,
                                                   const GenerationCounter* generation, QObject* parent)
    : QObject(parent), engine_(engine), generation_(generation) {
    session_ = std::make_unique<ImageInventorySession>(*generation_);
    qRegisterMetaType<InventoryJobProgress>("pdffix::InventoryJobProgress");
    qRegisterMetaType<InventoryJobResult>("pdffix::InventoryJobResult");
    connect(&watcher_, &QFutureWatcher<InventoryJobResult>::finished, this, &ImageInventoryController::onFinished);
}

ImageInventoryController::~ImageInventoryController() { cancelAndWait(); }

void ImageInventoryController::startDocumentScan() {
    std::vector<int> pages;
    {
        // The engine mutex protects pageCount() like every other entry point; a short lock on the
        // UI thread is what the render path already does with sampleInk.
        pages.resize(static_cast<size_t>(engine_->pageCount()));
        for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
    }
    if (pages.empty()) return;
    const std::vector<int> scope = pages;  // copy for the worker before the session takes ownership
    const std::uint64_t requestId = session_->beginRequest(std::move(pages));
    running_ = true;
    const DocumentGeneration generation = generation_->current();
    PdfSeparationEngine* engine = engine_;
    const CancellationToken token = session_->token();
    const std::uint64_t id = requestId;
    auto progressFromWorker = [this, id](const InventoryJobProgress& p) {
        // Worker thread: filter superseded jobs HERE so the UI never sees them (plan §15).
        if (session_->isCurrent(id)) emit progressUpdated(p);
    };
    watcher_.setFuture(QtConcurrent::run([engine, scope, generation, id, token, progressFromWorker]() {
        return runInventoryJob(*engine, scope, inventoryScanOptions(), generation, id, token, progressFromWorker);
    }));
}

void ImageInventoryController::startPageScan(int pageIndex) {
    if (pageIndex < 0 || pageIndex >= engine_->pageCount()) return;
    const std::uint64_t requestId = session_->beginRequest({pageIndex});
    running_ = true;
    const std::vector<int> scope{pageIndex};
    const DocumentGeneration generation = generation_->current();
    PdfSeparationEngine* engine = engine_;
    const CancellationToken token = session_->token();
    const std::uint64_t id = requestId;
    auto progressFromWorker = [this, id](const InventoryJobProgress& p) {
        if (session_->isCurrent(id)) emit progressUpdated(p);
    };
    watcher_.setFuture(QtConcurrent::run([engine, scope, generation, id, token, progressFromWorker]() {
        return runInventoryJob(*engine, scope, inventoryScanOptions(), generation, id, token, progressFromWorker);
    }));
}

void ImageInventoryController::cancel() { session_->requestCancel(); }

void ImageInventoryController::cancelAndWait() {
    if (!running_) return;
    session_->requestCancel();
    watcher_.waitForFinished();  // bounded: at most one page of MuPDF work after the request
}

void ImageInventoryController::onFinished() {
    running_ = false;
    InventoryJobResult result = watcher_.future().takeResult();
    // The acceptance boundary (generation + request id) — the ONLY place a result becomes visible.
    const bool accepted = session_->accept(std::move(result));
    static const InventoryJobResult none{};
    const InventoryJobResult& published = accepted ? *session_->lastAccepted() : none;
    emit scanFinished(accepted, published);
}
