// View > Compare with another PDF: choosing the reference, running the comparison, showing its result.
// What counts as a difference is in core/PdfCompare.cpp.

#include "MainWindow.h"

#include "CompareReferenceView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/panels/BarcodePanel.h"
#include "ui/panels/ComparePanel.h"
#include "ui/panels/ObjectPropertiesPanel.h"
#include "ui/theme/OverlayColors.h"
#include "ImagesPanel.h"

#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>

namespace acts = librexpress::ui::actions;

namespace {

std::string utf8(const QString& text) { return text.toUtf8().toStdString(); }
bool sameFile(const QString& a, const QString& b) { return !a.isEmpty() && !b.isEmpty() && QFileInfo(a) == QFileInfo(b); }

/** What cannot be used while the canvas shows the reference: it would act on the PDF that is hidden. */
constexpr const char* kOwnPdfActions[] = {
    acts::kFileSave,          acts::kFileExportForPrint, acts::kSelectSameFill,    acts::kSelectSameStroke,
    acts::kFileStepRepeat,
    acts::kFileImposition,
    acts::kFileGangLabels,
    acts::kFileWhitePlate,
    acts::kFileTrapping,
    acts::kSelectClear,       acts::kEditReplaceColor,   acts::kEditConvertSpots,  acts::kEditAllowSpotToCmyk,
    acts::kEditTextToOutlines, acts::kEditSaveReplacements,
};

/** Offers the PDFs that are likely to be meant. Returns "" for Cancel; `browse` is set for "another file". */
QString askForReference(const QList<QPair<QString, QString>>& candidates, bool* browse, QWidget* parent) {
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("compareReferenceDialog"));
    dialog.setWindowTitle(QObject::tr("Compare with Another PDF"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* caption = new QLabel(QObject::tr("&Reference:"), &dialog);
    layout->addWidget(caption);
    auto* list = new QListWidget(&dialog);
    list->setObjectName(QStringLiteral("compareReferenceList"));
    list->setAccessibleName(QObject::tr("PDFs to compare with"));
    caption->setBuddy(list);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);  // the tooltip has the whole path
    list->setTextElideMode(Qt::ElideMiddle);
    for (const auto& [path, why] : candidates) {
        const QFileInfo file(path);
        auto* item = new QListWidgetItem(QObject::tr("%1\n%2 - %3").arg(file.fileName(), why, QDir::toNativeSeparators(file.absolutePath())), list);
        item->setData(Qt::UserRole, path);
        item->setToolTip(QDir::toNativeSeparators(path));
    }
    list->setCurrentRow(0);
    layout->addWidget(list, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* compare = buttons->addButton(QObject::tr("&Compare"), QDialogButtonBox::AcceptRole);
    compare->setObjectName(QStringLiteral("compareReferenceAccept"));
    compare->setDefault(true);
    auto* other = buttons->addButton(QObject::tr("Choose another &file..."), QDialogButtonBox::ActionRole);
    other->setObjectName(QStringLiteral("compareReferenceBrowse"));
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    QObject::connect(other, &QPushButton::clicked, &dialog, [&] {
        *browse = true;
        dialog.reject();
    });
    dialog.resize(520, 240);
    if (dialog.exec() != QDialog::Accepted || !list->currentItem()) return {};
    return list->currentItem()->data(Qt::UserRole).toString();
}

}  // namespace

void MainWindow::createCompareActions(QMenu* viewMenu) {
    const auto reg = [this](librexpress::ui::ActionSpec spec) { return actionRegistry_->registerAction(spec); };
    compareAction_ = reg({
        acts::kViewCompare, tr("Compare with another P&DF..."), tr("Compare"), QStringLiteral("scan-search"),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C), tr("List what would print differently from a reference PDF, ink by ink"),
        tr("Compare with another PDF"), tr("Choose a reference PDF and list the differences to it, ink by ink"),
    });
    showReferenceAction_ = reg({
        acts::kViewShowReference, tr("Show &reference"), tr("Show reference"), QStringLiteral("columns-2"),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B), tr("Switch the page between this PDF and the reference"),
        tr("Show the reference"), tr("Show the reference PDF at the same position and zoom"),
        QString(), true, false, false, false,
    });
    previousDifferenceAction_ = reg({
        acts::kViewPreviousDifference, tr("Pre&vious difference"), tr("Previous"), QString(),
        QKeySequence(Qt::SHIFT | Qt::Key_F3), tr("Go to the previous difference"), tr("Previous difference"),
        tr("Go to the previous area that differs from the reference"), QString(), false, false, false, false,
    });
    nextDifferenceAction_ = reg({
        acts::kViewNextDifference, tr("Ne&xt difference"), tr("Next"), QString(), QKeySequence(Qt::Key_F3),
        tr("Go to the next difference"), tr("Next difference"),
        tr("Go to the next area that differs from the reference"), QString(), false, false, false, false,
    });
    connect(compareAction_, &QAction::triggered, this, &MainWindow::chooseReference);
    connect(showReferenceAction_, &QAction::triggered, this, &MainWindow::showReference);
    connect(previousDifferenceAction_, &QAction::triggered, this, [this] { stepDifference(-1); });
    connect(nextDifferenceAction_, &QAction::triggered, this, [this] { stepDifference(1); });
    for (QAction* action : {compareAction_, showReferenceAction_, previousDifferenceAction_, nextDifferenceAction_})
        viewMenu->addAction(action);
}

