// QR-7: App-Layer Lifecycle, Cancellation, Stale-State, and Responsiveness Qualification Suite.
// Covers M12, M13, M14, M15, M16, M17, H10, and empirical M20 ICC order verification.

#include "export_tiff_test_support.h"
#include "ImageInventoryController.h"
#include "MainWindow.h"
#include "ui/panels/FixupsPanel.h"
#include "ui/panels/PreflightPanel.h"
#include "ui/widgets/StatusInfoBar.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QMessageBox>
#include <QSemaphore>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace fs = std::filesystem;

#define CHECK(x)                                                                          \
    do {                                                                                  \
        if (!(x)) {                                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);             \
            std::exit(1);                                                                 \
        }                                                                                 \
    } while (0)

struct QualityQr7TestAccess {
    static void waitIdle(MainWindow& w, int timeoutMs = 15000) {
        QElapsedTimer t;
        t.start();
        while ((w.busy_ || w.docBusy_ || w.replaceBusy_ || w.fixupBusy_ ||
                (w.imageInventoryController_ && w.imageInventoryController_->isRunning())) &&
               t.elapsed() < timeoutMs) {
            QApplication::processEvents();
        }
        CHECK(!w.busy_ && !w.docBusy_ && !w.replaceBusy_ && !w.fixupBusy_);
    }

    static QString currentPath(const MainWindow& w) { return w.currentPath_; }
    static int pageCount(const MainWindow& w) { return w.pageCount_; }
    static int enginePageCount(MainWindow& w) { return w.engine_.pageCount(); }
    static bool havePage(const MainWindow& w) { return w.havePage_; }
    static void setBusy(MainWindow& w, bool b) { w.busy_ = b; }
    static bool pendingPreviewClose(const MainWindow& w) { return w.pendingPreviewClose_; }
    static void loadPreview(MainWindow& w, const QString& path) {
        std::string err;
        CHECK(w.previewEngine_.loadDocument(path.toUtf8().toStdString(), &err));
        w.previewLoaded_ = true;
        w.showingPreview_ = false;
    }
    static int previewPageCount(MainWindow& w) { return w.previewEngine_.pageCount(); }
    static void closePreviewSafely(MainWindow& w) { w.closePreviewEngineSafely(); }
    static void finishPreviewSwap(MainWindow& w) { w.finishPreviewSwap(); }
    static void setShowingPreview(MainWindow& w, bool v) { w.showingPreview_ = v; }
    static bool showingPreview(const MainWindow& w) { return w.showingPreview_; }

    static void seedPartialDocReport(MainWindow& w, int totalPages, int donePages, bool cancelled,
                                     pdffix::DocumentGeneration gen) {
        w.docReports_.clear();
        for (int i = 0; i < donePages; ++i) {
            pdffix::PageReport r;
            r.pageIndex = i;
            r.scanned = true;
            pdffix::PreflightFinding f;
            f.severity = pdffix::Severity::Warning;
            f.code = "test-warning";
            f.message = "QR7 test finding";
            if (!w.objects_.objects.empty()) f.objectIds.push_back(w.objects_.objects.front().id);
            r.findings.push_back(std::move(f));
            w.docReports_.push_back(std::move(r));
        }
        w.docReportPageCount_ = totalPages;
        w.docCancelled_ = cancelled;
        w.docReportGeneration_ = gen;
    }

