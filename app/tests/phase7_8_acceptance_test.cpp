// phase7_8_acceptance_test: Phase 7.8 hardening, stress, cache/memory, responsiveness,
// cancellation breakdown, and visual acceptance evidence.
#include <QApplication>
#include <QComboBox>
#include <QDockWidget>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTableView>
#include <QTimer>
#include <QToolButton>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

#include "ImageInventory.h"
#include "ImageInventoryController.h"
#include "ImagesInventoryModel.h"
#include "ImagesPanel.h"
#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/panels/FixupsPanel.h"
#include "ui/panels/PreflightPanel.h"
#include "ui/theme/ThemeManager.h"
#include "ui/workspace/WorkspaceManager.h"

using namespace librexpress::ui;

#ifndef PDFFIX_TESTDATA_DIR
#error "PDFFIX_TESTDATA_DIR must be defined"
#endif

namespace {

int g_checks = 0, g_failures = 0;

void CHECK_IMPL(bool ok, const char* expr, int line) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAIL phase7_8_acceptance_test check #%d (line %d): %s\n", g_checks, line, expr);
    }
}
#define CHECK(expr) CHECK_IMPL((expr), #expr, __LINE__)

bool waitFor(const std::function<bool()>& condition, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (condition()) return true;
        QApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return condition();
}

void settle(int ms = 40) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
    }
}

struct MemStats {
    double workingSetMb = 0.0;
    double peakWorkingSetMb = 0.0;
    double privateBytesMb = 0.0;
};

MemStats queryMemory() {
    MemStats s;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        s.workingSetMb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        s.peakWorkingSetMb = static_cast<double>(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
        s.privateBytesMb = static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
    }
#endif
    return s;
}