void MainWindow::connectComparePanel() {
    using librexpress::ui::ComparePanel;
    comparePanel_->setActions(compareAction_, showReferenceAction_, previousDifferenceAction_, nextDifferenceAction_);
    connect(comparePanel_, &ComparePanel::compareAgainRequested, this, [this] { startComparison(referencePath_); });
    connect(comparePanel_, &ComparePanel::cancelRequested, this, [this] { compareCancel_.requestCancel(); });
    connect(comparePanel_, &ComparePanel::closeRequested, this, &MainWindow::closeComparison);
    connect(comparePanel_, &ComparePanel::areaActivated, this, &MainWindow::goToDifference);
    connect(comparePanel_, &ComparePanel::pageActivated, this, [this](int page) {
        if (!compareReport_) return;
        const auto& result = compareReport_->pages[static_cast<size_t>(page)];
        if (result.pageIndex < pageCount_) pageSpin_->setValue(result.pageIndex + 1);
        else showStatusMessage(tr("Page %1 is only in the reference.").arg(result.pageIndex + 1), 4000);
    });
    connect(panelCompareAction_, &QAction::toggled, this, [this](bool on) {
        if (on) showComparePanel();
    });
    connect(&compareWatcher_, &QFutureWatcher<CompareResult>::finished, this, &MainWindow::onCompareFinished);
    compareProgressTimer_.setInterval(100);
    connect(&compareProgressTimer_, &QTimer::timeout, this, [this] {
        if (compareProgress_) comparePanel_->setProgress(compareProgress_->load());
    });

    referenceView_ = new CompareReferenceView(view_, [this](const pdffix::PageSeparation& page) {
        // The inks that are switched on in the Separations panel, found by name: the order can differ.
        std::vector<pdffix::PlateState> states(page.planes.size());
        bool solo = false;
        for (const auto& state : states_) solo |= state.solo;
        for (size_t i = 0; i < page.planes.size(); ++i) {
            for (size_t j = 0; j < page_.planes.size() && j < states_.size(); ++j)
                if (page.planes[i].kind == page_.planes[j].kind && page.planes[i].name == page_.planes[j].name) states[i] = states_[j];
        }
        auto styles = pdffix::makePlateStyles(page, states);
        // A solo ink that the reference does not have leaves nothing to show, not everything.
        if (solo && std::none_of(states.begin(), states.end(), [](const auto& state) { return state.solo; }))
            for (auto& style : styles) style.enabled = false;
        QImage image(page.widthPx, page.heightPx, QImage::Format_RGBA8888);
        if (!image.isNull() && !pdffix::compositeRgba(page, styles, compositeOptions(), image.bits(),
                                                      static_cast<size_t>(image.bytesPerLine())))
            image = {};
        return image;
    }, this);
    connect(referenceView_, &CompareReferenceView::failed, this, [this](const QString& message) {
        showReference(false);
        showStatusMessage(tr("The reference cannot be shown: %1").arg(message), 7000);
    });
    connect(referenceView_, &CompareReferenceView::hovered, this,
            [this](const QPointF& positionPt, const pdffix::PageSeparation* page, const pdffix::InkSample* sample) {
                if (!page) setReadout(tr("Reference: move the mouse over the page to read ink values."));
                else setReadout(tr("Reference") + QStringLiteral("    ") + positionReadout(positionPt) +
                                (sample ? QStringLiteral("    ") + inkReadout(*page, *sample) : QString()));
            });
}

