// The Barcodes panel: running the check on the page that is on screen, and showing the codes on it.
// What is found and how it is judged is in core/BarcodeCheck.cpp.

#include "MainWindow.h"

#include "ui/panels/BarcodePanel.h"
#include "ui/theme/OverlayColors.h"

#include <QDockWidget>
#include <QSettings>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>

namespace {
constexpr const char* kWebSetting = "barcodes/webRunsDown";
}

void MainWindow::connectBarcodePanel() {
    using librexpress::ui::BarcodePanel;
    barcodePanel_->setWebRunsDown(QSettings().value(QLatin1String(kWebSetting), true).toBool());
    connect(barcodePanel_, &BarcodePanel::webDirectionChanged, this, [](bool down) { QSettings().setValue(QLatin1String(kWebSetting), down); });
    connect(barcodePanel_, &BarcodePanel::checkRequested, this, [this] { startBarcodeCheck({}); });
    connect(barcodePanel_, &BarcodePanel::cancelRequested, this, [this] { barcodeCancel_.requestCancel(); });
    connect(barcodePanel_, &BarcodePanel::markAreaRequested, this, [this](bool on) {
        if (on && !canCheckBarcodes()) {
            barcodePanel_->setMarking(false);
            return;
        }
        view_->setMarkingArea(on);
        if (on) showStatusMessage(tr("Drag a frame around the barcode. Press Esc to stop."), 8000);
    });
    connect(view_, &PageView::markingStopped, this, [this] {
        barcodePanel_->setMarking(false);
        clearStatusMessage();  // "Drag a frame..."
    });
    connect(view_, &PageView::areaMarked, this, &MainWindow::startBarcodeCheck);
    connect(barcodePanel_, &BarcodePanel::currentCodeChanged, this, [this](int, bool chosenByUser) {
        refreshOverlays();
        if (chosenByUser) showCurrentBarcode();
    });
    connect(panelBarcodesAction_, &QAction::toggled, this, [this](bool on) {
        if (!on) return;
        QDockWidget* dock = workspaceManager_->dock(QStringLiteral("dockBarcodes"));
        QDockWidget* preflight = workspaceManager_->dock(QStringLiteral("dockPreflight"));
        if (!dock->isFloating() && !preflight->isFloating() && !preflight->isHidden() && tabifiedDockWidgets(dock).isEmpty() &&
            dockWidgetArea(dock) == dockWidgetArea(preflight))
            tabifyDockWidget(preflight, dock);
        dock->show();
        dock->raise();
    });
    connect(&barcodeWatcher_, &QFutureWatcher<BarcodeResult>::finished, this, &MainWindow::onBarcodesFinished);
    barcodeProgressTimer_.setInterval(100);
    connect(&barcodeProgressTimer_, &QTimer::timeout, this, [this] {
        if (barcodeProgress_) barcodePanel_->setProgress(barcodeProgress_->load());
    });
}

bool MainWindow::canCheckBarcodes() {
    if (currentPath_.isEmpty()) {
        showStatusMessage(tr("Open a PDF first."), 3000);
        return false;
    }
    if (referenceInTheWay()) return false;
    if (!havePage_ || busy_ || inPlaceSaving_ || page_.pageIndex != pageIndex_ || page_.pageWidthPt <= 0 || page_.pageHeightPt <= 0) {
        showStatusMessage(tr("Please wait for the current operation to finish."), 3000);
        return false;
    }
    const auto ops = pdffix::pexport::makeWinFileOps();
    if (!showingPreview_ &&
        (!replacementSource_ || !pdffix::replacementSourceMatches(*ops, currentPath_.toUtf8().toStdString(), *replacementSource_))) {
        showStatusMessage(tr("The PDF was changed by another program after it was opened. Open it again first."), 7000);
        return false;
    }
    return true;
}

MainWindow::BarcodePage MainWindow::barcodePageOnScreen() const {
    return {showingPreview_ ? previewPath_ : currentPath_, pageIndex_};
}

void MainWindow::startBarcodeCheck(const QRectF& imageArea) {
    if (checkingBarcodes_ || !canCheckBarcodes()) return;
    clearBarcodes();
    checkingBarcodes_ = true;
    barcodePage_ = barcodePageOnScreen();
    barcodeCancel_ = pdffix::CancellationSource{};
    barcodeProgress_ = std::make_shared<std::atomic<double>>(0.0);

    pdffix::BarcodeSearch search;
    search.pageIndex = pageIndex_;
    search.hasArea = !imageArea.isNull();
    if (search.hasArea) {
        const double x = page_.pageWidthPt / static_cast<double>(page_.widthPx), y = page_.pageHeightPt / static_cast<double>(page_.heightPx);
        search.areaPt[0] = imageArea.left() * x;
        search.areaPt[1] = imageArea.top() * y;
        search.areaPt[2] = imageArea.right() * x;
        search.areaPt[3] = imageArea.bottom() * y;
        barcodeArea_ = QRectF(QPointF(search.areaPt[0], search.areaPt[1]), QPointF(search.areaPt[2], search.areaPt[3]));
    }
    barcodeSearched_ = (showingPreview_ ? tr("page %1 (with the unsaved changes)") : tr("page %1 (saved file)")).arg(pageIndex_ + 1);
    barcodePanel_->clearReport(tr("Looking for barcodes on %1...").arg(barcodeSearched_));
    barcodePanel_->setRunning(true);
    barcodeProgressTimer_.start();
    refreshOverlays();
    barcodeWatcher_.setFuture(QtConcurrent::run([path = barcodePage_.path.toUtf8().toStdString(), search, run = barcodeRun_,
                                                 cancel = barcodeCancel_.token(), progress = barcodeProgress_] {
        BarcodeResult result;
        result.run = run;
        result.ok = pdffix::findBarcodes(path, search, cancel, [&](double done) { progress->store(done); }, &result.report, &result.error);
        return result;
    }));
}