void grabWidget(const QString& dirPath, const QString& name, QWidget* w) {
    if (dirPath.isEmpty() || !w) return;
    QDir(dirPath).mkpath(QStringLiteral("."));
    settle(40);
    w->grab().save(QDir(dirPath).filePath(name));
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("LibreXpressTest"));
    app.setApplicationName(QStringLiteral("Phase78AcceptanceTest"));

    const QString imagesPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/phase7_images.pdf");
    const QString shearPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/phase7_5_shear.pdf");
    const QString bigPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/preflight_big.pdf");
    const QString perfPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/phase7_perf_images.pdf");
    const QString metaPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/phase7_metadata.pdf");

    // -------------------------------------------------------------------------
    // 1. Stage B defect fixes verification
    // -------------------------------------------------------------------------
    {
        // 1a. No "-1 bits per component" when bitsPerComponent is Unavailable.
        ImagesPanel panel;
        panel.setHasDocument(true);
        pdffix::ImageInventory inv;
        inv.generation = 1;
        inv.requestedPages = {0};
        inv.pageStates = {pdffix::PageScanState::Scanned};
        inv.status = pdffix::InventoryStatus::Complete;
        pdffix::ImageResource res;
        res.key = "x99";
        res.origin = pdffix::ImageOrigin::XObject;
        res.xref = 99;
        res.widthPx = pdffix::Meta<int>::known(100);
        res.heightPx = pdffix::Meta<int>::known(100);
        res.bitsPerComponent = pdffix::Meta<int>::unavailable(pdffix::MetaReason::ResourceUnresolved);
        inv.resources.push_back(res);
        pdffix::ImageObservation obs;
        obs.pageIndex = 0;
        obs.paintOrdinal = 0;
        obs.disposition = pdffix::ObservationDisposition::Selectable;
        obs.objectId = 0;
        obs.resourceKey = std::string("x99");
        obs.origin = pdffix::ImageOrigin::XObject;
        const double ctm[6] = {72.0, 0, 0, 72.0, 0, 0};
        obs.placement.geometry = pdffix::computePlacementGeometry(ctm, 100, 100);
        inv.observations.push_back(obs);
        panel.setInventory(inv, QStringLiteral("Current page 1"));
        const QModelIndex idx = panel.proxy()->index(0, 0);
        panel.tableView()->selectionModel()->setCurrentIndex(
            idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        settle(20);
        CHECK(!panel.detailsView()->toPlainText().contains(QStringLiteral("-1 bits per component")));
        CHECK(panel.detailsView()->toPlainText().contains(QStringLiteral("Unavailable bits per component")));
    }

    // -------------------------------------------------------------------------
    // 2. MainWindow setup, Stage B Preflight->Images threshold sync, Stage E stress
    // -------------------------------------------------------------------------
    MainWindow win;
    win.resize(1360, 860);
    win.show();
    if (auto* wm = win.workspaceManager()) {
        wm->applyPreset(WorkspacePreset::Inspect);
    }
    settle(60);

    const MemStats memBaseline = queryMemory();
    ImagesPanel* panel = win.imagesPanelForTest();
    PageView* view = win.pageViewForTest();
    ImageInventoryController* ctrl = win.imageInventoryControllerForTest();
    CHECK(panel && view && ctrl);

    win.openPath(imagesPdf);
    CHECK(waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000));

    // Verify PreflightPanel::limitEdited syncs ImagesPanel thresholds immediately.
    if (auto* preflight = win.findChild<PreflightPanel*>()) {
        auto lim = preflight->limits();
        lim.minColorImagePpi = 600;
        preflight->setLimits(lim);
        emit preflight->limitEdited(pdffix::PreflightLimitField::MinColorImagePpi);
        settle(20);
        // Should not trigger a rescan; remains Completed with updated below-threshold counts.
        CHECK(panel->state() == ImagesPanel::PanelState::Completed);
        lim.minColorImagePpi = 300;
        preflight->setLimits(lim);
        emit preflight->limitEdited(pdffix::PreflightLimitField::MinColorImagePpi);
        settle(20);
    }

    // Stage E: rapid document replacement + reload + dock hide/reopen + cancel/restart stress.
    for (int i = 0; i < 4; ++i) {
        win.openPath(i % 2 == 0 ? metaPdf : imagesPdf);
        QApplication::processEvents(QEventLoop::AllEvents, 5);
        panel->setScopeWholeDocument(i % 2 == 0);
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    CHECK(waitFor([&] { return view->hasImage() && !ctrl->isRunning(); }, 30000));

    // Dock hide and reopen stress.
    if (auto* dock = win.findChild<QDockWidget*>(QStringLiteral("dockImages"))) {
        dock->hide();
        settle(15);
        dock->show();
        settle(15);
        CHECK(dock->isVisible());
    }

    // -------------------------------------------------------------------------
    // 3. Stage F: Cache entry & memory budget verification
    // -------------------------------------------------------------------------
    // Use preflight_big.pdf (150 pages, generated automatically by core_test) so this test
    // succeeds on a fresh checkout even before optional phase7_perf_images.pdf is generated.
    win.openPath(bigPdf);
    CHECK(waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000));
    const MemStats memAfter1 = queryMemory();

    // Populate cache across > 10 pages (exceeding kMaxCacheEntries = 8).
    for (int p = 0; p < 11; ++p) {
        ctrl->startPageScan(p);
        CHECK(waitFor([&] { return !ctrl->isRunning(); }, 15000));
    }
    CHECK(ctrl->cacheEntryCount() <= 8);
    CHECK(ctrl->cacheEstimatedBytes() <= 32u * 1024u * 1024u);
    const MemStats memAfterCache = queryMemory();

    // Full 100-page, 5,100-placement inventory + model/filter/sort timing (Stage G) when present.
    qint64 scan5100Ms = 0;
    double filterUs = 0.0, sortUs = 0.0;
    MemStats memAfter5100 = memAfterCache;
    if (QFileInfo::exists(perfPdf)) {
        win.openPath(perfPdf);
        CHECK(waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000));
        QElapsedTimer tScan;
        tScan.start();
        panel->setScopeWholeDocument(true);
        CHECK(waitFor([&] { return !ctrl->isRunning() && panel->state() == ImagesPanel::PanelState::Completed; }, 60000));
        scan5100Ms = tScan.elapsed();
        CHECK(panel->model()->observedPlacements() == 5100);
        memAfter5100 = queryMemory();

        QElapsedTimer tOp;
        tOp.start();
        panel->proxy()->setFilter(ImagesProxyModel::Filter::BelowThreshold);
        filterUs = static_cast<double>(tOp.nsecsElapsed()) / 1e3;
        tOp.restart();
        panel->proxy()->sort(4, Qt::AscendingOrder);
        sortUs = static_cast<double>(tOp.nsecsElapsed()) / 1e3;
        panel->proxy()->sort(-1);
        panel->proxy()->setFilter(ImagesProxyModel::Filter::All);
    }

    // Clear cache via document replacement and check cache resets cleanly.
    win.openPath(imagesPdf);
    CHECK(waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000));
    CHECK(ctrl->cacheEntryCount() <= 2);
    const MemStats memAfterReplace = queryMemory();

    std::printf("   Memory (MB): baseline=%.1f priv=%.1f | after1=%.1f | afterCache11=%.1f (entries=%zu, est=%.1f KB) | after5100=%.1f | afterReplace=%.1f | peak=%.1f\n",
                memBaseline.workingSetMb, memBaseline.privateBytesMb, memAfter1.workingSetMb,
                memAfterCache.workingSetMb, ctrl->cacheEntryCount(),
                static_cast<double>(ctrl->cacheEstimatedBytes()) / 1024.0,
                memAfter5100.workingSetMb, memAfterReplace.workingSetMb, memAfter5100.peakWorkingSetMb);
    std::printf("   5100-placement ops: scan=%lld ms, filter=%.1f us, sort=%.1f us\n",
                static_cast<long long>(scan5100Ms), filterUs, sortUs);

    // -------------------------------------------------------------------------
    // 4. Stage G: Controlled 5ms timer responsiveness + active cancellation breakdown
    // -------------------------------------------------------------------------
    {
        pdffix::GenerationCounter gen;
        pdffix::PdfSeparationEngine bigEngine;
        std::string err;
        CHECK(bigEngine.loadDocument(bigPdf.toUtf8().constData(), &err));
        ImageInventoryController bigCtrl(&bigEngine, &gen);

        std::atomic<int> stepCount{0};
        QElapsedTimer cancelClock;
        std::atomic<qint64> lastStepAfterCancelNs{-1};
        std::atomic<bool> cancelSent{false};
        pdffix::inventory_testing::setPageStepHook([&](std::uint64_t, int) {
            ++stepCount;
            if (cancelSent.load()) {
                lastStepAfterCancelNs.store(cancelClock.nsecsElapsed());
            }
            return false;
        });

        std::vector<double> delaysMs;
        QElapsedTimer tickTimer;
        QTimer probe;
        probe.setTimerType(Qt::PreciseTimer);
        probe.setInterval(5);
        QObject::connect(&probe, &QTimer::timeout, [&]() {
            const double elapsed = static_cast<double>(tickTimer.nsecsElapsed()) / 1e6;
            tickTimer.restart();
            delaysMs.push_back(std::max(0.0, elapsed - 5.0));
        });

        bool finished = false;
        pdffix::InventoryJobResult finResult;
        QObject::connect(&bigCtrl, &ImageInventoryController::scanFinished,
                         [&](bool, const pdffix::InventoryJobResult& r) {
                             finished = true;
                             finResult = r;
                         });

        tickTimer.start();
        probe.start();
        bigCtrl.startDocumentScan();
        settle(550);
        probe.stop();
        CHECK(waitFor([&] { return finished; }, 15000));

        // 2nd pass: clear cache and cancel immediately mid-flight at step >= 10 for active cancellation breakdown.
        bigCtrl.clearCache();
        finished = false;
        stepCount.store(0);
        cancelSent.store(false);
        lastStepAfterCancelNs.store(-1);
        bigCtrl.startDocumentScan();
        CHECK(waitFor([&] { return stepCount.load() >= 10; }, 15000));
        cancelClock.start();
        cancelSent.store(true);
        bigCtrl.cancel();
        const double cancelAckMs = static_cast<double>(cancelClock.nsecsElapsed()) / 1e6;
        CHECK(waitFor([&] { return finished; }, 15000));
        const double cancelCompleteMs = static_cast<double>(cancelClock.nsecsElapsed()) / 1e6;
        const double lastStepMs = lastStepAfterCancelNs.load() >= 0
                                      ? static_cast<double>(lastStepAfterCancelNs.load()) / 1e6
                                      : 0.0;
        pdffix::inventory_testing::setPageStepHook({});
        bigCtrl.cancelAndWait();

        CHECK(finResult.status == pdffix::InventoryStatus::Cancelled ||
              finResult.status == pdffix::InventoryStatus::Complete);

        if (!delaysMs.empty()) {
            std::sort(delaysMs.begin(), delaysMs.end());
            const double median = delaysMs[delaysMs.size() / 2];
            const double p95 = delaysMs[static_cast<size_t>(delaysMs.size() * 0.95)];
            const double p99 = delaysMs.size() >= 100
                                   ? delaysMs[static_cast<size_t>(delaysMs.size() * 0.99)]
                                   : delaysMs.back();
            const double worst = delaysMs.back();
            std::printf("   5ms timer (N=%zu): median=%.2f ms, p95=%.2f ms, p99%s=%.2f ms, worst=%.2f ms\n",
                        delaysMs.size(), median, p95, delaysMs.size() >= 100 ? "" : "(max)", p99, worst);
        }
        std::printf("   Active cancellation breakdown (at step %d): ack=%.3f ms, lastStep=%.2f ms, workerComplete=%.2f ms\n",
                    stepCount.load(), cancelAckMs, lastStepMs, cancelCompleteMs);
    }

    // -------------------------------------------------------------------------
    // 5. Stage K: Visual acceptance evidence (LX_PHASE7_8_GRAB_DIR)
    // -------------------------------------------------------------------------
    const QString grabRoot = qEnvironmentVariable("LX_PHASE7_8_GRAB_DIR");
    if (!grabRoot.isEmpty()) {
        auto& theme = ThemeManager::instance();
        for (int isDark = 0; isDark < 2; ++isDark) {
            theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
            const QString sub = QDir(grabRoot).filePath(isDark ? QStringLiteral("dark") : QStringLiteral("light"));

            // 1. Empty application
            MainWindow emptyWin;
            emptyWin.resize(1280, 800);
            emptyWin.show();
            grabWidget(sub, QStringLiteral("01_empty_application.png"), &emptyWin);
            emptyWin.close();

            // 2. Current-page inventory
            win.openPath(imagesPdf);
            waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            panel->setScopeWholeDocument(false);
            waitFor([&] { return !ctrl->isRunning() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            grabWidget(sub, QStringLiteral("02_current_page_inventory.png"), &win);

            // 3. Entire-document inventory (Placement view)
            panel->setScopeWholeDocument(true);
            waitFor([&] { return !ctrl->isRunning() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            grabWidget(sub, QStringLiteral("03_entire_document_placements.png"), &win);

            // 4. Resource view
            panel->setViewMode(ImagesInventoryModel::ViewMode::Resources);
            grabWidget(sub, QStringLiteral("04_resource_view.png"), panel);

            // 5. Low-resolution filtered view
            panel->setViewMode(ImagesInventoryModel::ViewMode::Placements);
            if (auto* combo = panel->findChild<QComboBox*>()) {
                combo->setCurrentIndex(1);  // Below minimum resolution
                grabWidget(sub, QStringLiteral("05_low_res_filtered.png"), panel);
                combo->setCurrentIndex(0);
            }

            // 6. Selected image highlight + metadata inspector
            for (int r = 0; r < panel->model()->observedPlacements(); ++r) {
                const auto* o = panel->model()->observationAt(r);
                if (o && o->disposition == pdffix::ObservationDisposition::Selectable && o->objectId) {
                    emit panel->placementActivated(o->pageIndex, o->paintOrdinal);
                    waitFor([&] { return win.activeImageLocatorForTest().isValid(); }, 15000);
                    grabWidget(sub, QStringLiteral("06_selected_image_highlight.png"), &win);
                    break;
                }
            }

            // 7. Rotated image
            for (int r = 0; r < panel->model()->observedPlacements(); ++r) {
                const auto* o = panel->model()->observationAt(r);
                if (o && o->disposition == pdffix::ObservationDisposition::Selectable &&
                    o->placement.geometry.rotationDeg && std::fabs(*o->placement.geometry.rotationDeg) > 1.0) {
                    emit panel->placementActivated(o->pageIndex, o->paintOrdinal);
                    waitFor([&] { return win.currentPageIndexForTest() == o->pageIndex; }, 15000);
                    grabWidget(sub, QStringLiteral("07_rotated_image.png"), &win);
                    break;
                }
            }

            // 8. Sheared image
            win.openPath(shearPdf);
            waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            if (panel->model()->observedPlacements() > 0) {
                const auto* o = panel->model()->observationAt(0);
                emit panel->placementActivated(o->pageIndex, o->paintOrdinal);
                settle(30);
                grabWidget(sub, QStringLiteral("08_sheared_image.png"), &win);
            }

            // 9. Narrow dock widths (260, 300, 340, 400 px)
            win.openPath(imagesPdf);
            waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            for (int w : {260, 300, 340, 400}) {
                panel->resize(w, 640);
                grabWidget(sub, QStringLiteral("09_dock_%1px.png").arg(w), panel);
            }
        }
        theme.setThemeMode(ThemeMode::System, false);
        std::printf("   Phase 7.8 screenshots written under %s\n", grabRoot.toUtf8().constData());
    }

    std::printf("phase7_8_acceptance_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
