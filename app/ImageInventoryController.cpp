// See ImageInventoryController.h for the contract.
#include "ImageInventoryController.h"

#include <algorithm>

#include <QtConcurrent/QtConcurrent>

using namespace pdffix;

namespace {
constexpr size_t kMaxCacheEntries = 8;
constexpr size_t kMaxCacheBytes = 32u * 1024u * 1024u;

size_t estimateResultBytes(const InventoryJobResult& r) {
    return 4096u + r.inventory.observations.size() * (sizeof(ImageObservation) + 128u) +
           r.inventory.resources.size() * (sizeof(ImageResource) + 256u);
}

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

void ImageInventoryController::setSource(PdfSeparationEngine* engine, DocumentVersion version,
                                         std::uint64_t previewRevision) {
    if (engine != engine_ && running_) {
        cancelAndWait();
    }
    engine_ = engine;
    version_ = version;
    previewRevision_ = previewRevision;
}

void ImageInventoryController::clearCache() { cache_.clear(); }

void ImageInventoryController::invalidatePreviewCache() {
    cache_.erase(std::remove_if(cache_.begin(), cache_.end(),
                                [](const CacheEntry& e) { return e.version == DocumentVersion::Preview; }),
                 cache_.end());
}

size_t ImageInventoryController::cacheEstimatedBytes() const {
    size_t total = 0;
    for (const auto& e : cache_) total += e.estimatedBytes;
    return total;
}

bool ImageInventoryController::tryServeFromCache(bool wholeDocument, int pageIndex) {
    const DocumentGeneration gen = generation_->current();
    for (auto it = cache_.begin(); it != cache_.end(); ++it) {
        if (it->generation == gen && it->version == version_ && it->previewRevision == previewRevision_ &&
            it->wholeDocument == wholeDocument && (wholeDocument || it->pageIndex == pageIndex)) {
            CacheEntry entry = *it;
            // Move to back (most recently used).
            cache_.erase(it);
            cache_.push_back(entry);
            // Cancel and invalidate any superseded background scan without blocking the GUI thread.
            if (running_) {
                cancel();
                session_->beginRequest({});
            }
            acceptedVersion_ = version_;
            acceptedPreviewRevision_ = previewRevision_;
            emit scanFinished(true, entry.result);
            return true;
        }
    }
    return false;
}

void ImageInventoryController::storeInCache(bool wholeDocument, int pageIndex, const InventoryJobResult& result) {
    if (result.status != InventoryStatus::Complete) return;
    const DocumentGeneration gen = result.generation;
    cache_.erase(std::remove_if(cache_.begin(), cache_.end(),
                                [&](const CacheEntry& e) {
                                    return e.generation == gen && e.version == acceptedVersion_ &&
                                           e.previewRevision == acceptedPreviewRevision_ &&
                                           e.wholeDocument == wholeDocument &&
                                           (wholeDocument || e.pageIndex == pageIndex);
                                }),
                 cache_.end());
    const size_t entryBytes = estimateResultBytes(result);
    while (!cache_.empty() && (cache_.size() >= kMaxCacheEntries ||
                               (cacheEstimatedBytes() + entryBytes > kMaxCacheBytes))) {
        cache_.erase(cache_.begin());
    }
    cache_.push_back(
        CacheEntry{gen, acceptedVersion_, acceptedPreviewRevision_, wholeDocument, pageIndex, entryBytes, result});
}

void ImageInventoryController::startDocumentScan() {
    if (!engine_) return;
    if (tryServeFromCache(true, -1)) return;
    std::vector<int> pages;
    {
        // Prefer cached page count (H10) to avoid blocking the GUI thread on the engine mutex.
        const int count = cachedPageCount_ >= 0 ? cachedPageCount_ : engine_->pageCount();
        pages.resize(static_cast<size_t>(std::max(0, count)));
        for (size_t i = 0; i < pages.size(); ++i) pages[i] = static_cast<int>(i);
    }
    if (pages.empty()) return;
    startScanInternal(std::move(pages), true, -1);
}

void ImageInventoryController::startPageScan(int pageIndex) {
    if (!engine_) return;
    const int count = cachedPageCount_ >= 0 ? cachedPageCount_ : engine_->pageCount();
    if (pageIndex < 0 || pageIndex >= count) return;
    if (tryServeFromCache(false, pageIndex)) return;
    startScanInternal({pageIndex}, false, pageIndex);
}

void ImageInventoryController::startScanInternal(std::vector<int> pages, bool wholeDocument, int pageIndex) {
    if (running_) {
        cancelAndWait();  // never detach an in-flight worker on the engine
    }
    const std::vector<int> scope = pages;  // copy for the worker before the session takes ownership
    const std::uint64_t requestId = session_->beginRequest(std::move(pages));
    running_ = true;
    requestVersion_ = version_;
    requestPreviewRevision_ = previewRevision_;
    requestWholeDocument_ = wholeDocument;
    requestPageIndex_ = pageIndex;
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

void ImageInventoryController::cancel() { session_->requestCancel(); }

void ImageInventoryController::cancelAndWait() {
    if (!running_) return;
    session_->requestCancel();
    watcher_.blockSignals(true);
    watcher_.waitForFinished();  // bounded: at most one page of MuPDF work after the request
    watcher_.blockSignals(false);
    running_ = false;
}

void ImageInventoryController::onFinished() {
    running_ = false;
    InventoryJobResult result = watcher_.future().takeResult();
    const bool contextMatches = (requestVersion_ == version_ && requestPreviewRevision_ == previewRevision_);
    // The acceptance boundary (generation + request id + version/revision) — the ONLY place a result becomes visible.
    const bool accepted = contextMatches && session_->accept(std::move(result));
    static const InventoryJobResult none{};
    const InventoryJobResult& published = accepted ? *session_->lastAccepted() : none;
    if (accepted) {
        acceptedVersion_ = requestVersion_;
        acceptedPreviewRevision_ = requestPreviewRevision_;
        storeInCache(requestWholeDocument_, requestPageIndex_, published);
    }
    emit scanFinished(accepted, published);
}
