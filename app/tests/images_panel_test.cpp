// images_panel_test: Phase 7.6 Images dock — model, filtering/sorting, five-state presentation,
// and the async scan lifecycle through the REAL ImageInventoryController.
//
// Deterministic: the model sections use a synthetic inventory (no MuPDF); the lifecycle section
// waits on the controller's own signals with an event-loop pump (house CHECK/main convention).
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QTimer>

#include <cmath>

#include <QDir>
#include <cstdio>

#include "ImageInventoryController.h"
#include "ImageInventory.h"
#include "ImagesInventoryModel.h"
#include "ImagesPanel.h"
#include "PdfSeparationEngine.h"

#include "ui/theme/ThemeManager.h"

using namespace librexpress::ui;

#ifndef PDFFIX_TESTDATA_DIR
#error "PDFFIX_TESTDATA_DIR must be defined"
#endif

namespace {

int g_checks = 0, g_failures = 0;

void CHECK(bool ok) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAIL images_panel_test check #%d\n", g_checks);
    }
}

bool waitFor(const std::function<bool()>& condition, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (condition()) return true;
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return condition();
}

pdffix::ImageInventory makeInventory() {
    pdffix::ImageInventory inv;
    inv.generation = 7;
    inv.requestedPages = {0, 1};
    inv.pageStates = {pdffix::PageScanState::Scanned, pdffix::PageScanState::Scanned};
    inv.status = pdffix::InventoryStatus::Complete;

    pdffix::ImageResource r10;
    r10.key = "x10";
    r10.origin = pdffix::ImageOrigin::XObject;
    r10.xref = 10;
    r10.widthPx = pdffix::Meta<int>::known(600);
    r10.heightPx = pdffix::Meta<int>::known(400);
    r10.bitsPerComponent = pdffix::Meta<int>::known(8);
    r10.colorSpaceKind = pdffix::Meta<pdffix::ColorSpaceKind>::known(pdffix::ColorSpaceKind::Cmyk);
    r10.colorSpaceName = pdffix::Meta<std::string>::known("DeviceCMYK");
    r10.encoding = pdffix::Meta<std::string>::known("jpeg");
    r10.filterChain = pdffix::Meta<std::vector<std::string>>::known({"DCTDecode"});
    r10.mask = pdffix::Meta<pdffix::MaskKind>::known(pdffix::MaskKind::SoftMask);
    r10.maskWidthPx = pdffix::Meta<int>::known(300);
    r10.maskHeightPx = pdffix::Meta<int>::known(200);
    inv.resources.push_back(r10);

    pdffix::ImageResource r11;
    r11.key = "i:p0:0";
    r11.origin = pdffix::ImageOrigin::Inline;
    r11.widthPx = pdffix::Meta<int>::known(2);
    r11.heightPx = pdffix::Meta<int>::known(2);
    r11.bitsPerComponent = pdffix::Meta<int>::known(8);
    r11.colorSpaceKind = pdffix::Meta<pdffix::ColorSpaceKind>::known(pdffix::ColorSpaceKind::Rgb);
    r11.encoding = pdffix::Meta<std::string>::unavailable(pdffix::MetaReason::InlineDictionaryDiscarded);
    r11.filterChain = pdffix::Meta<std::vector<std::string>>::unavailable(pdffix::MetaReason::InlineDictionaryDiscarded);
    r11.mask = pdffix::Meta<pdffix::MaskKind>::unavailable(pdffix::MetaReason::NotApplicable);
    inv.resources.push_back(r11);

    pdffix::ImageObservation o1;
    o1.pageIndex = 0;
    o1.paintOrdinal = 0;
    o1.disposition = pdffix::ObservationDisposition::Selectable;
    o1.objectId = 5;
    o1.resourceKey = std::string("x10");
    o1.origin = pdffix::ImageOrigin::XObject;
    const double ctm1[6] = {144.0, 0, 0, 96.0, 10, 10};   // 600x400 px over 2x1.333 in: worst 300 (boundary)
    o1.placement.geometry = pdffix::computePlacementGeometry(ctm1, 600, 400);
    inv.observations.push_back(o1);

    pdffix::ImageObservation o2 = o1;
    o2.pageIndex = 1;
    o2.objectId = 6;
    const double ctm2[6] = {288.0, 0, 0, 192.0, 10, 10};  // double size: worst 150 (below)
    o2.placement.geometry = pdffix::computePlacementGeometry(ctm2, 600, 400);
    inv.observations.push_back(o2);

    pdffix::ImageObservation o3;
    o3.pageIndex = 0;
    o3.paintOrdinal = 1;
    o3.disposition = pdffix::ObservationDisposition::Selectable;
    o3.objectId = 7;
    o3.resourceKey = std::string("i:p0:9");
    o3.origin = pdffix::ImageOrigin::Inline;
    const double ctm3[6] = {12.0, 0, 0, 12.0, 10, 10};
    o3.placement.geometry = pdffix::computePlacementGeometry(ctm3, 2, 2);
    inv.observations.push_back(o3);
    return inv;
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    {
        std::printf("-- model\n");
        ImagesInventoryModel model;
        CHECK(model.rowCount() == 0);
        model.setThresholds(300, 300, 600);
        model.setInventory(makeInventory());
        CHECK(model.rowCount() == 3);
        CHECK(model.observedPlacements() == 3);
        CHECK(model.verifiedResources() == 2);
        CHECK(model.inventoryComplete());

        CHECK(model.data(model.index(0, 5), Qt::DisplayRole).toString() == QStringLiteral("Meets threshold"));
        CHECK(model.data(model.index(1, 5), Qt::DisplayRole).toString() == QStringLiteral("Below threshold"));
        CHECK(model.data(model.index(2, 5), Qt::DisplayRole).toString() == QStringLiteral("Unknown"));
        CHECK(model.belowThresholdCount() == 1);
        CHECK(model.unknownCount() == 1);
        const QVariant ppi = model.data(model.index(1, 4), ImagesInventoryModel::kSortRole);
        CHECK(ppi.canConvert<double>() && std::fabs(ppi.toDouble() - 150.0) < 1e-9);

        model.setViewMode(ImagesInventoryModel::ViewMode::Resources);
        CHECK(model.rowCount() == 2);
        CHECK(model.data(model.index(0, 5)).toInt() == 2);
        CHECK(model.data(model.index(0, 6)).toInt() == 2);
        const QVariant lowest = model.data(model.index(0, 7), ImagesInventoryModel::kSortRole);
        CHECK(lowest.canConvert<double>() && std::fabs(lowest.toDouble() - 150.0) < 1e-9);
        CHECK(model.data(model.index(0, 8), Qt::DisplayRole).toString() == QStringLiteral("Below threshold"));
        CHECK(model.data(model.index(0, 4), Qt::DisplayRole).toString() == QStringLiteral("Jpeg"));
        CHECK(model.data(model.index(1, 4), Qt::DisplayRole).toString() == QStringLiteral("Unavailable"));
    }

    {
        std::printf("-- proxy\n");
        ImagesInventoryModel model;
        model.setThresholds(300, 300, 600);
        model.setInventory(makeInventory());
        ImagesProxyModel proxy;
        proxy.setSourceModel(&model);

        CHECK(proxy.rowCount() == 3);
        proxy.setFilter(ImagesProxyModel::Filter::BelowThreshold);
        CHECK(proxy.rowCount() == 1);
        proxy.setFilter(ImagesProxyModel::Filter::Reused);
        CHECK(proxy.rowCount() == 2);
        proxy.setFilter(ImagesProxyModel::Filter::Inline);
        CHECK(proxy.rowCount() == 1);
        proxy.setFilter(ImagesProxyModel::Filter::MaskBearing);
        CHECK(proxy.rowCount() == 2);
        proxy.setFilter(ImagesProxyModel::Filter::UnknownIncomplete);
        CHECK(proxy.rowCount() == 1);

        proxy.setFilter(ImagesProxyModel::Filter::All);
        proxy.setSearchText(QStringLiteral("x10"));
        CHECK(proxy.rowCount() == 2);
        proxy.setSearchText(QStringLiteral("DeviceCMYK"));
        CHECK(proxy.rowCount() == 2);
        proxy.setSearchText(QString());
        CHECK(proxy.rowCount() == 3);

        proxy.sort(4, Qt::AscendingOrder);
        // Ascending numeric: the inline 12-ppi row sorts first (its value is real, not zero);
        // unavailable values (-1 sentinel) would sort before it, and none exist in this inventory.
        CHECK(proxy.data(proxy.index(0, 4), ImagesInventoryModel::kSortRole).toDouble() == 12.0);
        CHECK(proxy.data(proxy.index(proxy.rowCount() - 1, 4), ImagesInventoryModel::kSortRole).toDouble() == 300.0);
        proxy.sort(-1, Qt::AscendingOrder);
    }

    {
        std::printf("-- panel\n");
        ImagesPanel panel;
        panel.setHasDocument(false);
        CHECK(panel.state() == ImagesPanel::PanelState::NoDocument);
        CHECK(panel.visibleRowCount() == 0);

        panel.setHasDocument(true);
        panel.setState(ImagesPanel::PanelState::Ready);
        panel.setThresholds(300, 300, 600);
        panel.setInventory(makeInventory(), QStringLiteral("All pages (original document)"));
        CHECK(panel.state() == ImagesPanel::PanelState::Completed);
        CHECK(panel.visibleRowCount() == 3);

        panel.setThresholds(400, 300, 600);
        int below = 0;
        for (int r = 0; r < panel.visibleRowCount(); ++r) {
            const QModelIndex idx = panel.proxy()->index(r, 5);
            if (panel.proxy()->data(idx, Qt::DisplayRole).toString() == QStringLiteral("Below threshold")) ++below;
        }
        CHECK(below == 2);

        panel.clear();
        CHECK(panel.state() == ImagesPanel::PanelState::NoDocument);
        CHECK(panel.visibleRowCount() == 0);
    }

    {
        std::printf("-- lifecycle\n");
        pdffix::GenerationCounter generation;
        pdffix::PdfSeparationEngine engine;
        std::string err;
        CHECK(engine.loadDocument(PDFFIX_TESTDATA_DIR "/phase7_images.pdf", &err));
        ImageInventoryController controller(&engine, &generation);
        int finishCount = 0, progressCount = 0;
        bool lastAcceptedFlag = false;
        pdffix::InventoryJobResult lastResult;
        QObject::connect(&controller, &ImageInventoryController::scanFinished,
                         [&](bool accepted, const pdffix::InventoryJobResult& result) {
                             ++finishCount;
                             lastAcceptedFlag = accepted;
                             lastResult = result;
                         });
        QObject::connect(&controller, &ImageInventoryController::progressUpdated,
                         [&](const pdffix::InventoryJobProgress&) { ++progressCount; });

        controller.startDocumentScan();
        CHECK(waitFor([&] { return finishCount > 0; }, 30000));
        CHECK(lastAcceptedFlag);
        CHECK(lastResult.requestId == 1);
        CHECK(lastResult.inventory.isComplete());
        CHECK(lastResult.inventory.observations.size() > 0);
        CHECK(progressCount >= 2);

        controller.startPageScan(0);
        CHECK(waitFor([&] { return finishCount >= 2; }, 30000));
        CHECK(lastAcceptedFlag);
        CHECK(lastResult.requestId == 2);
        CHECK(lastResult.inventory.requestedPages.size() == 1);

        pdffix::PdfSeparationEngine bigEngine;
        CHECK(bigEngine.loadDocument(PDFFIX_TESTDATA_DIR "/preflight_big.pdf", &err));
        ImageInventoryController bigController(&bigEngine, &generation);
        int bigFinish = 0;
        pdffix::InventoryJobResult bigResult;
        QObject::connect(&bigController, &ImageInventoryController::scanFinished,
                         [&](bool accepted, const pdffix::InventoryJobResult& result) {
                             ++bigFinish;
                             bigResult = result;
                             (void)accepted;
                         });
        bigController.startDocumentScan();
        CHECK(waitFor([&] { return progressCount > 0 || bigFinish > 0; }, 30000));
        bigController.cancel();
        CHECK(waitFor([&] { return bigFinish > 0; }, 30000));
        CHECK(bigResult.status == pdffix::InventoryStatus::Cancelled);
        CHECK(bigResult.cancellationRequested);
        CHECK(!bigResult.inventory.isComplete());
        bigController.cancelAndWait();
        CHECK(!bigController.isRunning());

        generation.bump();
        ImageInventoryController genController(&engine, &generation);
        int genFinish = 0;
        bool genAccepted = true;
        QObject::connect(&genController, &ImageInventoryController::scanFinished,
                         [&](bool accepted, const pdffix::InventoryJobResult&) {
                             ++genFinish;
                             genAccepted = accepted;
                         });
        genController.startPageScan(0);
        generation.bump();
        CHECK(waitFor([&] { return genFinish > 0; }, 30000));
        CHECK(!genAccepted);
        genController.cancelAndWait();
    }

    {
        std::printf("-- responsiveness + grabs\n");
        // Stage J: measure the longest event-loop stall while a REAL 150-page scan runs and the
        // loop is pumped every ~20 ms. A stall is time between pumps beyond the requested wait —
        // i.e. the GUI event loop was blocked (page-granular engine work happens on the worker,
        // so stalls should stay small).
        pdffix::GenerationCounter gen;
        pdffix::PdfSeparationEngine bigEngine;
        std::string err;
        if (bigEngine.loadDocument(PDFFIX_TESTDATA_DIR "/preflight_big.pdf", &err)) {
            ImageInventoryController bigController(&bigEngine, &gen);
            int done = 0;
            QObject::connect(&bigController, &ImageInventoryController::scanFinished,
                             [&](bool, const pdffix::InventoryJobResult&) { done = 1; });
            qint64 worstStallMs = 0;
            bigController.startDocumentScan();
            QElapsedTimer timer;
            timer.start();
            while (!done && timer.elapsed() < 30000) {
                const qint64 before = timer.elapsed();
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                worstStallMs = std::max(worstStallMs, timer.elapsed() - before - 20);
            }
            bigController.cancelAndWait();
            std::printf("   event-loop worst stall during a 150-page scan: %lld ms (loop pumped at 20 ms)\n",
                        static_cast<long long>(worstStallMs));
            CHECK(worstStallMs < 500);
        }

        // Stage I: representative captures (Light and Dark, narrow and wide) when
        // LX_IMAGES_GRAB_DIR is set. Human-review evidence, not functional assertions.
        const QString grabRoot = qEnvironmentVariable("LX_IMAGES_GRAB_DIR");
        if (!grabRoot.isEmpty()) {
            auto& theme = ThemeManager::instance();
            ImagesPanel panel;
            panel.setHasDocument(true);
            panel.setThresholds(300, 300, 600);
            panel.setInventory(makeInventory(), QStringLiteral("All pages (original document)"));
            panel.resize(360, 620);
            for (int isDark = 0; isDark < 2; ++isDark) {
                theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
                QApplication::processEvents(QEventLoop::AllEvents, 50);
                QDir dir(QDir(grabRoot).filePath(isDark ? QStringLiteral("dark") : QStringLiteral("light")));
                dir.mkpath(QStringLiteral("."));
                panel.resize(300, 620);
                QApplication::processEvents(QEventLoop::AllEvents, 30);
                panel.grab().save(dir.filePath(QStringLiteral("images_panel_300px.png")));
                panel.resize(360, 620);
                QApplication::processEvents(QEventLoop::AllEvents, 30);
                panel.grab().save(dir.filePath(QStringLiteral("images_panel_360px.png")));
                panel.resize(640, 700);
                QApplication::processEvents(QEventLoop::AllEvents, 30);
                panel.grab().save(dir.filePath(QStringLiteral("images_panel_640px_floating.png")));
                panel.setViewMode(ImagesInventoryModel::ViewMode::Resources);
                QApplication::processEvents(QEventLoop::AllEvents, 30);
                panel.grab().save(dir.filePath(QStringLiteral("images_panel_resources.png")));
                panel.setViewMode(ImagesInventoryModel::ViewMode::Placements);
            }
            theme.setThemeMode(ThemeMode::System, false);
            std::printf("   captures written under %s\n", grabRoot.toUtf8().constData());
        } else {
            std::printf("   LX_IMAGES_GRAB_DIR not set: screenshots skipped\n");
        }
    }

    std::printf("images_panel_test: %d checks, %d failures\n", g_checks, g_failures);
    if (g_failures == 0) std::printf("images_panel_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