void MainWindow::showComparePanel() {
    QDockWidget* dock = workspaceManager_->dock(QStringLiteral("dockCompare"));
    QDockWidget* separations = workspaceManager_->dock(QStringLiteral("dockSeparations"));
    // A tab next to Separations has room for the list; on its own Qt would squeeze it in above the other panels.
    if (!dock->isFloating() && !separations->isFloating() && !separations->isHidden() && tabifiedDockWidgets(dock).isEmpty() &&
        dockWidgetArea(dock) == dockWidgetArea(separations))
        tabifyDockWidget(separations, dock);
    dock->show();
    dock->raise();
}

void MainWindow::chooseReference() {
    if (currentPath_.isEmpty()) {
        showStatusMessage(tr("Open a PDF first."), 3000);
        return;
    }
    if (comparing_) {
        showStatusMessage(tr("A comparison is running. Cancel it first."), 4000);
        return;
    }
    QList<QPair<QString, QString>> candidates;
    if (const QString original = knownOriginal(); !original.isEmpty())
        candidates.append({original, tr("The original, before it was saved")});
    for (const MainWindow* window : openWindows()) {
        const QString& path = window->currentPath_;
        if (path.isEmpty() || sameFile(path, currentPath_)) continue;
        if (std::none_of(candidates.begin(), candidates.end(), [&](const auto& known) { return sameFile(known.first, path); }))
            candidates.append({path, tr("Open in another window")});
    }
    bool browse = candidates.isEmpty();
    QString path;
    if (!browse) path = askForReference(candidates, &browse, this);
    if (browse)
        path = QFileDialog::getOpenFileName(this, tr("Choose the Reference PDF"), QFileInfo(currentPath_).absolutePath(),
                                            tr("PDF files (*.pdf);;All files (*)"));
    if (!path.isEmpty()) startComparison(path);
}

void MainWindow::startComparison(const QString& reference) {
    if (currentPath_.isEmpty() || reference.isEmpty()) return;
    if (comparing_ || inPlaceSaving_) {
        showStatusMessage(tr("Please wait for the current operation to finish."), 3000);
        return;
    }
    const auto ops = pdffix::pexport::makeWinFileOps();
    if (!replacementSource_ || !pdffix::replacementSourceMatches(*ops, utf8(currentPath_), *replacementSource_)) {
        showStatusMessage(tr("The PDF was changed by another program after it was opened. Open it again first."), 7000);
        return;
    }
    compareCancel_.requestCancel();
    compareWatcher_.waitForFinished();  // a comparison that was closed; it ends within one tile
    showReference(false);
    compareReport_.reset();
    comparePage_ = compareArea_ = -1;
    compareStale_ = compareDiscard_ = pendingDifferenceZoom_ = false;
    referencePath_ = QFileInfo(reference).absoluteFilePath();
    comparing_ = true;
    compareCancel_ = pdffix::CancellationSource{};
    compareProgress_ = std::make_shared<std::atomic<double>>(0.0);
    comparePanel_->setReport(nullptr);
    comparePanel_->setReference(referencePath_);
    comparePanel_->setRunning(true);
    compareProgressTimer_.start();
    if (!comparePanel_->isVisible()) showComparePanel();
    syncComparison();

    pdffix::PdfCompareOptions options;
    options.allowedLevels = comparePanel_->allowedLevels();
    options.pageIndex = comparePanel_->allPages() ? -1 : pageIndex_;
    compareWatcher_.setFuture(QtConcurrent::run([current = utf8(currentPath_), other = utf8(referencePath_), options,
                                                 cancel = compareCancel_.token(), progress = compareProgress_] {
        CompareResult result;
        result.ok = pdffix::comparePdfs(current, other, options, &result.report, &result.error, cancel,
                                        [&](double done) { progress->store(done); });
        return result;
    }));
}

void MainWindow::onCompareFinished() {
    CompareResult result = compareWatcher_.future().takeResult();
    compareProgressTimer_.stop();
    comparing_ = false;
    comparePanel_->setRunning(false);
    if (compareDiscard_) {
        compareDiscard_ = false;
        return;
    }
    if (result.ok) compareReport_ = std::move(result.report);
    comparePanel_->setReport(compareReport_ ? &*compareReport_ : nullptr, QString::fromStdString(result.error));
    comparePanel_->setStale(compareStale_ && compareReport_);
    syncComparison();
}

void MainWindow::closeComparison() {
    if (referencePath_.isEmpty()) return;
    compareDiscard_ = comparing_;
    compareCancel_.requestCancel();
    showReference(false);
    compareReport_.reset();
    comparePage_ = compareArea_ = -1;
    compareStale_ = pendingDifferenceZoom_ = false;
    referencePath_.clear();
    comparePanel_->setReport(nullptr);
    comparePanel_->setReference({});
    syncComparison();
}

