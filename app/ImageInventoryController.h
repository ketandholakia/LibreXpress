// Phase 7.4: MainWindow-side orchestration of the document-wide image inventory.
//
// MINIMAL INTEGRATION (plan §15): this class wires the Qt-free backend (core/ImageInventory.h)
// into the application's established threading pattern — exactly the pattern MainWindow already
// uses for rendering and document preflight (QtConcurrent::run + QFutureWatcher, raw engine
// pointer captured, UI updates only through queued signals on the owner thread). The Images dock
// (Phase 7.6) will call startDocumentScan()/startPageScan() and consume the signals; nothing in
// the 7.4 UI calls them yet.
//
// Ownership and lifetime contract (verified by the Qt-free lifecycle tests; mirrored here):
//   * The session rejects any result whose request id or DocumentGeneration is stale, at the
//     acceptance boundary (onFinished, on the UI thread) — a finished old scan can never replace
//     a newer one and a closed/replaced document can never publish into the new one.
//   * cancelAndWait() must be called BEFORE the engine is closed, replaced or destroyed (close
//     path, destructor). It cancels the current request and blocks until the worker returns;
//     cancellation is page-granular, so this waits at most one page of MuPDF work.
//   * No QWidget pointer is captured by the worker; results are plain data moved across threads.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <QObject>
#include <QFutureWatcher>

#include "Cancellation.h"
#include "ImageInventory.h"
#include "PdfSeparationEngine.h"

class ImageInventoryController : public QObject {
    Q_OBJECT
public:
    /** Does not take ownership of `engine` or `generation`; both must outlive cancelAndWait(). */
    ImageInventoryController(pdffix::PdfSeparationEngine* engine, const pdffix::GenerationCounter* generation,
                             QObject* parent = nullptr);
    ~ImageInventoryController() override;

    bool isRunning() const { return running_; }

    /** Updates the active engine and version/revision context (cancels and waits if engine changes). */
    void setSource(pdffix::PdfSeparationEngine* engine, pdffix::DocumentVersion version,
                   std::uint64_t previewRevision);
    /** Caches the document's page count so GUI-thread scans avoid locking the engine mutex. */
    void setPageCount(int count) { cachedPageCount_ = count; }
    int cachedPageCount() const { return cachedPageCount_; }
    pdffix::DocumentVersion sourceVersion() const { return version_; }
    std::uint64_t sourcePreviewRevision() const { return previewRevision_; }
    pdffix::DocumentVersion acceptedVersion() const { return acceptedVersion_; }
    std::uint64_t acceptedPreviewRevision() const { return acceptedPreviewRevision_; }

    void clearCache();
    void invalidatePreviewCache();
    size_t cacheEntryCount() const { return cache_.size(); }
    size_t cacheEstimatedBytes() const;

public slots:
    /** Scans the whole document (Metadata detail). Supersedes any running scan. */
    void startDocumentScan();
    /** Scans one page (Metadata detail). Supersedes any running scan. */
    void startPageScan(int pageIndex);
    /** Cooperative cancel of the current request (page-granular; see core/ImageInventory.h). */
    void cancel();

signals:
    /** Per-page progress of the CURRENT request; superseded jobs are filtered out here. */
    void progressUpdated(pdffix::InventoryJobProgress progress);
    /**
     * `accepted` is true when the result became the visible inventory of the current document;
     * `result` then carries that accepted result (empty when rejected: a stale result is never
     * published, and the receiver can show a Superseded state for the current request).
     */
    void scanFinished(bool accepted, const pdffix::InventoryJobResult& result);

public:
    /** Cancel + block until the worker returned. Call before touching the engine's document. */
    void cancelAndWait();

private:
    struct CacheEntry {
        pdffix::DocumentGeneration generation = 0;
        pdffix::DocumentVersion version = pdffix::DocumentVersion::Original;
        std::uint64_t previewRevision = 0;
        bool wholeDocument = false;
        int pageIndex = -1;
        size_t estimatedBytes = 0;
        pdffix::InventoryJobResult result;
    };

    void startScanInternal(std::vector<int> pages, bool wholeDocument, int pageIndex);
    bool tryServeFromCache(bool wholeDocument, int pageIndex);
    void storeInCache(bool wholeDocument, int pageIndex, const pdffix::InventoryJobResult& result);
    void onFinished();

    pdffix::PdfSeparationEngine* engine_;
    const pdffix::GenerationCounter* generation_;
    pdffix::DocumentVersion version_ = pdffix::DocumentVersion::Original;
    std::uint64_t previewRevision_ = 0;
    pdffix::DocumentVersion requestVersion_ = pdffix::DocumentVersion::Original;
    std::uint64_t requestPreviewRevision_ = 0;
    bool requestWholeDocument_ = false;
    int requestPageIndex_ = -1;
    pdffix::DocumentVersion acceptedVersion_ = pdffix::DocumentVersion::Original;
    std::uint64_t acceptedPreviewRevision_ = 0;
    std::unique_ptr<pdffix::ImageInventorySession> session_;
    QFutureWatcher<pdffix::InventoryJobResult> watcher_;
    int cachedPageCount_ = -1;
    bool running_ = false;
    std::vector<CacheEntry> cache_;
};

Q_DECLARE_METATYPE(pdffix::InventoryJobProgress)
Q_DECLARE_METATYPE(pdffix::InventoryJobResult)