void MainWindow::onBarcodesFinished() {
    BarcodeResult result = barcodeWatcher_.future().takeResult();
    if (result.run != barcodeRun_) return;  // the page changed meanwhile
    checkingBarcodes_ = false;
    barcodeProgressTimer_.stop();
    barcodePanel_->setRunning(false);
    if (result.ok) barcodeCodes_ = result.report.codes;
    if (result.ok) barcodePanel_->setReport(std::move(result.report), barcodeSearched_, !barcodeArea_.isNull());
    else barcodePanel_->clearReport(tr("The page could not be checked: %1").arg(QString::fromStdString(result.error)), true);
    refreshOverlays();
}

void MainWindow::stopBarcodeCheck() {
    barcodeCancel_.requestCancel();
    barcodeWatcher_.waitForFinished();
}

void MainWindow::clearBarcodes() {
    if (!barcodePanel_) return;
    ++barcodeRun_;
    if (view_) view_->setMarkingArea(false);
    if (checkingBarcodes_) {
        stopBarcodeCheck();
        checkingBarcodes_ = false;
        barcodeProgressTimer_.stop();
        barcodePanel_->setRunning(false);
    }
    const bool hadResult = !barcodePage_.path.isEmpty();
    barcodePage_ = {};
    barcodeArea_ = {};
    barcodeCodes_.clear();
    if (hadResult) barcodePanel_->clearReport();
}

void MainWindow::syncBarcodes() {
    if (!(barcodePage_ == barcodePageOnScreen())) clearBarcodes();
}

void MainWindow::showCurrentBarcode() {
    const int current = barcodePanel_->currentCode();
    if (current < 0 || current >= static_cast<int>(barcodeCodes_.size()) || page_.pageWidthPt <= 0 || page_.pageHeightPt <= 0) return;
    const double sx = page_.widthPx / static_cast<double>(page_.pageWidthPt), sy = page_.heightPx / static_cast<double>(page_.pageHeightPt);
    const QRectF box = barcodeBox(barcodeCodes_[static_cast<size_t>(current)]);
    view_->zoomToImageRect(QRectF(box.x() * sx, box.y() * sy, box.width() * sx, box.height() * sy), 0.3);
}

QRectF MainWindow::barcodeBox(const pdffix::FoundBarcode& code) {
    const double* c = code.cornersPt;
    const auto [left, right] = std::minmax({c[0], c[2], c[4], c[6]});
    const auto [top, bottom] = std::minmax({c[1], c[3], c[5], c[7]});
    return QRectF(QPointF(left, top), QPointF(right, bottom));
}

QList<PageView::OverlayRect> MainWindow::barcodeOverlays() const {
    QList<PageView::OverlayRect> overlays;
    if (!barcodePanel_ || page_.pageWidthPt <= 0 || page_.pageHeightPt <= 0 || !(barcodePage_ == barcodePageOnScreen()) ||
        page_.pageIndex != pageIndex_)
        return overlays;
    const double sx = page_.widthPx / static_cast<double>(page_.pageWidthPt), sy = page_.heightPx / static_cast<double>(page_.pageHeightPt);
    constexpr double kGapPt = 1.5;  // so that the frame does not cover the bars
    const auto add = [&](const QRectF& box, double gap, Qt::PenStyle style) {
        const QRectF wide = box.adjusted(-gap, -gap, gap, gap);
        overlays.append({QRectF(wide.x() * sx, wide.y() * sy, wide.width() * sx, wide.height() * sy),
                         librexpress::ui::overlay_colors::kBarcode, {}, style});
    };
    if (!barcodeArea_.isNull()) add(barcodeArea_, 0, Qt::DotLine);
    for (size_t i = 0; i < barcodeCodes_.size(); ++i) {
        // No words in the frame: they would lie on the bars.
        add(barcodeBox(barcodeCodes_[i]), kGapPt, static_cast<int>(i) == barcodePanel_->currentCode() ? Qt::SolidLine : Qt::DashLine);
    }
    return overlays;
}