void MainWindow::markComparisonStale() {
    if (referencePath_.isEmpty()) return;
    compareStale_ = true;
    if (comparing_) compareCancel_.requestCancel();
    else comparePanel_->setStale(compareReport_.has_value());
}

void MainWindow::releaseComparedFile(const QString& path) {
    for (MainWindow* window : openWindows()) {
        if (sameFile(window->barcodePage_.path, path)) window->clearBarcodes();
        const bool isReference = sameFile(window->referencePath_, path);
        if (window->comparing_ && (isReference || sameFile(window->currentPath_, path))) {
            window->compareCancel_.requestCancel();
            window->compareWatcher_.waitForFinished();
        }
        if (!isReference) continue;
        window->showReference(false);
        window->referenceView_->release();
        window->markComparisonStale();
    }
}

void MainWindow::showReference(bool on) {
    if (!referenceView_) return;
    if (on) {
        const auto ops = pdffix::pexport::makeWinFileOps();
        QString problem;
        if (!compareReport_ || !havePage_) problem = tr("Compare with another PDF first.");
        else if (pageIndex_ >= compareReport_->referencePageCount) problem = tr("The reference has no page %1.").arg(pageIndex_ + 1);
        else if (!pdffix::replacementSourceMatches(*ops, utf8(referencePath_), compareReport_->referenceStat))
            problem = tr("The reference changed on disk. Compare again.");
        if (!problem.isEmpty()) {
            showStatusMessage(problem, 5000);
            on = false;
        }
    }
    const bool changed = on != referenceView_->isShown();
    showReferenceAction_->setChecked(on);
    if (!changed) return;
    if (on) {
        if (showingPreview_) setPreviewView(false);  // the comparison is about the saved file
        view_->setHoverRect(QRectF());
        view_->clearHoverCard();
        referenceView_->setLabel(tr("Reference: %1").arg(QFileInfo(referencePath_).fileName()));
        referenceView_->show({referencePath_, pageIndex_, page_.widthPx, viewerUsage_});
    } else {
        referenceView_->hide();
        setReadout(tr("Move the mouse over the page to read ink values."));
        scheduleDetail();  // the view may have moved meanwhile
    }
    for (const char* id : kOwnPdfActions)
        if (QAction* action = actionRegistry_->action(QLatin1String(id))) action->setEnabled(!on);
    for (QWidget* panel : {static_cast<QWidget*>(objectsPanel_), static_cast<QWidget*>(preflightPanel_),
                           static_cast<QWidget*>(fixupsPanel_), static_cast<QWidget*>(imagesPanel_),
                           static_cast<QWidget*>(propertiesPanel_), static_cast<QWidget*>(barcodePanel_)})
        if (panel) panel->setEnabled(!on);
}

bool MainWindow::referenceInTheWay() {
    if (!referenceView_ || !referenceView_->isShown()) return false;
    showStatusMessage(tr("The page shows the reference. Switch back with View > Show reference first."), 5000);
    return true;
}

void MainWindow::syncComparison() {
    if (!referenceView_) return;
    const bool ready = compareReport_.has_value();
    bool areas = false;
    if (ready) for (const auto& page : compareReport_->pages) areas |= !page.areas.empty();
    showReferenceAction_->setEnabled(ready);
    previousDifferenceAction_->setEnabled(areas);
    nextDifferenceAction_->setEnabled(areas);

    if (referenceView_->isShown()) {
        if (ready && pageIndex_ < compareReport_->referencePageCount) {
            referenceView_->show({referencePath_, pageIndex_, page_.widthPx, viewerUsage_});
        } else {
            showReference(false);
            showStatusMessage(tr("The reference has no page %1.").arg(pageIndex_ + 1), 5000);
        }
    }
    if (!compareLabel_ && ready) {
        compareLabel_ = new QLabel(view_);
        compareLabel_->setObjectName(QStringLiteral("compareLabel"));
        compareLabel_->setProperty("lxInfoCard", true);
        compareLabel_->setTextFormat(Qt::PlainText);
        compareLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
        compareLabel_->move(8, 8);
    }
    if (compareLabel_) {
        const QString name = QFileInfo(currentPath_).fileName();
        compareLabel_->setText(showingPreview_ ? tr("After (unsaved changes): %1").arg(name) : tr("This PDF: %1").arg(name));
        compareLabel_->adjustSize();
        compareLabel_->setVisible(ready);
    }
    if (pendingDifferenceZoom_ && havePage_ && page_.pageIndex == pageIndex_ && !objectScanBusy_) showCurrentDifference();
    else refreshOverlays();
}