    static pdffix::DocumentGeneration currentGen(const MainWindow& w) {
        return w.inventoryGeneration_.current();
    }
    static void bumpGen(MainWindow& w) { w.inventoryGeneration_.bump(); }
    static void showDocReport(MainWindow& w) { w.showDocumentReport(); }
    static QString docSummaryText(const MainWindow& w) {
        return w.docSummary_ ? w.docSummary_->text() : QString();
    }
    static void activateFirstDocFinding(MainWindow& w) {
        CHECK(w.docTree_ && w.docTree_->topLevelItemCount() > 0);
        auto* pageNode = w.docTree_->topLevelItem(0);
        CHECK(pageNode && pageNode->childCount() > 0);
        w.onDocFindingActivated(pageNode->child(0));
    }
    static bool hasSelection(const MainWindow& w) { return !w.selected_.empty(); }
    static void clearSelection(MainWindow& w) { w.selected_.clear(); w.primary_ = -1; }
    static QString hoverReadout(MainWindow& w) {
        w.onHoverPoint({w.page_.widthPx / 2.0, w.page_.heightPx / 2.0});
        return w.statusInfoBar_ ? w.statusInfoBar_->readoutText() : QString();
    }
    static bool isInventoryRunning(const MainWindow& w) {
        return w.imageInventoryController_ && w.imageInventoryController_->isRunning();
    }
    static void startFixupPreviewAsync(MainWindow& w) { w.previewDocumentFixups(); }
    static void selectHairlineFixup(MainWindow& w, bool on) {
        auto checks = w.fixupsPanel_->fixupChecks();
        checks.hairlines = on;
        checks.blackText = checks.dielines = checks.spotMapping = checks.bleed = false;
        w.fixupsPanel_->setFixupChecks(checks);
    }
    static QString fixupReportText(const MainWindow& w) { return w.fixupsPanel_->reportText(); }
    static bool fixupBusy(const MainWindow& w) { return w.fixupBusy_; }

    static bool inkBusy(const MainWindow& w) { return w.inkBusy_; }
    static bool inkPending(const MainWindow& w) {
        CHECK(w.inkPending_ == w.preflightPanel_->isInkCheckPending());
        return w.inkPending_;
    }
    static void waitInk(MainWindow& w) {
        QElapsedTimer t;
        t.start();
        while ((w.busy_ || w.inkBusy_ || w.inkPending_) && t.elapsed() < 30000) QApplication::processEvents();
        CHECK(!w.busy_ && !w.inkBusy_ && !w.inkPending_);
    }
    static const std::vector<pdffix::PreflightFinding>& findings(const MainWindow& w) { return w.findings_; }
    /** What the all-pages check reports for the shown page. */
    static std::vector<pdffix::PreflightFinding> allPagesFindings(MainWindow& w) {
        const auto reports = pdffix::preflightDocument(w.engine_, w.activeProfile_, nullptr, {}, {}, w.viewerUsage_);
        return reports.at(static_cast<size_t>(w.pageIndex_)).findings;
    }
    static void goToPage(MainWindow& w, int index) { w.pageIndex_ = index; w.renderCurrentPage(); }
    static void render(MainWindow& w) { w.renderCurrentPage(); }
    static void editTacLimit(MainWindow& w, float percent) {
        w.activeProfile_.limits.maxTacPercent = percent;
        w.runPreflightChecks();
    }
    static void enableTacRule(MainWindow& w, bool on) {
        w.activeProfile_.rules["tac"].enabled = on;
        w.runPreflightChecks();
    }
    static size_t reportFindingCount(const MainWindow& w) { return w.currentPageReportFindings().size(); }
};

