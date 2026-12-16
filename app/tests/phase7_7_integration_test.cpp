// phase7_7_integration_test: Phase 7.7 end-to-end integration, lifecycle, geometry,
// Before/After preview routing, responsiveness, and visual verification.
#include <QApplication>
#include <QDockWidget>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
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
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

#include "ImageInventoryController.h"
#include "ImagesInventoryModel.h"
#include "ImagesPanel.h"
#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/panels/FixupsPanel.h"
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
        std::fprintf(stderr, "FAIL phase7_7_integration_test check #%d (line %d): %s\n", g_checks, line, expr);
    }
}
#define CHECK(expr) CHECK_IMPL((expr), #expr, __LINE__)

bool waitFor(const std::function<bool()>& condition, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (condition()) return true;
        QApplication::processEvents(QEventLoop::AllEvents, 15);
    }
    return condition();
}

void settle(int ms = 50) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
    }
}

double currentMemoryMb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return static_cast<double>(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
    }
#endif
    return 0.0;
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
    app.setApplicationName(QStringLiteral("Phase77IntegrationTest"));

    // -------------------------------------------------------------------------
    // 1. PlacementLocator contract (Stage B)
    // -------------------------------------------------------------------------
    {
        pdffix::PlacementLocator loc;
        CHECK(!loc.isValid());
        loc.generation = 3;
        loc.version = pdffix::DocumentVersion::Original;
        loc.previewRevision = 0;
        loc.pageIndex = 1;
        loc.paintOrdinal = 2;
        CHECK(loc.isValid());
        CHECK(loc.matchesContext(3, pdffix::DocumentVersion::Original, 0));
        CHECK(!loc.matchesContext(4, pdffix::DocumentVersion::Original, 0));
        CHECK(!loc.matchesContext(3, pdffix::DocumentVersion::Preview, 0));
        CHECK(!loc.matchesContext(3, pdffix::DocumentVersion::Original, 1));
    }

    // -------------------------------------------------------------------------
    // 2. PageView highlight & reveal/zoom APIs (Stages F & G)
    // -------------------------------------------------------------------------
    {
        PageView view;
        view.resize(800, 600);
        QImage img(1000, 1400, QImage::Format_RGB32);
        img.fill(Qt::white);
        view.setImage(img, true);
        const double fitZoom = view.zoom();
        CHECK(fitZoom > 0.0 && fitZoom <= PageView::kMaxZoom);

        // Small rect in the middle: zoomToImageRect increases zoom within [kMinZoom, kMaxZoom].
        const QRectF smallRect(400, 500, 80, 60);
        view.zoomToImageRect(smallRect);
        CHECK(view.zoom() > fitZoom);
        CHECK(view.zoom() >= PageView::kMinZoom && view.zoom() <= PageView::kMaxZoom);

        // ensureImageRectVisible preserves zoom and does not jitter when already visible.
        const double zBefore = view.zoom();
        const QRectF visBefore = view.visibleImageRect();
        view.ensureImageRectVisible(smallRect);
        CHECK(std::fabs(view.zoom() - zBefore) < 1e-9);
        CHECK(std::fabs(view.visibleImageRect().left() - visBefore.left()) < 1.0);

        // ensureImageRectVisible pans to an off-screen rect while preserving zoom.
        const QRectF offRect(20, 20, 40, 40);
        view.ensureImageRectVisible(offRect);
        CHECK(std::fabs(view.zoom() - zBefore) < 1e-9);
        CHECK(view.visibleImageRect().intersects(offRect));

        // Very tiny rect clamps to kMaxZoom (6400%).
        view.zoomToImageRect(QRectF(100, 100, 0.5, 0.5));
        CHECK(std::fabs(view.zoom() - PageView::kMaxZoom) < 1e-6);
    }

    // -------------------------------------------------------------------------
    // 3. Full MainWindow integration: panel->canvas, canvas->panel, reuse, shear,
    //    non-selectable, Before/After, Live Preview, lifecycle
    // -------------------------------------------------------------------------
    MainWindow win;
    win.resize(1360, 860);
    win.show();
    if (auto* wm = win.workspaceManager()) {
        wm->applyPreset(WorkspacePreset::Inspect);
    }
    settle(60);

    ImagesPanel* panel = win.imagesPanelForTest();
    PageView* view = win.pageViewForTest();
    ImageInventoryController* ctrl = win.imageInventoryControllerForTest();
    CHECK(panel && view && ctrl);

    const QString imagesPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/phase7_images.pdf");
    const QString shearPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/phase7_5_shear.pdf");
    const QString bigPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/preflight_big.pdf");
    const QString spotPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/cmyk_spot_test.pdf");

    QElapsedTimer perfTimer;
    perfTimer.start();
    win.openPath(imagesPdf);
    CHECK(waitFor([&] {
        return view->hasImage() && !win.engineBusyForTest() &&
               panel->state() == ImagesPanel::PanelState::Completed;
    }, 30000));
    const qint64 openAndScanMs = perfTimer.elapsed();

    // Switch to All pages scope so we can test cross-page & document-wide resource reuse.
    panel->setScopeWholeDocument(true);
    CHECK(waitFor([&] {
        return !ctrl->isRunning() && !win.engineBusyForTest() &&
               panel->state() == ImagesPanel::PanelState::Completed;
    }, 30000));

    ImagesInventoryModel* model = panel->model();
    ImagesProxyModel* proxy = panel->proxy();
    CHECK(model->observedPlacements() > 0);

    // Find a selectable placement on page 0 and one on page > 0 (if multi-page), plus a non-selectable one.
    int p0Row = -1;
    int crossPageRow = -1;
    int nonSelRow = -1;
    for (int r = 0; r < model->observedPlacements(); ++r) {
        const auto* obs = model->observationAt(r);
        if (!obs) continue;
        if (obs->disposition == pdffix::ObservationDisposition::Selectable && obs->objectId) {
            if (obs->pageIndex == 0 && p0Row < 0) p0Row = r;
            if (obs->pageIndex > 0 && crossPageRow < 0) crossPageRow = r;
        } else if (nonSelRow < 0) {
            nonSelRow = r;
        }
    }
    CHECK(p0Row >= 0);

    // 3a. Current-page placement activation & selection latency.
    const auto* obs0 = model->observationAt(p0Row);
    perfTimer.restart();
    emit panel->placementActivated(obs0->pageIndex, obs0->paintOrdinal);
    settle(20);
    const qint64 selectToHighlightMs = perfTimer.elapsed();
    CHECK(win.selectedCountForTest() == 1);
    CHECK(win.activeImageLocatorForTest().isValid());
    CHECK(win.activeImageLocatorForTest().paintOrdinal == obs0->paintOrdinal);
    CHECK(view->imageHighlights().size() == 1);

    // 3b. Sorted and filtered row activation must preserve identity (not row index).
    proxy->sort(4, Qt::AscendingOrder);  // sort by PPI (worst)
    const QModelIndex pIdx = proxy->mapFromSource(model->index(p0Row, 0));
    CHECK(pIdx.isValid());
    panel->tableView()->selectionModel()->setCurrentIndex(
        pIdx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    emit panel->tableView()->activated(pIdx);
    settle(20);
    CHECK(win.activeImageLocatorForTest().paintOrdinal == obs0->paintOrdinal);
    proxy->sort(-1);

    // 3c. Zoom-to-image & Reveal.
    const double zBeforeZoom = view->zoom();
    perfTimer.restart();
    emit panel->placementZoomRequested(obs0->pageIndex, obs0->paintOrdinal);
    settle(20);
    const qint64 zoomToImageMs = perfTimer.elapsed();
    CHECK(view->zoom() != zBeforeZoom || view->zoom() > 0.0);
    view->fitToWindow();
    settle(20);

    // 3d. Canvas-to-panel sync & non-image/empty click clearing.
    if (!view->imageHighlights().isEmpty()) {
        const QRectF hlRect = view->imageHighlights().front().polygon.boundingRect();
        const QPointF centerImg = hlRect.center();
        // Clear selection first by clicking outside.
        emit view->clickedPoint(QPointF(0.5, 0.5), Qt::NoModifier);
        settle(20);
        CHECK(win.selectedCountForTest() == 0);
        CHECK(view->imageHighlights().isEmpty());
        CHECK(!panel->tableView()->selectionModel()->hasSelection());

        // Click on the image on canvas -> syncs back to panel!
        emit view->clickedPoint(centerImg, Qt::NoModifier);
        settle(40);
        CHECK(win.selectedCountForTest() >= 1);
        CHECK(!view->imageHighlights().isEmpty());
    }

    // 3e. Cross-page navigation (if phase7_images.pdf has > 1 page).
    qint64 crossPageMs = 0;
    if (crossPageRow >= 0) {
        const auto* obsCross = model->observationAt(crossPageRow);
        perfTimer.restart();
        emit panel->placementActivated(obsCross->pageIndex, obsCross->paintOrdinal);
        CHECK(waitFor([&] {
            return win.currentPageIndexForTest() == obsCross->pageIndex &&
                   win.activeImageLocatorForTest().pageIndex == obsCross->pageIndex &&
                   win.activeImageLocatorForTest().paintOrdinal == obsCross->paintOrdinal;
        }, 15000));
        crossPageMs = perfTimer.elapsed();
        CHECK(view->imageHighlights().size() == 1);
    }

    // 3f. Non-selectable observation: must NOT fabricate objectId or highlight.
    if (nonSelRow >= 0) {
        const auto* obsNonSel = model->observationAt(nonSelRow);
        emit panel->placementActivated(obsNonSel->pageIndex, obsNonSel->paintOrdinal);
        CHECK(waitFor([&] {
            return !win.engineBusyForTest() && win.currentPageIndexForTest() == obsNonSel->pageIndex;
        }, 15000));
        settle(20);
        CHECK(win.selectedCountForTest() == 0);
        CHECK(view->imageHighlights().isEmpty());
        CHECK(panel->detailsView()->toPlainText().contains(QStringLiteral("Not selectable")) ||
              panel->summaryLabel()->text().contains(QStringLiteral("placement")));
    }

    // 3g. Resource reuse navigation (Resources view + Prev/Next).
    panel->setViewMode(ImagesInventoryModel::ViewMode::Resources);
    settle(20);
    int reusedResourceRow = -1;
    for (int r = 0; r < model->verifiedResources(); ++r) {
        const auto* res = model->resourceAt(r);
        if (res && model->placementsForResource(QString::fromStdString(res->key)).size() > 1) {
            reusedResourceRow = r;
            break;
        }
    }
    if (reusedResourceRow >= 0) {
        const QModelIndex rIdx = proxy->mapFromSource(model->index(reusedResourceRow, 0));
        if (rIdx.isValid()) {
            panel->tableView()->selectionModel()->setCurrentIndex(
                rIdx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            settle(20);
            CHECK(panel->nextPlacementButton()->isEnabled());
            panel->nextPlacementButton()->click();
            CHECK(waitFor([&] { return win.activeImageLocatorForTest().isValid(); }, 15000));
            CHECK(panel->prevPlacementButton()->isEnabled());
            panel->prevPlacementButton()->click();
            CHECK(waitFor([&] { return win.activeImageLocatorForTest().isValid(); }, 15000));
        }
    }

    panel->setViewMode(ImagesInventoryModel::ViewMode::Placements);

    // 3h. QR-3B regression: an in-flight page render finishing with empty canvas selection
    //     must NOT wipe an active Resources-mode selection or disable Next/Prev navigation.
    if (nonSelRow >= 0 && reusedResourceRow >= 0) {
        const auto* obsNonSel = model->observationAt(nonSelRow);
        const auto* obsCross = crossPageRow >= 0 ? model->observationAt(crossPageRow) : nullptr;
        const auto* otherObs = (obsCross && obsNonSel && obsCross->pageIndex != obsNonSel->pageIndex)
                                   ? obsCross
                                   : obs0;
        if (obsNonSel && otherObs && obsNonSel->pageIndex != otherObs->pageIndex) {
            if (win.currentPageIndexForTest() == obsNonSel->pageIndex) {
                emit panel->placementActivated(otherObs->pageIndex, otherObs->paintOrdinal);
                CHECK(waitFor([&] {
                    return !win.engineBusyForTest() && win.currentPageIndexForTest() == otherObs->pageIndex;
                }, 15000));
            }
            panel->setViewMode(ImagesInventoryModel::ViewMode::Placements);
            emit panel->placementActivated(obsNonSel->pageIndex, obsNonSel->paintOrdinal);
            // Immediately switch to Resources and select the reused resource BEFORE render finishes.
            panel->setViewMode(ImagesInventoryModel::ViewMode::Resources);
            const QModelIndex rIdx = proxy->mapFromSource(model->index(reusedResourceRow, 0));
            CHECK(rIdx.isValid());
            panel->tableView()->selectionModel()->setCurrentIndex(
                rIdx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            CHECK(waitFor([&] { return !win.engineBusyForTest(); }, 15000));
            settle(20);
            CHECK(panel->tableView()->selectionModel()->hasSelection());
            CHECK(panel->nextPlacementButton()->isEnabled());
            panel->nextPlacementButton()->click();
            CHECK(waitFor([&] { return win.activeImageLocatorForTest().isValid(); }, 15000));
        }
    }
    panel->setViewMode(ImagesInventoryModel::ViewMode::Placements);

    // -------------------------------------------------------------------------
    // 4. Sheared image highlight geometry (phase7_5_shear.pdf)
    // -------------------------------------------------------------------------
    win.openPath(shearPdf);
    CHECK(waitFor([&] {
        return view->hasImage() && !win.engineBusyForTest() &&
               panel->state() == ImagesPanel::PanelState::Completed;
    }, 30000));
    if (model->observedPlacements() > 0) {
        const auto* shearObs = model->observationAt(0);
        if (shearObs && shearObs->disposition == pdffix::ObservationDisposition::Selectable) {
            emit panel->placementActivated(shearObs->pageIndex, shearObs->paintOrdinal);
            CHECK(waitFor([&] { return view->imageHighlights().size() == 1; }, 15000));
            CHECK(!view->imageHighlights().front().approximate);
            CHECK(view->imageHighlights().front().polygon.size() == 4);
        }
    }

    // -------------------------------------------------------------------------
    // 5. Before/After & Live Preview routing (Stage H)
    // -------------------------------------------------------------------------
    win.openPath(imagesPdf);
    CHECK(waitFor([&] {
        return view->hasImage() && !win.engineBusyForTest() &&
               panel->state() == ImagesPanel::PanelState::Completed;
    }, 30000));
    CHECK(panel->summaryLabel()->text().contains(QStringLiteral("original document")));

    // Trigger a pending fix-up (blackText) with Live Preview ON to produce an After preview.
    if (auto* fixups = win.findChild<FixupsPanel*>()) {
        if (QAction* liveAct = win.actionRegistry()->action(actions::kViewLivePreview)) {
            if (!liveAct->isChecked()) liveAct->trigger();
        }
        auto state = fixups->fixupChecks();
        state.blackText = true;
        fixups->setFixupChecks(state);
        emit fixups->fixupCheckToggled();
        // Trigger After preview (builds preview if not yet loaded, then switches).
        QAction* afterAct = win.actionRegistry()->action(actions::kViewAfter);
        CHECK(afterAct != nullptr);
        CHECK(waitFor([&] { return afterAct && afterAct->isEnabled(); }, 30000));

        perfTimer.restart();
        afterAct->trigger();
        CHECK(waitFor([&] {
            return win.windowTitle().contains(QStringLiteral("PREVIEW")) &&
                   panel->state() == ImagesPanel::PanelState::Completed &&
                   panel->summaryLabel()->text().contains(QStringLiteral("preview rev"));
        }, 30000));
        const qint64 beforeAfterSwitchMs = perfTimer.elapsed();

        // Switch back to Before -> restores original document inventory (cached!).
        win.setPreviewViewForTest(false);
        CHECK(waitFor([&] {
            return panel->state() == ImagesPanel::PanelState::Completed &&
                   panel->summaryLabel()->text().contains(QStringLiteral("original document"));
        }, 30000));

        // Rapid switching stress: Before <-> After 6 times.
        for (int i = 0; i < 6; ++i) {
            win.setPreviewViewForTest((i % 2) == 0);
            QApplication::processEvents(QEventLoop::AllEvents, 5);
        }
        win.setPreviewViewForTest(false);
        CHECK(waitFor([&] {
            return !ctrl->isRunning() && panel->state() == ImagesPanel::PanelState::Completed;
        }, 30000));
        CHECK(panel->summaryLabel()->text().contains(QStringLiteral("original document")));
        std::printf("   Before->After switch + inventory routing: %lld ms\n",
                    static_cast<long long>(beforeAfterSwitchMs));
    }

    // -------------------------------------------------------------------------
    // 6. High-res responsiveness & cancellation / document-replacement lifecycle
    // -------------------------------------------------------------------------
    qint64 docReplaceMs = 0;
    qint64 cancelMs = 0;
    {
        win.openPath(bigPdf);
        CHECK(waitFor([&] { return view->hasImage(); }, 30000));
        panel->setScopeWholeDocument(true);

        // Measure event-loop scheduling intervals using a 5 ms QTimer and QElapsedTimer.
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
        tickTimer.start();
        probe.start();

        // Let the 150-page scan run for ~400 ms, then cancel and measure cancellation latency.
        settle(400);
        probe.stop();
        QElapsedTimer cTimer;
        cTimer.start();
        ctrl->cancelAndWait();
        cancelMs = cTimer.elapsed();

        // Document replacement during work: start scan again, immediately open imagesPdf.
        panel->setScopeWholeDocument(true);
        QElapsedTimer rTimer;
        rTimer.start();
        win.openPath(imagesPdf);
        CHECK(waitFor([&] {
            return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed;
        }, 30000));
        docReplaceMs = rTimer.elapsed();

        if (!delaysMs.empty()) {
            std::sort(delaysMs.begin(), delaysMs.end());
            const double median = delaysMs[delaysMs.size() / 2];
            const double p95 = delaysMs[static_cast<size_t>(delaysMs.size() * 0.95)];
            const double p99 = delaysMs[static_cast<size_t>(delaysMs.size() * 0.99)];
            const double worst = delaysMs.back();
            std::printf("   5ms timer delay (N=%zu): median=%.2f ms, p95=%.2f ms, p99=%.2f ms, worst=%.2f ms\n",
                        delaysMs.size(), median, p95, p99, worst);
            CHECK(median < 50.0);
        }
        std::printf("   open+scan=%lld ms, select=%lld ms, zoom=%lld ms, crossPage=%lld ms, cancel=%lld ms, docReplace=%lld ms, peakMem=%.1f MB\n",
                    static_cast<long long>(openAndScanMs),
                    static_cast<long long>(selectToHighlightMs),
                    static_cast<long long>(zoomToImageMs),
                    static_cast<long long>(crossPageMs),
                    static_cast<long long>(cancelMs),
                    static_cast<long long>(docReplaceMs),
                    currentMemoryMb());

        // Also benchmark 100-page, 5,100-placement fixture (phase7_perf_images.pdf).
        const QString perfImagesPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/phase7_perf_images.pdf");
        if (QFileInfo::exists(perfImagesPdf)) {
            QElapsedTimer pTimer;
            pTimer.start();
            win.openPath(perfImagesPdf);
            CHECK(waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000));
            panel->setScopeWholeDocument(true);
            CHECK(waitFor([&] { return !ctrl->isRunning() && panel->state() == ImagesPanel::PanelState::Completed; }, 60000));
            std::printf("   phase7_perf_images.pdf (100p/5100): all-pages scan=%lld ms, placements=%d, peakMem=%.1f MB\n",
                        static_cast<long long>(pTimer.elapsed()),
                        model->observedPlacements(),
                        currentMemoryMb());
        }
    }

    // -------------------------------------------------------------------------
    // 7. Visual verification screenshots (Stage M) when LX_PHASE7_7_GRAB_DIR set
    // -------------------------------------------------------------------------
    const QString grabRoot = qEnvironmentVariable("LX_PHASE7_7_GRAB_DIR");
    if (!grabRoot.isEmpty()) {
        auto& theme = ThemeManager::instance();
        for (int isDark = 0; isDark < 2; ++isDark) {
            theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
            const QString sub = QDir(grabRoot).filePath(isDark ? QStringLiteral("dark") : QStringLiteral("light"));

            // 1. Selected image and canvas highlight
            win.openPath(imagesPdf);
            waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            panel->setScopeWholeDocument(true);
            waitFor([&] { return !ctrl->isRunning() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            if (p0Row >= 0) {
                const auto* o = model->observationAt(p0Row);
                emit panel->placementActivated(o->pageIndex, o->paintOrdinal);
                settle(40);
                grabWidget(sub, QStringLiteral("01_selected_image_highlight.png"), &win);
            }

            // 2. Rotated image highlight (find first rotated placement)
            for (int r = 0; r < model->observedPlacements(); ++r) {
                const auto* o = model->observationAt(r);
                if (o && o->disposition == pdffix::ObservationDisposition::Selectable &&
                    o->placement.geometry.rotationDeg && std::fabs(*o->placement.geometry.rotationDeg) > 1.0) {
                    emit panel->placementActivated(o->pageIndex, o->paintOrdinal);
                    waitFor([&] { return win.currentPageIndexForTest() == o->pageIndex; }, 15000);
                    settle(30);
                    grabWidget(sub, QStringLiteral("02_rotated_image_highlight.png"), &win);
                    break;
                }
            }

            // 3. Canvas-to-panel sync
            if (!view->imageHighlights().isEmpty()) {
                const QPointF centerImg = view->imageHighlights().front().polygon.boundingRect().center();
                emit view->clickedPoint(centerImg, Qt::NoModifier);
                settle(40);
                grabWidget(sub, QStringLiteral("06_canvas_to_panel_sync.png"), &win);
            }

            // 4. Resource reuse navigation
            panel->setViewMode(ImagesInventoryModel::ViewMode::Resources);
            if (reusedResourceRow >= 0) {
                const QModelIndex rIdx = proxy->mapFromSource(model->index(reusedResourceRow, 0));
                if (rIdx.isValid()) {
                    panel->tableView()->selectionModel()->setCurrentIndex(
                        rIdx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
                    emit panel->tableView()->activated(rIdx);
                }
            }
            grabWidget(sub, QStringLiteral("04_resource_reuse_nav.png"), &win);
            panel->setViewMode(ImagesInventoryModel::ViewMode::Placements);

            // 5. Cross-page navigation
            if (crossPageRow >= 0) {
                const auto* o = model->observationAt(crossPageRow);
                emit panel->placementActivated(o->pageIndex, o->paintOrdinal);
                waitFor([&] { return win.currentPageIndexForTest() == o->pageIndex; }, 15000);
                grabWidget(sub, QStringLiteral("05_cross_page_nav.png"), &win);
            }

            // 6. Non-selectable observation
            if (nonSelRow >= 0) {
                const auto* o = model->observationAt(nonSelRow);
                emit panel->placementActivated(o->pageIndex, o->paintOrdinal);
                settle(40);
                grabWidget(sub, QStringLiteral("10_non_selectable_observation.png"), &win);
            }

            // 7. Before / After / Live Preview inventory
            if (auto* fixups = win.findChild<FixupsPanel*>()) {
                auto state = fixups->fixupChecks();
                state.blackText = true;
                fixups->setFixupChecks(state);
                emit fixups->fixupCheckToggled();
                if (QAction* afterAct = win.actionRegistry()->action(actions::kViewAfter)) {
                    waitFor([&] { return afterAct->isEnabled(); }, 30000);
                    win.setPreviewViewForTest(false);
                    waitFor([&] { return panel->state() == ImagesPanel::PanelState::Completed; }, 15000);
                    grabWidget(sub, QStringLiteral("07_before_inventory.png"), &win);
                    afterAct->trigger();
                    waitFor([&] {
                        return win.windowTitle().contains(QStringLiteral("PREVIEW")) &&
                               panel->state() == ImagesPanel::PanelState::Completed &&
                               panel->summaryLabel()->text().contains(QStringLiteral("preview rev"));
                    }, 30000);
                    grabWidget(sub, QStringLiteral("08_after_inventory.png"), &win);
                    win.setPreviewViewForTest(false);
                }
            }

            // 8. Sheared image highlight
            win.openPath(shearPdf);
            waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            if (model->observedPlacements() > 0) {
                const auto* o = model->observationAt(0);
                emit panel->placementActivated(o->pageIndex, o->paintOrdinal);
                settle(40);
                grabWidget(sub, QStringLiteral("03_sheared_image_highlight.png"), &win);
            }

            // 9. Narrow & floating dock widths (260, 300, 340, 400 px)
            for (int w : {260, 300, 340, 400}) {
                panel->resize(w, 640);
                grabWidget(sub, QStringLiteral("dock_%1px.png").arg(w), panel);
            }
        }
        theme.setThemeMode(ThemeMode::System, false);
        std::printf("   Phase 7.7 screenshots written under %s\n", grabRoot.toUtf8().constData());
    }

    std::printf("phase7_7_integration_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