void MainWindow::stepDifference(int direction) {
    if (!compareReport_) return;
    const auto& pages = compareReport_->pages;
    std::vector<std::pair<int, int>> all;
    for (size_t i = 0; i < pages.size(); ++i)
        for (size_t j = 0; j < pages[i].areas.size(); ++j) all.emplace_back(static_cast<int>(i), static_cast<int>(j));
    if (all.empty()) return;
    const int count = static_cast<int>(all.size());
    int position = 0;
    if (compareArea_ >= 0) {
        const auto current = std::lower_bound(all.begin(), all.end(), std::pair(comparePage_, compareArea_));
        position = (static_cast<int>(current - all.begin()) + direction + count) % count;
    } else {  // nothing chosen yet: start with the page on screen
        const auto here = std::find_if(all.begin(), all.end(), [&](const auto& area) {
            return pages[static_cast<size_t>(area.first)].pageIndex >= pageIndex_;
        });
        position = here == all.end() ? 0 : static_cast<int>(here - all.begin());
        if (direction < 0) position = (position + count - 1) % count;
    }
    goToDifference(all[static_cast<size_t>(position)].first, all[static_cast<size_t>(position)].second);
}

void MainWindow::goToDifference(int page, int area) {
    if (!compareReport_ || page < 0 || page >= static_cast<int>(compareReport_->pages.size())) return;
    const auto& result = compareReport_->pages[static_cast<size_t>(page)];
    if (area < 0 || area >= static_cast<int>(result.areas.size()) || result.pageIndex >= pageCount_) return;
    comparePage_ = page;
    compareArea_ = area;
    pendingDifferenceZoom_ = true;
    comparePanel_->setCurrentArea(page, area);
    if (showingPreview_) beforeAction_->trigger();  // the areas belong to the saved file
    if (result.pageIndex != pageIndex_) pageSpin_->setValue(result.pageIndex + 1);
    // Otherwise onRenderFinished() goes on from here.
    if (havePage_ && page_.pageIndex == pageIndex_ && !objectScanBusy_) showCurrentDifference();
}

void MainWindow::showCurrentDifference() {
    pendingDifferenceZoom_ = false;
    refreshOverlays();
    if (!compareReport_ || compareArea_ < 0 || page_.pageWidthPt <= 0 || page_.pageHeightPt <= 0) return;
    const auto& area = compareReport_->pages[static_cast<size_t>(comparePage_)].areas[static_cast<size_t>(compareArea_)];
    // At least 36 pt (13 mm) of the surroundings, or a dot would fill the window.
    const double width = std::max(36.0, (area.x1Pt - area.x0Pt) * 1.2), height = std::max(36.0, (area.y1Pt - area.y0Pt) * 1.2);
    const double x = (area.x0Pt + area.x1Pt) / 2.0, y = (area.y0Pt + area.y1Pt) / 2.0;
    const double sx = page_.widthPx / static_cast<double>(page_.pageWidthPt), sy = page_.heightPx / static_cast<double>(page_.pageHeightPt);
    view_->zoomToImageRect(QRectF((x - width / 2) * sx, (y - height / 2) * sy, width * sx, height * sy), 0.05);
}

QList<PageView::OverlayRect> MainWindow::compareOverlays() const {
    QList<PageView::OverlayRect> overlays;
    if (!compareReport_ || showingPreview_ || page_.pageWidthPt <= 0 || page_.pageHeightPt <= 0) {
        if (referenceView_) referenceView_->setOverlays({});
        return overlays;
    }
    const double sx = page_.widthPx / static_cast<double>(page_.pageWidthPt), sy = page_.heightPx / static_cast<double>(page_.pageHeightPt);
    constexpr double kGapPt = 1.5;  // so that the outline does not cover the difference
    for (size_t i = 0; i < compareReport_->pages.size(); ++i) {
        const auto& page = compareReport_->pages[i];
        if (page.pageIndex != pageIndex_) continue;
        for (size_t j = 0; j < page.areas.size(); ++j) {
            const auto& area = page.areas[j];
            const bool current = static_cast<int>(i) == comparePage_ && static_cast<int>(j) == compareArea_;
            const QRectF rect(QPointF((area.x0Pt - kGapPt) * sx, (area.y0Pt - kGapPt) * sy),
                              QPointF((area.x1Pt + kGapPt) * sx, (area.y1Pt + kGapPt) * sy));
            overlays.append({rect, librexpress::ui::overlay_colors::kCompareArea,
                             current ? tr("Difference %1").arg(j + 1) : QString(), current ? Qt::SolidLine : Qt::DashLine});
        }
    }
    referenceView_->setOverlays(overlays);
    return overlays;
}