namespace {

void writeFile(const QString& path, const std::string& bytes) {
    std::ofstream f(path.toStdString(), std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    CHECK(f.good());
}

// Accepts modal message boxes while alive (they would otherwise block the test forever)
// and records their text, so a test can assert exactly which dialogs appeared.
class DialogDismisser {
public:
    DialogDismisser() {
        timer_.setInterval(20);
        QObject::connect(&timer_, &QTimer::timeout, [this]() {
            if (auto* mb = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                texts_ << mb->text();
                mb->accept();
            }
        });
        timer_.start();
    }
    const QStringList& texts() const { return texts_; }

private:
    QTimer timer_;
    QStringList texts_;
};

// M12: Cache hit while a prior async scan is in flight must advance requestId so the
// late cancelled result is rejected without blocking the GUI thread in cancelAndWait().
void testM12CacheHitInvalidatesStaleJob(const QString& pdfPath) {
    pdffix::PdfSeparationEngine engine;
    std::string err;
    CHECK(engine.loadDocument(pdfPath.toUtf8().toStdString(), &err));
    pdffix::GenerationCounter gen;
    gen.bump();
    ImageInventoryController ctrl(&engine, &gen);
    ctrl.setPageCount(engine.pageCount());

    int acceptedCount = 0;
    int rejectedCount = 0;
    pdffix::InventoryJobResult lastAccepted;
    QObject::connect(&ctrl, &ImageInventoryController::scanFinished,
                     [&](bool accepted, const pdffix::InventoryJobResult& r) {
                         if (accepted) {
                             ++acceptedCount;
                             lastAccepted = r;
                         } else {
                             ++rejectedCount;
                         }
                     });

    // Populate cache for page 0
    ctrl.startPageScan(0);
    QElapsedTimer t;
    t.start();
    while (ctrl.isRunning() && t.elapsed() < 10000) QApplication::processEvents();
    CHECK(acceptedCount == 1);
    CHECK(lastAccepted.status == pdffix::InventoryStatus::Complete);
    CHECK(ctrl.cacheEntryCount() == 1);

    // Block page 1 worker while it runs, then serve page 0 from cache.
    QSemaphore workerStarted;
    QSemaphore releaseWorker;
    pdffix::inventory_testing::setPageStepHook([&](std::uint64_t, int pageIndex) {
        if (pageIndex == 1) {
            workerStarted.release();
            releaseWorker.acquire();
        }
        return false;
    });

    ctrl.startPageScan(1);
    CHECK(workerStarted.tryAcquire(1, 5000));
    CHECK(ctrl.isRunning());

    // Cache hit for page 0 while page 1 is still running: must return immediately
    // with the cached Complete result and invalidate page 1's requestId!
    acceptedCount = 0;
    ctrl.startPageScan(0);
    CHECK(acceptedCount == 1);
    CHECK(lastAccepted.status == pdffix::InventoryStatus::Complete);
    CHECK(lastAccepted.inventory.requestedPages.size() == 1 && lastAccepted.inventory.requestedPages[0] == 0);

    // Release page 1 worker; its late cancelled completion must NOT be accepted!
    releaseWorker.release();
    t.restart();
    while (ctrl.isRunning() && t.elapsed() < 10000) QApplication::processEvents();
    pdffix::inventory_testing::setPageStepHook({});

    CHECK(acceptedCount == 1);  // late cancelled job did NOT overwrite cache hit
    CHECK(lastAccepted.status == pdffix::InventoryStatus::Complete);
    CHECK(rejectedCount >= 1);
}

// M20: Empirical verify-first test for ICC order dependence (scan->render vs render->scan).
void testM20IccOrderIndependence(const QString& pdfPath) {
    pdffix::PdfSeparationEngine e1, e2;
    std::string err;
    CHECK(e1.loadDocument(pdfPath.toUtf8().toStdString(), &err));
    CHECK(e2.loadDocument(pdfPath.toUtf8().toStdString(), &err));

    // Order A: scan -> render
    pdffix::PageObjects o1;
    pdffix::PageSeparation s1;
    CHECK(e1.scanObjects(0, &o1, &err));
    CHECK(e1.extractPage(0, 200, &s1, &err, false, pdffix::RenderUsage::Print));

    // Order B: render -> scan
    pdffix::PageSeparation s2;
    pdffix::PageObjects o2;
    CHECK(e2.extractPage(0, 200, &s2, &err, false, pdffix::RenderUsage::Print));
    CHECK(e2.scanObjects(0, &o2, &err));

    CHECK(o1.objects.size() == o2.objects.size());
    CHECK(s1.widthPx == s2.widthPx && s1.heightPx == s2.heightPx);
    CHECK(s1.planes.size() == s2.planes.size());
    for (size_t p = 0; p < s1.planes.size(); ++p) {
        CHECK(s1.planes[p].kind == s2.planes[p].kind);
        CHECK(s1.planes[p].pixels == s2.planes[p].pixels);
    }
    std::printf("M20 verified: scan->render and render->scan produce identical planes (%zu planes)\n",
                s1.planes.size());
}

// H10: sampling must not wait for a long engine operation on another thread.
void testH10SamplingDoesNotBlock(const QString& pdfPath) {
    pdffix::PdfSeparationEngine engine;
    std::string err;
    CHECK(engine.loadDocument(pdfPath.toUtf8().toStdString(), &err));
    pdffix::PageSeparation shown;
    CHECK(engine.extractPage(0, 200, &shown, &err));

    std::atomic<bool> done{false};
    bool workerOk = false;
    qint64 workerNs = 0;
    std::thread worker([&] {
        QElapsedTimer t;
        t.start();
        pdffix::PageSeparation big;
        std::string workerErr;
        workerOk = engine.extractPage(0, 6000, &big, &workerErr, false);  // not cached for sampling
        workerNs = t.nsecsElapsed();
        done.store(true);
    });
    qint64 slowestNs = 0;
    bool samplesOk = true;
    while (!done.load()) {
        QElapsedTimer t;
        t.start();
        pdffix::InkSample s;
        samplesOk = engine.sampleInk(shown, shown.widthPx / 2, shown.heightPx / 2, false, &s) && samplesOk;
        slowestNs = std::max(slowestNs, t.nsecsElapsed());
        std::this_thread::yield();
    }
    worker.join();
    CHECK(workerOk);
    CHECK(samplesOk);
    std::printf("H10: slowest sample %.2f ms during a %.0f ms render\n", slowestNs / 1e6, workerNs / 1e6);
    CHECK(slowestNs < workerNs / 2);
}

// H10: the ink readout keeps working while an image inventory scan is running.
void testH10HoverDuringInventoryScan(const QString& pdfPath) {
    QSemaphore workerStarted;
    QSemaphore releaseWorker;
    pdffix::inventory_testing::setPageStepHook([&](std::uint64_t, int) {
        workerStarted.release();
        releaseWorker.acquire();
        return false;
    });
    MainWindow w;
    w.openPath(pdfPath);
    QElapsedTimer t;
    t.start();
    while (w.engineBusyForTest() && t.elapsed() < 15000) QApplication::processEvents();
    CHECK(workerStarted.tryAcquire(1, 5000));
    CHECK(QualityQr7TestAccess::isInventoryRunning(w));
    const QString readout = QualityQr7TestAccess::hoverReadout(w);
    CHECK(readout.contains(QStringLiteral("C 100%")));
    CHECK(readout.contains(QStringLiteral("TAC 100%")));
    pdffix::inventory_testing::setPageStepHook({});
    releaseWorker.release(100);
    QualityQr7TestAccess::waitIdle(w);
}

void testMainWindowLifecycle(const QString& twoPagePdf, const QString& missingPdf) {
    MainWindow w;
    w.openPath(twoPagePdf);
    QualityQr7TestAccess::waitIdle(w);
    CHECK(QualityQr7TestAccess::havePage(w));
    CHECK(QualityQr7TestAccess::pageCount(w) == 2);
    CHECK(QualityQr7TestAccess::enginePageCount(w) == 2);
    const QString origPath = QualityQr7TestAccess::currentPath(w);

    // M15: Failed open of missing PDF must leave active document & engine completely intact!
    {
        DialogDismisser dismisser;
        w.openPath(missingPdf);
        CHECK(dismisser.texts().size() == 1);
    }
    QApplication::processEvents();
    CHECK(QualityQr7TestAccess::currentPath(w) == origPath);
    CHECK(QualityQr7TestAccess::pageCount(w) == 2);
    CHECK(QualityQr7TestAccess::enginePageCount(w) == 2);
    CHECK(QualityQr7TestAccess::havePage(w));

    // M13: Cancelled multi-page preflight report is labelled "Partial (k of N pages — cancelled)".
    const auto gen = QualityQr7TestAccess::currentGen(w);
    QualityQr7TestAccess::seedPartialDocReport(w, 2, 1, true, gen);
    QualityQr7TestAccess::showDocReport(w);
    const QString summary = QualityQr7TestAccess::docSummaryText(w);
    CHECK(summary.contains(QStringLiteral("Partial (1 of 2 pages")));
    CHECK(summary.contains(QStringLiteral("cancelled")));

    // M14a: Viewing After while docReports_ matches Before generation -> auto-switch to Before.
    QualityQr7TestAccess::loadPreview(w, twoPagePdf);
    QualityQr7TestAccess::setShowingPreview(w, true);
    CHECK(QualityQr7TestAccess::showingPreview(w));
    QualityQr7TestAccess::clearSelection(w);
    QualityQr7TestAccess::activateFirstDocFinding(w);
    CHECK(!QualityQr7TestAccess::showingPreview(w));  // auto-switched to Original (Before)
    QualityQr7TestAccess::waitIdle(w);

    // M14b: Mismatched document generation -> refuse selection cleanly.
    QualityQr7TestAccess::bumpGen(w);
    QualityQr7TestAccess::clearSelection(w);
    QualityQr7TestAccess::activateFirstDocFinding(w);
    CHECK(!QualityQr7TestAccess::hasSelection(w));

    // M17: Deferred previewEngine_.closeDocument() while busy_ is true.
    QualityQr7TestAccess::loadPreview(w, twoPagePdf);
    CHECK(QualityQr7TestAccess::previewPageCount(w) == 2);
    QualityQr7TestAccess::setBusy(w, true);
    QualityQr7TestAccess::closePreviewSafely(w);
    CHECK(QualityQr7TestAccess::pendingPreviewClose(w));
    CHECK(QualityQr7TestAccess::previewPageCount(w) == 2);  // deferred, not closed while busy
    QualityQr7TestAccess::setBusy(w, false);
    QualityQr7TestAccess::finishPreviewSwap(w);
    CHECK(!QualityQr7TestAccess::pendingPreviewClose(w));
    CHECK(QualityQr7TestAccess::previewPageCount(w) == 0);  // closed once idle

    // M16: Async fix-up preview runs off the GUI thread and completes cleanly.
    {
        DialogDismisser dismisser;
        QualityQr7TestAccess::selectHairlineFixup(w, true);
        QualityQr7TestAccess::startFixupPreviewAsync(w);
        CHECK(QualityQr7TestAccess::fixupBusy(w));  // returned to the GUI before completion
        QualityQr7TestAccess::waitIdle(w);
        CHECK(dismisser.texts().isEmpty());
        CHECK(!QualityQr7TestAccess::fixupReportText(w).isEmpty());

        // With nothing selected the task fails with one explanatory message and no stuck state.
        QualityQr7TestAccess::selectHairlineFixup(w, false);
        QualityQr7TestAccess::startFixupPreviewAsync(w);
        QualityQr7TestAccess::waitIdle(w);
        CHECK(dismisser.texts() == QStringList{QStringLiteral("No fix-up selected.")});
    }
    CHECK(!QualityQr7TestAccess::fixupBusy(w));
}

const pdffix::PreflightFinding* findTac(const MainWindow& w) {
    for (const auto& f : QualityQr7TestAccess::findings(w))
        if (f.code == "tac") return &f;
    return nullptr;
}

// The current-page list measures ink like the all-pages check, in the background.
void testCurrentPageInkMatchesAllPages(const QString& overlapPdf, const QString& otherPdf) {
    using T = QualityQr7TestAccess;
    MainWindow w;
    w.resize(1000, 700);
    w.show();
    w.openPath(overlapPdf);

    // The page is usable at once; the preliminary list says that ink is still being measured.
    while (!T::havePage(w)) QApplication::processEvents();
    CHECK(T::inkPending(w) && !findTac(w));
    CHECK(T::reportFindingCount(w) == T::findings(w).size() + 1);

    T::waitInk(w);
    CHECK(findTac(w) && findTac(w)->message.find("reaches 400%") != std::string::npos);
    CHECK(T::reportFindingCount(w) == T::findings(w).size());
    const auto expected = T::allPagesFindings(w);
    CHECK(expected.size() == T::findings(w).size());
    for (size_t i = 0; i < expected.size(); ++i) {
        CHECK(expected[i].code == T::findings(w)[i].code && expected[i].message == T::findings(w)[i].message);
        CHECK(expected[i].objectIds == T::findings(w)[i].objectIds);
    }

    // Changing a limit reuses the measurement; so does rendering the same page again.
    T::editTacLimit(w, 400.f);
    CHECK(!T::inkPending(w) && !T::inkBusy(w) && !findTac(w));
    T::editTacLimit(w, 300.f);
    CHECK(!T::inkPending(w) && !T::inkBusy(w) && findTac(w));
    T::render(w);
    T::waitIdle(w);
    CHECK(!T::inkPending(w) && findTac(w));

    // Another page never shows this page's result, also when the first one is left mid-measurement.
    T::goToPage(w, 1);
    T::waitInk(w);
    CHECK(!findTac(w));
    T::goToPage(w, 0);
    T::waitIdle(w);
    T::goToPage(w, 1);
    T::waitInk(w);
    CHECK(!findTac(w));
    T::goToPage(w, 0);
    T::waitInk(w);
    CHECK(findTac(w));

    // With the rule off nothing is measured or announced.
    T::enableTacRule(w, false);
    T::goToPage(w, 1);
    T::waitIdle(w);
    CHECK(!T::inkPending(w) && !T::inkBusy(w));
    T::enableTacRule(w, true);
    T::waitInk(w);

    // Opening another document during a measurement discards it.
    T::goToPage(w, 0);
    T::waitIdle(w);
    w.openPath(otherPdf);
    T::waitInk(w);
    CHECK(!findTac(w) && T::pageCount(w) == 1);

    // Closing the preview file does not strand a measurement of the original.
    w.openPath(overlapPdf);
    while (!T::havePage(w)) QApplication::processEvents();
    T::loadPreview(w, otherPdf);
    T::closePreviewSafely(w);
    T::waitInk(w);
    CHECK(findTac(w));

    // Closing the window mid-measurement is safe.
    T::goToPage(w, 1);
    T::waitIdle(w);
}

}  // namespace

int main(int argc, char** argv) {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QApplication app(argc, argv);

    // Build a 2-page PDF
    tt::MiniPdf pdf;
    pdf.page("1 0 0 0 k 10 10 80 80 re f\n");
    pdf.page("0 1 0 0 k 10 10 80 80 re f\n");
    const QString twoPagePdf = dir.filePath(QStringLiteral("two_page.pdf"));
    writeFile(twoPagePdf, pdf.build());
    // Solid cyan everywhere, so the ink under the page centre is known.
    tt::MiniPdf cyan;
    cyan.page("1 0 0 0 k 0 0 200 200 re f\n");
    const QString cyanPdf = dir.filePath(QStringLiteral("cyan.pdf"));
    writeFile(cyanPdf, cyan.build());
    const QString missingPdf = dir.filePath(QStringLiteral("does_not_exist.pdf"));

    testM12CacheHitInvalidatesStaleJob(twoPagePdf);

    // M20 empirical check on testdata/image_icc.pdf (fallback to twoPagePdf if absent)
    const QString iccPath = QStringLiteral(PDFFIX_TESTDATA_DIR "/image_icc.pdf");
    if (QFileInfo::exists(iccPath)) {
        testM20IccOrderIndependence(iccPath);
    } else {
        testM20IccOrderIndependence(twoPagePdf);
    }

    testH10SamplingDoesNotBlock(twoPagePdf);
    testH10HoverDuringInventoryScan(cyanPdf);
    // A 1 pt wide 400 % overprint overlap on a 2400 pt wide page, then a page without heavy ink.
    tt::MiniPdf overlap;
    const std::string big = "/MediaBox [0 0 2400 1200]";
    const std::string op = "/ExtGState << /OP << /Type /ExtGState /OP true /op true /OPM 1 >> >>";
    overlap.page("/OP gs 1 1 0 0 k 1800.3 300 1 200 re f 0 0 1 1 k 1800.3 300 1 200 re f\n", op, big);
    overlap.page("1 0 0 0 k 100 100 400 400 re f\n", "", big);
    const QString overlapPdf = dir.filePath(QStringLiteral("overlap.pdf"));
    writeFile(overlapPdf, overlap.build());
    testCurrentPageInkMatchesAllPages(overlapPdf, cyanPdf);
    testMainWindowLifecycle(twoPagePdf, missingPdf);
    std::printf("QR-7 UI qualification: ALL PASSED\n");
    return 0;
}
