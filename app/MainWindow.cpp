#include "MainWindow.h"

#include "PageView.h"

#include <QAction>
#include <QColor>
#include <QCheckBox>
#include <QComboBox>
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QDockWidget>
#include <QDialogButtonBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPixmap>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QStatusBar>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace {

enum Column { kColInk = 0, kColSolo = 1, kColCoverage = 2 };

QColor swatchColor(const pdffix::RgbF& rgb) {
    return QColor::fromRgbF(rgb.r, rgb.g, rgb.b);
}

}  // namespace

MainWindow::MainWindow() {
    setWindowTitle("pdffix");
    setAcceptDrops(true);
    buildUi();

    connect(&watcher_, &QFutureWatcher<RenderResult>::finished, this,
            &MainWindow::onRenderFinished);
    connect(&replaceWatcher_, &QFutureWatcher<ReplaceResult>::finished, this,
            &MainWindow::onReplaceFinished);
    connect(&outlineWatcher_, &QFutureWatcher<OutlineResult>::finished, this,
            &MainWindow::onOutlineFinished);
}

MainWindow::~MainWindow() {
    // A render in flight uses engine_; wait for it before the members go away.
    watcher_.waitForFinished();
    replaceWatcher_.waitForFinished();
    outlineWatcher_.waitForFinished();
    detailWatcher_.waitForFinished();
}

void MainWindow::buildUi() {
    view_ = new PageView(this);
    setCentralWidget(view_);

    // --- menu / toolbar ------------------------------------------------
    QAction* openAction = new QAction(tr("&Open..."), this);
    openAction->setShortcut(QKeySequence::Open);
    connect(openAction, &QAction::triggered, this, &MainWindow::chooseFile);

    QAction* quitAction = new QAction(tr("&Quit"), this);
    quitAction->setShortcut(QKeySequence::Quit);
    connect(quitAction, &QAction::triggered, this, &QWidget::close);

    QAction* fitAction = new QAction(tr("&Fit to window"), this);
    fitAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    connect(fitAction, &QAction::triggered, view_, &PageView::fitToWindow);

    QAction* actualAction = new QAction(tr("&Actual pixels"), this);
    actualAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_1));
    connect(actualAction, &QAction::triggered, view_, &PageView::actualSize);

    QMenu* fileMenu = menuBar()->addMenu(tr("&File"));
    fileMenu->addAction(openAction);
    fileMenu->addSeparator();
    fileMenu->addAction(quitAction);
    QAction* sameFillAction = new QAction(tr("Same &fill color"), this);
    sameFillAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F));
    connect(sameFillAction, &QAction::triggered, this,
            [this]() { selectSame(pdffix::ColorRole::Fill); });

    QAction* sameStrokeAction = new QAction(tr("Same &stroke color"), this);
    sameStrokeAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
    connect(sameStrokeAction, &QAction::triggered, this,
            [this]() { selectSame(pdffix::ColorRole::Stroke); });

    QAction* clearAction = new QAction(tr("&Clear selection"), this);
    clearAction->setShortcut(QKeySequence(Qt::Key_Escape));
    connect(clearAction, &QAction::triggered, this, &MainWindow::clearSelection);

    QMenu* selectMenu = menuBar()->addMenu(tr("&Select"));
    selectMenu->addAction(sameFillAction);
    selectMenu->addAction(sameStrokeAction);
    selectMenu->addSeparator();
    selectMenu->addAction(clearAction);

    QAction* replaceAction = new QAction(tr("&Replace color..."), this);
    replaceAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    connect(replaceAction, &QAction::triggered, this, &MainWindow::replaceReferenceColor);

    QAction* convertSpotsAction = new QAction(tr("Convert &all spot colors to CMYK"), this);
    connect(convertSpotsAction, &QAction::triggered, this, &MainWindow::convertAllSpotsToCmyk);

    QAction* saveAction = new QAction(tr("Save with replacements &as..."), this);
    saveAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A));
    connect(saveAction, &QAction::triggered, this, &MainWindow::saveWithReplacements);

    QMenu* editMenu = menuBar()->addMenu(tr("&Edit"));
    editMenu->addAction(replaceAction);
    editMenu->addAction(convertSpotsAction);
    QAction* outlineAction = new QAction(tr("Convert &text to outlines..."), this);
    connect(outlineAction, &QAction::triggered, this, &MainWindow::convertTextToOutlines);
    editMenu->addAction(outlineAction);
    editMenu->addSeparator();
    editMenu->addAction(saveAction);

    QMenu* viewMenu = menuBar()->addMenu(tr("&View"));
    viewMenu->addAction(fitAction);
    viewMenu->addAction(actualAction);

    QToolBar* bar = addToolBar(tr("Main"));
    bar->setMovable(false);
    bar->addAction(openAction);
    bar->addSeparator();
    bar->addAction(fitAction);
    bar->addAction(actualAction);
    bar->addSeparator();
    bar->addAction(sameFillAction);
    bar->addAction(sameStrokeAction);
    bar->addAction(clearAction);
    bar->addSeparator();

    bar->addWidget(new QLabel(tr(" Page "), this));
    pageSpin_ = new QSpinBox(this);
    pageSpin_->setRange(1, 1);
    pageSpin_->setEnabled(false);
    bar->addWidget(pageSpin_);
    pageCountLabel_ = new QLabel(tr(" / 0 "), this);
    bar->addWidget(pageCountLabel_);
    // Changing the page re-renders; valueChanged fires on every spin click, and
    // renderCurrentPage() coalesces requests made while a render is running.
    connect(pageSpin_, &QSpinBox::valueChanged, this, [this](int value) {
        if (pageCount_ <= 0 || value - 1 == pageIndex_) return;
        pageIndex_ = value - 1;
        pendingResetView_ = true;
        renderCurrentPage();
    });

    bar->addSeparator();
    bar->addWidget(new QLabel(tr(" Raster width "), this));
    resolutionCombo_ = new QComboBox(this);
    for (int px : {1600, 2400, 3200, 4096}) {
        resolutionCombo_->addItem(tr("%1 px").arg(px), px);
    }
    resolutionCombo_->setCurrentIndex(1);
    bar->addWidget(resolutionCombo_);
    connect(resolutionCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        pendingResetView_ = false;
        renderCurrentPage();
    });

    // --- channel dock --------------------------------------------------
    channels_ = new QTreeWidget(this);
    channels_->setColumnCount(3);
    channels_->setHeaderLabels({tr("Ink"), tr("Solo"), tr("Coverage")});
    channels_->setRootIsDecorated(false);
    channels_->setUniformRowHeights(true);
    channels_->header()->setStretchLastSection(false);
    channels_->header()->setSectionResizeMode(kColInk, QHeaderView::Stretch);
    channels_->header()->setSectionResizeMode(kColSolo, QHeaderView::ResizeToContents);
    channels_->header()->setSectionResizeMode(kColCoverage, QHeaderView::ResizeToContents);
    connect(channels_, &QTreeWidget::itemChanged, this, &MainWindow::onChannelItemChanged);

    QDockWidget* channelDock = new QDockWidget(tr("Separations"), this);
    channelDock->setWidget(channels_);
    channelDock->setMinimumWidth(260);
    addDockWidget(Qt::LeftDockWidgetArea, channelDock);

    // --- preflight dock (TAC) -------------------------------------------
    QWidget* tacPanel = new QWidget(this);
    QVBoxLayout* tacLayout = new QVBoxLayout(tacPanel);
    tacCheck_ = new QCheckBox(tr("Highlight total ink above limit"), tacPanel);
    tacSpin_ = new QDoubleSpinBox(tacPanel);
    tacSpin_->setRange(100.0, 400.0);
    tacSpin_->setSingleStep(5.0);
    tacSpin_->setDecimals(0);
    tacSpin_->setValue(300.0);
    tacSpin_->setSuffix(" %");
    QHBoxLayout* limitRow = new QHBoxLayout();
    limitRow->addWidget(new QLabel(tr("TAC limit"), tacPanel));
    limitRow->addWidget(tacSpin_);
    tacLayout->addWidget(tacCheck_);
    tacLayout->addLayout(limitRow);

    toleranceSpin_ = new QDoubleSpinBox(tacPanel);
    toleranceSpin_->setRange(0.0, 10.0);
    toleranceSpin_->setSingleStep(0.1);
    toleranceSpin_->setDecimals(1);
    toleranceSpin_->setValue(0.5);
    toleranceSpin_->setSuffix(" %");
    toleranceSpin_->setToolTip(tr("How close two colors must be for \"select same color\"."));
    QHBoxLayout* tolRow = new QHBoxLayout();
    tolRow->addWidget(new QLabel(tr("Color tolerance"), tacPanel));
    tolRow->addWidget(toleranceSpin_);
    tacLayout->addLayout(tolRow);

    lineSpin_ = new QDoubleSpinBox(tacPanel);
    lineSpin_->setRange(0.0, 5.0);
    lineSpin_->setSingleStep(0.05);
    lineSpin_->setDecimals(2);
    lineSpin_->setValue(0.25);
    lineSpin_->setSuffix(" pt");
    QHBoxLayout* lineRow = new QHBoxLayout();
    lineRow->addWidget(new QLabel(tr("Min line width"), tacPanel));
    lineRow->addWidget(lineSpin_);
    tacLayout->addLayout(lineRow);

    ppiSpin_ = new QSpinBox(tacPanel);
    ppiSpin_->setRange(10, 1200);
    ppiSpin_->setSingleStep(10);
    ppiSpin_->setValue(150);
    ppiSpin_->setSuffix(" ppi");
    QHBoxLayout* ppiRow = new QHBoxLayout();
    ppiRow->addWidget(new QLabel(tr("Min image resolution"), tacPanel));
    ppiRow->addWidget(ppiSpin_);
    tacLayout->addLayout(ppiRow);

    bleedSpin_ = new QDoubleSpinBox(tacPanel);
    bleedSpin_->setRange(0.0, 20.0);
    bleedSpin_->setSingleStep(0.5);
    bleedSpin_->setDecimals(1);
    bleedSpin_->setValue(3.0);
    bleedSpin_->setSuffix(" mm");
    bleedSpin_->setToolTip(tr("Minimum bleed beyond the TrimBox. 0 turns the bleed checks off."));
    QHBoxLayout* bleedRow = new QHBoxLayout();
    bleedRow->addWidget(new QLabel(tr("Min bleed"), tacPanel));
    bleedRow->addWidget(bleedSpin_);
    tacLayout->addLayout(bleedRow);
    connect(bleedSpin_, &QDoubleSpinBox::valueChanged, this, [this](double) { runPreflightChecks(); });

    rgbCheck_ = new QCheckBox(tr("Flag RGB colors and images"), tacPanel);
    rgbCheck_->setChecked(true);
    tacLayout->addWidget(rgbCheck_);

    summaryLabel_ = new QLabel(tr("Open a PDF to run the checks."), tacPanel);
    summaryLabel_->setWordWrap(true);
    tacLayout->addWidget(summaryLabel_);

    findingsTree_ = new QTreeWidget(tacPanel);
    findingsTree_->setHeaderHidden(true);
    findingsTree_->setRootIsDecorated(false);
    findingsTree_->setTextElideMode(Qt::ElideNone);
    findingsTree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    findingsTree_->header()->setStretchLastSection(false);
    findingsTree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    findingsTree_->setToolTip(tr("Double-click a finding to select the objects it refers to."));
    tacLayout->addWidget(findingsTree_, 1);

    QPushButton* copyButton = new QPushButton(tr("Copy report"), tacPanel);
    QPushButton* allPagesButton = new QPushButton(tr("Check all pages..."), tacPanel);
    tacLayout->addWidget(copyButton);
    tacLayout->addWidget(allPagesButton);
    connect(allPagesButton, &QPushButton::clicked, this, [this]() { startDocumentCheck(); });
    connect(&docWatcher_, &QFutureWatcher<std::vector<pdffix::PageReport>>::finished, this,
            [this]() { onDocumentCheckFinished(); });
    connect(copyButton, &QPushButton::clicked, this, [this]() { copyReport(); });
    connect(findingsTree_, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem* item, int) { onFindingActivated(item); });
    auto relint = [this]() { runPreflightChecks(); };
    connect(lineSpin_, &QDoubleSpinBox::valueChanged, this, relint);
    connect(ppiSpin_, &QSpinBox::valueChanged, this, relint);
    connect(rgbCheck_, &QCheckBox::toggled, this, relint);
    connect(tacSpin_, &QDoubleSpinBox::valueChanged, this, relint);

    QDockWidget* tacDock = new QDockWidget(tr("Preflight"), this);
    tacDock->setWidget(tacPanel);
    tacDock->setMinimumWidth(360);
    addDockWidget(Qt::LeftDockWidgetArea, tacDock);

    connect(tacCheck_, &QCheckBox::toggled, this, [this](bool) { recomposite(); });
    connect(tacSpin_, &QDoubleSpinBox::valueChanged, this, [this](double) {
        if (tacCheck_->isChecked()) recomposite();
    });

    // --- object dock (hover + selection details) ------------------------
    QWidget* objectPanel = new QWidget(this);
    QVBoxLayout* objectLayout = new QVBoxLayout(objectPanel);
    hoverInfo_ = new QLabel(objectPanel);
    hoverInfo_->setWordWrap(true);
    hoverInfo_->setTextFormat(Qt::PlainText);
    hoverInfo_->setMinimumHeight(48);
    hoverInfo_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    selectionInfo_ = new QPlainTextEdit(objectPanel);
    selectionInfo_->setReadOnly(true);
    objectLayout->addWidget(new QLabel(tr("Under cursor"), objectPanel));
    objectLayout->addWidget(hoverInfo_);
    objectLayout->addWidget(new QLabel(tr("Selection"), objectPanel));
    objectLayout->addWidget(selectionInfo_, 1);

    QDockWidget* objectDock = new QDockWidget(tr("Object"), this);
    objectDock->setWidget(objectPanel);
    objectDock->setMinimumWidth(320);
    addDockWidget(Qt::RightDockWidgetArea, objectDock);

    // --- colors-on-page dock ----------------------------------------------
    colorsTree_ = new QTreeWidget(this);
    colorsTree_->setColumnCount(3);
    colorsTree_->setHeaderLabels({tr("Color"), tr("Fill"), tr("Stroke")});
    colorsTree_->setRootIsDecorated(false);
    colorsTree_->setUniformRowHeights(true);
    colorsTree_->header()->setStretchLastSection(false);
    colorsTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    colorsTree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    colorsTree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    colorsTree_->setToolTip(tr("Double-click a color to select every object that uses it."));
    connect(colorsTree_, &QTreeWidget::itemActivated, this, &MainWindow::onColorActivated);
    colorsTree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(colorsTree_, &QWidget::customContextMenuRequested, this,
            &MainWindow::showColorsContextMenu);

    QDockWidget* colorsDock = new QDockWidget(tr("Colors on page"), this);
    colorsDock->setWidget(colorsTree_);
    colorsDock->setMinimumWidth(320);
    addDockWidget(Qt::RightDockWidgetArea, colorsDock);
    // --- pending replacements dock ------------------------------------------
    QWidget* rulesPanel = new QWidget(this);
    QVBoxLayout* rulesLayout = new QVBoxLayout(rulesPanel);
    rulesList_ = new QListWidget(rulesPanel);
    rulesList_->setWordWrap(true);
    rulesList_->setToolTip(tr("Rules are applied top to bottom; the first matching rule wins."));
    allPagesCheck_ = new QCheckBox(tr("Apply to all pages"), rulesPanel);
    allPagesCheck_->setChecked(true);
    QPushButton* removeRuleButton = new QPushButton(tr("Remove"), rulesPanel);
    QPushButton* clearRulesButton = new QPushButton(tr("Clear"), rulesPanel);
    QPushButton* saveButton = new QPushButton(tr("Save as..."), rulesPanel);
    saveButton->setToolTip(tr("Writes a new PDF. The original file is never modified."));
    QHBoxLayout* ruleButtons = new QHBoxLayout();
    ruleButtons->addWidget(removeRuleButton);
    ruleButtons->addWidget(clearRulesButton);
    ruleButtons->addStretch(1);
    ruleButtons->addWidget(saveButton);
    QLabel* rulesHint = new QLabel(
        tr("Replacements change every use of a color (fills and strokes), not single objects."),
        rulesPanel);
    rulesHint->setWordWrap(true);
    rulesLayout->addWidget(rulesList_, 1);
    rulesLayout->addWidget(allPagesCheck_);
    rulesLayout->addLayout(ruleButtons);
    rulesLayout->addWidget(rulesHint);
    connect(removeRuleButton, &QPushButton::clicked, this, &MainWindow::removeSelectedRule);
    connect(clearRulesButton, &QPushButton::clicked, this, &MainWindow::clearRules);
    connect(saveButton, &QPushButton::clicked, this, &MainWindow::saveWithReplacements);

    QDockWidget* rulesDock = new QDockWidget(tr("Replacements"), this);
    rulesDock->setWidget(rulesPanel);
    rulesDock->setMinimumWidth(320);
    addDockWidget(Qt::RightDockWidgetArea, rulesDock);
    tabifyDockWidget(colorsDock, rulesDock);
    colorsDock->raise();

    resizeDocks({objectDock, colorsDock}, {300, 300}, Qt::Vertical);
    resizeDocks({channelDock, objectDock}, {280, 340}, Qt::Horizontal);

    // --- status bar ----------------------------------------------------
    readout_ = new QLabel(this);
    readout_->setTextFormat(Qt::PlainText);
    statusBar()->addWidget(readout_, 1);
    infoLabel_ = new QLabel(this);
    statusBar()->addPermanentWidget(infoLabel_);
    zoomLabel_ = new QLabel(tr("100%"), this);
    zoomLabel_->setMinimumWidth(56);
    statusBar()->addPermanentWidget(zoomLabel_);
    setReadout(tr("No document"));

    connect(view_, &PageView::hoverPoint, this, &MainWindow::onHoverPoint);
    connect(view_, &PageView::clickedPoint, this, &MainWindow::onClickedPoint);
    connect(view_, &PageView::zoomChanged, this, [this](double s) {
        zoomPercent_ = s * 100.0;
        updateZoomLabel();
    });

    // Detail re-render: wait until zooming / panning has paused.
    detailTimer_.setSingleShot(true);
    detailTimer_.setInterval(300);
    connect(&detailTimer_, &QTimer::timeout, this, [this]() { startDetailRender(); });
    connect(view_, &PageView::viewChanged, this, [this]() { scheduleDetail(); });
    connect(&detailWatcher_, &QFutureWatcher<DetailResult>::finished, this, [this]() { onDetailFinished(); });
}

// ---------------------------------------------------------------------------
// Opening documents
// ---------------------------------------------------------------------------

void MainWindow::chooseFile() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Open PDF"), QString(),
                                                      tr("PDF files (*.pdf);;All files (*)"));
    if (!path.isEmpty()) openPath(path);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event) {
    const QList<QUrl> urls = event->mimeData()->urls();
    if (!urls.isEmpty() && urls.first().isLocalFile()) {
        openPath(urls.first().toLocalFile());
    }
}

void MainWindow::openPath(const QString& path) {
    if (busy_) {
        statusBar()->showMessage(tr("Wait for the current render to finish."), 3000);
        return;
    }

    std::string error;
    // MuPDF takes UTF-8 paths; on Windows its fz_open_document converts them to wide chars.
    if (!engine_.loadDocument(path.toUtf8().toStdString(), &error)) {
        QMessageBox::warning(this, tr("Cannot open PDF"), QString::fromStdString(error));
        return;
    }

    currentPath_ = path;
    detailTimer_.stop();
    clearDetail();
    docReports_.clear();
    if (docTree_) docTree_->clear();
    if (docDialog_) docDialog_->hide();
    pendingSelectPage_ = -1;
    pendingSelect_.clear();
    rules_.clear();
    refreshRuleList();
    pageCount_ = engine_.pageCount();
    pageIndex_ = 0;
    havePage_ = false;
    planeSignature_.clear();
    states_.clear();

    pageSpin_->blockSignals(true);
    pageSpin_->setRange(1, std::max(1, pageCount_));
    pageSpin_->setValue(1);
    pageSpin_->setEnabled(pageCount_ > 1);
    pageSpin_->blockSignals(false);
    pageCountLabel_->setText(tr(" / %1 ").arg(pageCount_));

    setWindowTitle(QStringLiteral("%1 - pdffix").arg(QFileInfo(path).fileName()));
    pendingResetView_ = true;
    renderCurrentPage();
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

void MainWindow::renderCurrentPage() {
    if (pageCount_ <= 0) return;
    if (busy_) {
        pendingRender_ = true;  // run again (with the latest page / width) when this one ends
        return;
    }

    busy_ = true;
    pendingRender_ = false;
    statusBar()->showMessage(tr("Rendering page %1...").arg(pageIndex_ + 1));
    setCursor(Qt::BusyCursor);

    const int pageIndex = pageIndex_;
    const int width = resolutionCombo_->currentData().toInt();
    pdffix::PdfSeparationEngine* engine = &engine_;

    watcher_.setFuture(QtConcurrent::run([engine, pageIndex, width]() {
        RenderResult result;
        result.pageIndex = pageIndex;
        result.ok = engine->extractPage(pageIndex, width, &result.page, &result.error);
        if (result.ok) {
            // Object pass for hover / selection; a failure here does not discard the render.
            result.objectsOk = engine->scanObjects(pageIndex, &result.objects, &result.objectsError);
            std::string ignored;
            result.geometryOk = engine->pageGeometry(pageIndex, &result.geometry, &ignored);
        }
        return result;
    }));
}

void MainWindow::onRenderFinished() {
    busy_ = false;
    unsetCursor();
    statusBar()->clearMessage();

    RenderResult result = watcher_.future().takeResult();

    if (pendingRender_) {
        // The user changed page or resolution while this render ran; this result is stale.
        renderCurrentPage();
        return;
    }

    if (!result.ok) {
        QMessageBox::warning(this, tr("Cannot render page"),
                             QString::fromStdString(result.error));
        return;
    }

    // Keep the selection when only the raster width changed (same page, same object order).
    const bool samePage = havePage_ && objects_.pageIndex == result.pageIndex && result.objectsOk;

    page_ = std::move(result.page);
    havePage_ = true;
    rebuildChannelTree();

    objects_ = result.objectsOk ? std::move(result.objects) : pdffix::PageObjects{};
    haveGeometry_ = result.geometryOk;
    geometry_ = result.geometryOk ? std::move(result.geometry) : pdffix::PageGeometry{};
    if (!samePage) {
        selected_.clear();
        primary_ = -1;
    } else {
        selected_.erase(std::remove_if(selected_.begin(), selected_.end(),
                                       [this](int id) {
                                           return id < 0 || id >= static_cast<int>(objects_.objects.size());
                                       }),
                        selected_.end());
        if (primary_ >= static_cast<int>(objects_.objects.size())) primary_ = -1;
    }
    if (pendingSelectPage_ == result.pageIndex) {
        selected_ = pendingSelect_;
        selected_.erase(std::remove_if(selected_.begin(), selected_.end(),
                                       [this](int id) {
                                           return id < 0 || id >= static_cast<int>(objects_.objects.size());
                                       }),
                        selected_.end());
        primary_ = selected_.empty() ? -1 : selected_.front();
    }
    pendingSelectPage_ = -1;
    pendingSelect_.clear();
    rebuildColorTable();
    runPreflightChecks();
    updateSelectionUi();
    view_->setHoverRect(QRectF());
    hoverInfo_->clear();
    if (!result.objectsOk) {
        statusBar()->showMessage(
            tr("Object scan failed (separations still work): %1")
                .arg(QString::fromStdString(result.objectsError)),
            8000);
    } else if (objects_.truncated) {
        statusBar()->showMessage(tr("Page has too many objects; the object list is incomplete."), 8000);
    }

    infoLabel_->setText(QStringLiteral("%1 x %2 pt   ")
                            .arg(page_.pageWidthPt, 0, 'f', 1)
                            .arg(page_.pageHeightPt, 0, 'f', 1));

    const bool reset = pendingResetView_;
    pendingResetView_ = false;
    // A new base raster invalidates the engine's cached region raster.
    detailActive_ = false;
    detailPageIndex_ = -1;
    detailPage_ = pdffix::PageSeparation{};
    view_->clearDetail();
    updateZoomLabel();
    recomposite(reset);
    scheduleDetail();
    setReadout(tr("Move the mouse over the page to read ink values."));
}

void MainWindow::rebuildChannelTree() {
    // Keep the user's visible/solo choices when the plate set is unchanged
    // (e.g. changing raster width or flipping between pages with identical inks).
    QStringList names;
    for (const pdffix::InkPlane& plane : page_.planes) {
        names << QString::fromStdString(plane.name);
    }
    const QString signature = names.join(QChar('\n'));
    if (signature != planeSignature_ || states_.size() != page_.planes.size()) {
        planeSignature_ = signature;
        states_.assign(page_.planes.size(), pdffix::PlateState{});
    }

    updatingTree_ = true;
    channels_->clear();
    for (size_t i = 0; i < page_.planes.size(); ++i) {
        const pdffix::InkPlane& plane = page_.planes[i];

        auto* item = new QTreeWidgetItem(channels_);
        item->setText(kColInk, QString::fromStdString(plane.name));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(kColInk, states_[i].visible ? Qt::Checked : Qt::Unchecked);
        item->setCheckState(kColSolo, states_[i].solo ? Qt::Checked : Qt::Unchecked);
        item->setText(kColCoverage, QStringLiteral("%1%").arg(plane.coveragePercent, 0, 'f', 1));
        item->setTextAlignment(kColCoverage, Qt::AlignRight | Qt::AlignVCenter);

        QPixmap swatch(14, 14);
        swatch.fill(swatchColor(plane.rgb));
        item->setIcon(kColInk, QIcon(swatch));
        item->setData(kColInk, Qt::UserRole, static_cast<int>(i));
    }
    updatingTree_ = false;
}

void MainWindow::readStatesFromTree() {
    for (int row = 0; row < channels_->topLevelItemCount(); ++row) {
        QTreeWidgetItem* item = channels_->topLevelItem(row);
        const size_t index = static_cast<size_t>(item->data(kColInk, Qt::UserRole).toInt());
        if (index >= states_.size()) continue;
        states_[index].visible = item->checkState(kColInk) == Qt::Checked;
        states_[index].solo = item->checkState(kColSolo) == Qt::Checked;
    }
}

void MainWindow::onChannelItemChanged(QTreeWidgetItem*, int column) {
    if (updatingTree_) return;
    if (column != kColInk && column != kColSolo) return;
    readStatesFromTree();
    recomposite();
}

void MainWindow::recomposite(bool resetView) {
    if (!havePage_ || busy_) return;

    const std::vector<pdffix::PlateStyle> styles = pdffix::makePlateStyles(page_, states_);

    pdffix::CompositeOptions options;
    options.tacThresholdPercent = static_cast<float>(tacSpin_->value());
    options.highlightStrength = tacCheck_->isChecked() ? 0.85f : 0.f;

    QImage image(page_.widthPx, page_.heightPx, QImage::Format_RGBA8888);
    if (image.isNull()) {
        QMessageBox::warning(this, tr("Out of memory"), tr("Cannot allocate the preview image."));
        return;
    }
    if (!pdffix::compositeRgba(page_, styles, options, image.bits(),
                               static_cast<size_t>(image.bytesPerLine()))) {
        statusBar()->showMessage(tr("Compositing failed."), 5000);
        return;
    }
    view_->setImage(image, resetView);

    if (detailActive_ && detailPageIndex_ == objects_.pageIndex && detailPage_.planes.size() == states_.size() &&
        detailPage_.widthPx > 0 && detailPage_.heightPx > 0) {
        const std::vector<pdffix::PlateStyle> detailStyles = pdffix::makePlateStyles(detailPage_, states_);
        QImage detail(detailPage_.widthPx, detailPage_.heightPx, QImage::Format_RGBA8888);
        if (!detail.isNull() &&
            pdffix::compositeRgba(detailPage_, detailStyles, options, detail.bits(),
                                  static_cast<size_t>(detail.bytesPerLine()))) {
            const double k = basePxPerPt();
            view_->setDetail(detail, QRectF(detailRegionPt_.x() * k, detailRegionPt_.y() * k,
                                            detailRegionPt_.width() * k, detailRegionPt_.height() * k));
        }
    } else {
        view_->clearDetail();
    }
}

double MainWindow::basePxPerPt() const {
    return page_.pageWidthPt > 0.f ? static_cast<double>(page_.widthPx) / page_.pageWidthPt : 1.0;
}

void MainWindow::updateZoomLabel() {
    QString text = QString::number(std::lround(zoomPercent_)) + "%";
    if (detailActive_ && detailRegionPt_.width() > 0.0 && detailPage_.widthPx > 0) {
        const double ppi = detailPage_.widthPx / detailRegionPt_.width() * 72.0;
        text += tr("  detail %1 ppi").arg(std::lround(ppi));
    }
    zoomLabel_->setText(text);
}

void MainWindow::clearDetail() {
    detailActive_ = false;
    detailPageIndex_ = -1;
    detailPage_ = pdffix::PageSeparation{};
    view_->clearDetail();
    updateZoomLabel();
}

void MainWindow::scheduleDetail() {
    if (!havePage_) return;
    detailTimer_.start();
}

void MainWindow::startDetailRender() {
    if (!havePage_ || pageCount_ <= 0 || page_.pageWidthPt <= 0.f) return;
    if (busy_) {  // a render or another operation holds the engine; try again shortly
        detailTimer_.start();
        return;
    }

    const QRectF visible = view_->visibleImageRect();
    if (visible.isEmpty()) return;
    const double k = basePxPerPt();
    const double need = view_->zoom() * k * view_->devicePixelRatioF();  // screen pixels per point
    if (need < k * 1.25) {  // the base raster is already about as sharp as the screen
        if (detailActive_) {
            clearDetail();
            recomposite();
        }
        return;
    }

    // Visible region in points, padded so small pans stay inside the detail.
    QRectF region(visible.x() / k, visible.y() / k, visible.width() / k, visible.height() / k);
    const double padX = region.width() * 0.25, padY = region.height() * 0.25;
    region.adjust(-padX, -padY, padX, padY);
    region = region.intersected(QRectF(0, 0, page_.pageWidthPt, page_.pageHeightPt));
    if (region.width() < 0.5 || region.height() < 0.5) return;

    // Keep the raster within a sane size (about 3600 px per side).
    constexpr double kMaxSide = 3600.0;
    const double scale = std::min({need, kMaxSide / region.width(), kMaxSide / region.height()});
    if (scale < k * 1.25) return;

    // Already have a detail raster that covers the view at a similar resolution?
    if (detailActive_ && detailPageIndex_ == pageIndex_) {
        const QRectF needed(visible.x() / k, visible.y() / k, visible.width() / k, visible.height() / k);
        const double haveScale = detailPage_.widthPx / detailRegionPt_.width();
        if (detailRegionPt_.contains(needed) && haveScale >= scale * 0.8) return;
    }

    busy_ = true;
    detailBusy_ = true;
    setCursor(Qt::BusyCursor);
    statusBar()->showMessage(tr("Rendering detail..."));

    const int pageIndex = pageIndex_;
    pdffix::PdfSeparationEngine* engine = &engine_;
    const float x0 = static_cast<float>(region.left()), y0 = static_cast<float>(region.top());
    const float x1 = static_cast<float>(region.right()), y1 = static_cast<float>(region.bottom());
    const float sc = static_cast<float>(scale);

    detailWatcher_.setFuture(QtConcurrent::run([engine, pageIndex, x0, y0, x1, y1, sc]() {
        DetailResult result;
        result.pageIndex = pageIndex;
        result.regionPt = QRectF(QPointF(x0, y0), QPointF(x1, y1));
        result.ok = engine->extractRegion(pageIndex, x0, y0, x1, y1, sc, &result.page, &result.error);
        return result;
    }));
}

void MainWindow::onDetailFinished() {
    busy_ = false;
    detailBusy_ = false;
    unsetCursor();
    statusBar()->clearMessage();
    DetailResult result = detailWatcher_.future().takeResult();

    if (pendingRender_) {  // the user changed page or width meanwhile
        renderCurrentPage();
        return;
    }
    if (!result.ok) {  // no automatic retry: it would fail again the same way
        statusBar()->showMessage(tr("Detail render failed: %1").arg(QString::fromStdString(result.error)), 6000);
        return;
    }
    if (result.pageIndex != pageIndex_) {
        scheduleDetail();
        return;
    }

    detailPage_ = std::move(result.page);
    detailRegionPt_ = result.regionPt;
    detailPageIndex_ = result.pageIndex;
    detailActive_ = true;
    updateZoomLabel();
    recomposite();
    // The view may have moved while rendering; the check at the next timeout is cheap if it still fits.
    scheduleDetail();
}

// ---------------------------------------------------------------------------
// Hover read-out
// ---------------------------------------------------------------------------

void MainWindow::setReadout(const QString& text) {
    readout_->setText(text);
}

void MainWindow::onHoverPoint(const QPointF& pos) {
    // A render holds the engine lock for its whole duration; never wait on it from the UI.
    if (!havePage_ || busy_) return;
    updateHoverObject(pos);
    if (pos.x() < 0 || pos.y() < 0 || page_.widthPx <= 0) {
        setReadout(tr("Move the mouse over the page to read ink values."));
        return;
    }

    // Position in page points from the top-left; the sharp detail raster is used when it covers the cursor.
    const double ptPerPx = page_.pageWidthPt / page_.widthPx;
    const double xPt = pos.x() * ptPerPx;
    const double yPt = pos.y() * ptPerPx;

    pdffix::InkSample sample;
    bool sampled = false;
    if (detailActive_ && detailPageIndex_ == pageIndex_ && detailRegionPt_.contains(QPointF(xPt, yPt)) &&
        detailRegionPt_.width() > 0.0 && detailRegionPt_.height() > 0.0) {
        const int rx = static_cast<int>(std::floor((xPt - detailRegionPt_.x()) * detailPage_.widthPx / detailRegionPt_.width()));
        const int ry = static_cast<int>(std::floor((yPt - detailRegionPt_.y()) * detailPage_.heightPx / detailRegionPt_.height()));
        sampled = engine_.sampleInk(pageIndex_, rx, ry, true, &sample);
    }
    if (!sampled) {
        sampled = engine_.sampleInk(pageIndex_, static_cast<int>(std::floor(pos.x())),
                                    static_cast<int>(std::floor(pos.y())), false, &sample);
    }
    if (!sampled) return;

    const double xmm = xPt * 25.4 / 72.0;
    const double ymm = yPt * 25.4 / 72.0;

    QStringList process;
    QStringList spots;
    const int count = std::min<int>(sample.channelCount, static_cast<int>(page_.planes.size()));
    for (int i = 0; i < count; ++i) {
        const pdffix::InkPlane& plane = page_.planes[static_cast<size_t>(i)];
        const QString value = QString::number(sample.values[i], 'f', 0);
        if (plane.kind == pdffix::kInkSpot) {
            if (sample.values[i] >= 0.5f) {
                spots << QStringLiteral("%1 %2%").arg(QString::fromStdString(plane.name), value);
            }
        } else {
            const char letters[4] = {'C', 'M', 'Y', 'K'};
            process << QStringLiteral("%1 %2%").arg(QChar(letters[i < 4 ? i : 3]), value);
        }
    }

    QString text = QStringLiteral("x %1 mm  y %2 mm    %3    TAC %4%")
                       .arg(xmm, 0, 'f', 1)
                       .arg(ymm, 0, 'f', 1)
                       .arg(process.join(QStringLiteral("  ")))
                       .arg(sample.tac, 0, 'f', 0);
    if (!spots.isEmpty()) {
        text += QStringLiteral("    |    ") + spots.join(QStringLiteral("   "));
    }
    setReadout(text);
}

// ---------------------------------------------------------------------------
// Objects: hover, selection, colors table
// ---------------------------------------------------------------------------

namespace {
double ptToMm(double pt) { return pt * 25.4 / 72.0; }
}  // namespace

float MainWindow::toleranceFraction() const {
    return static_cast<float>(toleranceSpin_->value() / 100.0);
}

QRectF MainWindow::objectImageRect(const pdffix::PageObject& o) const {
    if (page_.pageWidthPt <= 0.f || page_.pageHeightPt <= 0.f) return QRectF();
    const double sx = static_cast<double>(page_.widthPx) / page_.pageWidthPt;
    const double sy = static_cast<double>(page_.heightPx) / page_.pageHeightPt;
    return QRectF(o.x0 * sx, o.y0 * sy, (o.x1 - o.x0) * sx, (o.y1 - o.y0) * sy);
}

void MainWindow::updateHoverObject(const QPointF& pos) {
    if (pos.x() < 0 || pos.y() < 0 || objects_.objects.empty() || page_.widthPx <= 0) {
        view_->setHoverRect(QRectF());
        hoverInfo_->clear();
        return;
    }
    const double ptPerPx = page_.pageWidthPt / page_.widthPx;
    const float xPt = static_cast<float>(pos.x() * ptPerPx);
    const float yPt = static_cast<float>(pos.y() * ptPerPx);
    // About 3 screen pixels of slack so thin lines and hairlines are easy to hit.
    const double zoom = std::max(0.01, view_->zoom());
    const float tolPt = static_cast<float>(3.0 / zoom * ptPerPx);

    const int hit = pdffix::hitTest(objects_, xPt, yPt, tolPt);
    if (hit < 0) {
        view_->setHoverRect(QRectF());
        hoverInfo_->setText(tr("(no object)"));
        return;
    }
    const pdffix::PageObject& o = objects_.objects[static_cast<size_t>(hit)];
    view_->setHoverRect(objectImageRect(o));
    hoverInfo_->setText(QString::fromStdString(pdffix::describeObject(o)));
}

void MainWindow::onClickedPoint(const QPointF& pos, Qt::KeyboardModifiers modifiers) {
    if (!havePage_ || busy_) return;
    const bool additive = modifiers.testFlag(Qt::ControlModifier);

    int hit = -1;
    if (pos.x() >= 0 && pos.y() >= 0 && !objects_.objects.empty() && page_.widthPx > 0) {
        const double ptPerPx = page_.pageWidthPt / page_.widthPx;
        const double zoom = std::max(0.01, view_->zoom());
        hit = pdffix::hitTest(objects_, static_cast<float>(pos.x() * ptPerPx),
                              static_cast<float>(pos.y() * ptPerPx),
                              static_cast<float>(3.0 / zoom * ptPerPx));
    }

    if (hit < 0) {
        if (!additive) clearSelection();
        return;
    }

    if (additive) {
        auto it = std::find(selected_.begin(), selected_.end(), hit);
        if (it == selected_.end()) {
            selected_.push_back(hit);
            primary_ = hit;
        } else {
            selected_.erase(it);
            if (primary_ == hit) primary_ = selected_.empty() ? -1 : selected_.back();
        }
    } else {
        selected_.assign(1, hit);
        primary_ = hit;
    }
    updateSelectionUi();
}

void MainWindow::selectSame(pdffix::ColorRole role) {
    if (primary_ < 0 || primary_ >= static_cast<int>(objects_.objects.size())) {
        statusBar()->showMessage(tr("Click an object first."), 3000);
        return;
    }
    const pdffix::PageObject& ref = objects_.objects[static_cast<size_t>(primary_)];
    const pdffix::ObjColor& wanted = role == pdffix::ColorRole::Fill ? ref.fill : ref.stroke;
    if (!wanted.present) {
        statusBar()->showMessage(role == pdffix::ColorRole::Fill
                                     ? tr("The selected object has no fill color.")
                                     : tr("The selected object has no stroke color."),
                                 4000);
        return;
    }
    selected_ = pdffix::selectSameColor(objects_, ref, role, toleranceFraction());
    statusBar()->showMessage(tr("%1 objects with the same %2 color.")
                                 .arg(selected_.size())
                                 .arg(role == pdffix::ColorRole::Fill ? tr("fill") : tr("stroke")),
                             4000);
    updateSelectionUi();
}

void MainWindow::clearSelection() {
    selected_.clear();
    primary_ = -1;
    updateSelectionUi();
}

void MainWindow::onColorActivated(QTreeWidgetItem* item, int) {
    if (!item) return;
    const size_t index = static_cast<size_t>(item->data(0, Qt::UserRole).toInt());
    if (index >= colorTable_.size()) return;
    const pdffix::ColorUsage& usage = colorTable_[index];

    selected_ = usage.fillIds;
    selected_.insert(selected_.end(), usage.strokeIds.begin(), usage.strokeIds.end());
    std::sort(selected_.begin(), selected_.end());
    selected_.erase(std::unique(selected_.begin(), selected_.end()), selected_.end());
    primary_ = selected_.empty() ? -1 : selected_.front();
    statusBar()->showMessage(tr("%1 objects use this color.").arg(selected_.size()), 4000);
    updateSelectionUi();
}

pdffix::PreflightLimits MainWindow::currentLimits() const {
    pdffix::PreflightLimits limits;
    limits.maxTacPercent = static_cast<float>(tacSpin_->value());
    limits.minLineWidthPt = static_cast<float>(lineSpin_->value());
    limits.minImagePpi = static_cast<float>(ppiSpin_->value());
    limits.flagRgb = rgbCheck_->isChecked();
    limits.minBleedPt = static_cast<float>(bleedSpin_->value() * 72.0 / 25.4);
    return limits;
}

void MainWindow::runPreflightChecks() {
    findingsTree_->clear();
    findings_.clear();
    if (!havePage_ || objects_.objects.empty()) {
        summaryLabel_->setText(havePage_ ? tr("No objects were found on this page.")
                                         : tr("Open a PDF to run the checks."));
        return;
    }
    findings_ = pdffix::runPreflight(objects_, currentLimits(), haveGeometry_ ? &geometry_ : nullptr);
    int errors = 0, warnings = 0, infos = 0;
    for (size_t i = 0; i < findings_.size(); ++i) {
        const pdffix::PreflightFinding& f = findings_[i];
        QString prefix;
        QColor color;
        switch (f.severity) {
            case pdffix::Severity::Error: ++errors; prefix = tr("Error"); color = QColor(0xC6, 0x28, 0x28); break;
            case pdffix::Severity::Warning: ++warnings; prefix = tr("Warning"); color = QColor(0xB2, 0x6A, 0x00); break;
            default: ++infos; prefix = tr("Info"); color = QColor(0x1E, 0x6F, 0xB8); break;
        }
        auto* item = new QTreeWidgetItem(findingsTree_);
        item->setText(0, prefix + QStringLiteral(": ") + QString::fromStdString(f.message));
        item->setForeground(0, color);
        item->setData(0, Qt::UserRole, static_cast<int>(i));
        item->setToolTip(0, f.objectIds.empty() ? tr("Page-level note")
                                                : tr("%1 object(s). Double-click to select.").arg(f.objectIds.size()));
    }
    summaryLabel_->setText(tr("Page %1: %2 error(s), %3 warning(s), %4 note(s).")
                               .arg(objects_.pageIndex + 1).arg(errors).arg(warnings).arg(infos));
}

void MainWindow::onFindingActivated(QTreeWidgetItem* item) {
    if (!item) return;
    const size_t index = static_cast<size_t>(item->data(0, Qt::UserRole).toInt());
    if (index >= findings_.size()) return;
    const pdffix::PreflightFinding& f = findings_[index];
    if (f.objectIds.empty()) return;
    selected_ = f.objectIds;
    primary_ = selected_.front();
    statusBar()->showMessage(tr("%1 object(s) selected.").arg(selected_.size()), 4000);
    updateSelectionUi();
}

void MainWindow::startDocumentCheck() {
    if (pageCount_ <= 0) {
        statusBar()->showMessage(tr("Open a PDF first."), 3000);
        return;
    }
    if (busy_ || docBusy_ || replaceBusy_) {
        statusBar()->showMessage(tr("Wait for the current operation to finish."), 3000);
        return;
    }
    docBusy_ = true;
    busy_ = true;  // keeps page changes and renders from touching the engine meanwhile
    docCancel_ = false;

    auto* progress = new QProgressDialog(tr("Checking pages..."), tr("Cancel"), 0, pageCount_, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    progress->setValue(0);
    connect(progress, &QProgressDialog::canceled, this, [this]() { docCancel_ = true; });
    connect(&docWatcher_, &QFutureWatcher<std::vector<pdffix::PageReport>>::finished, progress,
            &QObject::deleteLater);

    pdffix::PdfSeparationEngine* engine = &engine_;
    const pdffix::PreflightLimits limits = currentLimits();
    std::atomic<bool>* cancel = &docCancel_;
    QPointer<QProgressDialog> guard(progress);

    docWatcher_.setFuture(QtConcurrent::run([engine, limits, cancel, guard]() {
        return pdffix::preflightDocument(*engine, limits, cancel, [guard](int done, int) {
            if (!guard) return;
            QProgressDialog* dlg = guard.data();
            QMetaObject::invokeMethod(dlg, [dlg, done]() { dlg->setValue(done); }, Qt::QueuedConnection);
        });
    }));
}

void MainWindow::onDocumentCheckFinished() {
    docBusy_ = false;
    busy_ = false;
    docReports_ = docWatcher_.future().takeResult();
    if (pendingRender_) renderCurrentPage();
    if (docReports_.empty()) {
        statusBar()->showMessage(tr("The check was cancelled."), 4000);
        return;
    }
    showDocumentReport();
}

void MainWindow::showDocumentReport() {
    if (!docDialog_) {
        docDialog_ = new QDialog(this);
        docDialog_->setWindowTitle(tr("Preflight - all pages"));
        docDialog_->resize(620, 520);
        auto* layout = new QVBoxLayout(docDialog_);
        docSummary_ = new QLabel(docDialog_);
        docSummary_->setWordWrap(true);
        docTree_ = new QTreeWidget(docDialog_);
        docTree_->setHeaderHidden(true);
        docTree_->setToolTip(tr("Double-click a finding to go to its page and select the objects."));
        auto* copy = new QPushButton(tr("Copy report"), docDialog_);
        layout->addWidget(docSummary_);
        layout->addWidget(docTree_, 1);
        layout->addWidget(copy);
        connect(copy, &QPushButton::clicked, this, [this]() { copyDocumentReport(); });
        connect(docTree_, &QTreeWidget::itemActivated, this,
                [this](QTreeWidgetItem* item, int) { onDocFindingActivated(item); });
    }

    docTree_->clear();
    int errors = 0, warnings = 0, clean = 0, failed = 0;
    for (size_t pi = 0; pi < docReports_.size(); ++pi) {
        const pdffix::PageReport& page = docReports_[pi];
        if (!page.scanned) {
            ++failed;
            auto* node = new QTreeWidgetItem(docTree_);
            node->setText(0, tr("Page %1: could not be checked (%2)")
                                 .arg(page.pageIndex + 1).arg(QString::fromStdString(page.error)));
            continue;
        }
        if (page.findings.empty()) {
            ++clean;
            continue;
        }
        int pe = 0, pw = 0;
        for (const pdffix::PreflightFinding& f : page.findings) {
            if (f.severity == pdffix::Severity::Error) ++pe;
            if (f.severity == pdffix::Severity::Warning) ++pw;
        }
        errors += pe;
        warnings += pw;
        auto* node = new QTreeWidgetItem(docTree_);
        node->setText(0, tr("Page %1  (%2 error(s), %3 warning(s))").arg(page.pageIndex + 1).arg(pe).arg(pw));
        QFont bold = node->font(0);
        bold.setBold(true);
        node->setFont(0, bold);
        node->setData(0, Qt::UserRole, static_cast<int>(pi));
        node->setData(0, Qt::UserRole + 1, -1);
        for (size_t fi = 0; fi < page.findings.size(); ++fi) {
            const pdffix::PreflightFinding& f = page.findings[fi];
            QColor color(0x1E, 0x6F, 0xB8);
            QString prefix = tr("Info");
            if (f.severity == pdffix::Severity::Error) { color = QColor(0xC6, 0x28, 0x28); prefix = tr("Error"); }
            else if (f.severity == pdffix::Severity::Warning) { color = QColor(0xB2, 0x6A, 0x00); prefix = tr("Warning"); }
            auto* child = new QTreeWidgetItem(node);
            child->setText(0, prefix + QStringLiteral(": ") + QString::fromStdString(f.message));
            child->setForeground(0, color);
            child->setData(0, Qt::UserRole, static_cast<int>(pi));
            child->setData(0, Qt::UserRole + 1, static_cast<int>(fi));
        }
        node->setExpanded(pe + pw > 0);
    }
    QString summary = tr("%1 page(s) checked: %2 error(s), %3 warning(s); %4 page(s) without findings.")
                          .arg(docReports_.size()).arg(errors).arg(warnings).arg(clean);
    if (failed > 0) summary += tr(" %1 page(s) could not be checked.").arg(failed);
    if (static_cast<int>(docReports_.size()) < pageCount_) summary += tr(" (Stopped early.)");
    docSummary_->setText(summary);
    statusBar()->showMessage(summary, 8000);
    docDialog_->show();
    docDialog_->raise();
}

void MainWindow::onDocFindingActivated(QTreeWidgetItem* item) {
    if (!item) return;
    const size_t pi = static_cast<size_t>(item->data(0, Qt::UserRole).toInt());
    const int fi = item->data(0, Qt::UserRole + 1).toInt();
    if (item->data(0, Qt::UserRole + 1).isNull() || pi >= docReports_.size()) return;
    const pdffix::PageReport& page = docReports_[pi];
    std::vector<int> ids;
    if (fi >= 0 && static_cast<size_t>(fi) < page.findings.size()) ids = page.findings[static_cast<size_t>(fi)].objectIds;

    if (busy_) {
        statusBar()->showMessage(tr("Wait for the current render to finish."), 3000);
        return;
    }
    if (havePage_ && objects_.pageIndex == page.pageIndex) {
        if (!ids.empty()) {
            selected_ = ids;
            primary_ = selected_.front();
            updateSelectionUi();
        }
        return;
    }
    pendingSelectPage_ = page.pageIndex;
    pendingSelect_ = ids;
    pageSpin_->setValue(page.pageIndex + 1);  // renders the page; the selection is applied then
}

void MainWindow::copyDocumentReport() {
    QString text = tr("Preflight report - %1\n").arg(QFileInfo(currentPath_).fileName());
    text += QString::fromStdString(pdffix::formatDocumentReport(docReports_));
    QGuiApplication::clipboard()->setText(text);
    statusBar()->showMessage(tr("Report copied to the clipboard."), 3000);
}

void MainWindow::copyReport() {
    QString text = tr("Preflight report - %1, page %2\n").arg(QFileInfo(currentPath_).fileName()).arg(pageIndex_ + 1);
    text += QString::fromStdString(pdffix::formatReport(findings_));
    QGuiApplication::clipboard()->setText(text);
    statusBar()->showMessage(tr("Report copied to the clipboard."), 3000);
}

void MainWindow::rebuildColorTable() {
    colorTable_ = pdffix::buildColorTable(objects_);
    colorsTree_->clear();
    for (size_t i = 0; i < colorTable_.size(); ++i) {
        const pdffix::ColorUsage& usage = colorTable_[i];
        auto* item = new QTreeWidgetItem(colorsTree_);
        item->setText(0, QString::fromStdString(pdffix::describeColor(usage.color)));
        item->setText(1, QString::number(usage.fillIds.size()));
        item->setText(2, QString::number(usage.strokeIds.size()));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setData(0, Qt::UserRole, static_cast<int>(i));

        QColor swatch(0x88, 0x88, 0x88);
        if (usage.color.hasRgb) {
            swatch = QColor::fromRgbF(usage.color.rgb.r, usage.color.rgb.g, usage.color.rgb.b);
        }
        QPixmap pix(14, 14);
        pix.fill(swatch);
        item->setIcon(0, QIcon(pix));
    }
}

void MainWindow::updateSelectionUi() {
    QList<QRectF> rects;
    rects.reserve(static_cast<qsizetype>(selected_.size()));
    for (int id : selected_) {
        if (id < 0 || id >= static_cast<int>(objects_.objects.size())) continue;
        rects.append(objectImageRect(objects_.objects[static_cast<size_t>(id)]));
    }
    view_->setSelectionRects(rects);

    if (selected_.empty()) {
        selectionInfo_->setPlainText(
            tr("Click an object to inspect it.\nCtrl+click adds or removes objects.\n"
               "Select > Same fill / stroke color selects matching objects.\n"
               "Double-click a color in \"Colors on page\" to select everything using it."));
        return;
    }

    QStringList lines;
    lines << tr("%1 object(s) selected").arg(selected_.size());

    // Bounding box of the whole selection.
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (int id : selected_) {
        if (id < 0 || id >= static_cast<int>(objects_.objects.size())) continue;
        const pdffix::PageObject& o = objects_.objects[static_cast<size_t>(id)];
        x0 = std::min(x0, o.x0);
        y0 = std::min(y0, o.y0);
        x1 = std::max(x1, o.x1);
        y1 = std::max(y1, o.y1);
    }
    if (x1 >= x0) {
        lines << tr("Bounds: x %1 mm, y %2 mm, %3 x %4 mm")
                     .arg(ptToMm(x0), 0, 'f', 1)
                     .arg(ptToMm(y0), 0, 'f', 1)
                     .arg(ptToMm(x1 - x0), 0, 'f', 1)
                     .arg(ptToMm(y1 - y0), 0, 'f', 1);
    }

    if (primary_ >= 0 && primary_ < static_cast<int>(objects_.objects.size())) {
        const pdffix::PageObject& o = objects_.objects[static_cast<size_t>(primary_)];
        lines << QString() << tr("Reference object:")
              << QString::fromStdString(pdffix::describeObject(o));
        if (o.alpha < 0.999f) lines << tr("Opacity: %1 %").arg(o.alpha * 100.0, 0, 'f', 0);
    }
    selectionInfo_->setPlainText(lines.join(QChar('\n')));
}

// ---------------------------------------------------------------------------
// Color replace
// ---------------------------------------------------------------------------

namespace {
bool isSpotColor(const pdffix::ObjColor& c) {
    return c.kind == pdffix::ColorSpaceKind::Separation || c.kind == pdffix::ColorSpaceKind::DeviceN;
}
}  // namespace

void MainWindow::refreshRuleList() {
    rulesList_->clear();
    for (const pdffix::ReplaceRule& rule : rules_) {
        rulesList_->addItem(QString::fromStdString(pdffix::describeRule(rule)));
    }
}

void MainWindow::addRule(const pdffix::ReplaceRule& rule) {
    rules_.push_back(rule);
    refreshRuleList();
    statusBar()->showMessage(
        tr("Rule added (%1 pending). Edit > Save with replacements as... writes a new PDF.")
            .arg(rules_.size()),
        6000);
}

bool MainWindow::askCmykTarget(const pdffix::ObjColor& source, float cmykOut[4]) {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Replace color"));
    auto* form = new QFormLayout(&dialog);

    auto* from = new QLabel(QString::fromStdString(pdffix::describeColor(source)), &dialog);
    from->setWordWrap(true);
    form->addRow(tr("Replace:"), from);

    const char* names[4] = {"Cyan", "Magenta", "Yellow", "Black"};
    std::array<QDoubleSpinBox*, 4> spins{};
    for (int i = 0; i < 4; ++i) {
        spins[i] = new QDoubleSpinBox(&dialog);
        spins[i]->setRange(0.0, 100.0);
        spins[i]->setDecimals(1);
        spins[i]->setSingleStep(1.0);
        spins[i]->setSuffix(" %");
        spins[i]->setValue(source.hasCmyk ? source.cmyk[i] * 100.0 : 0.0);
        form->addRow(tr("With %1:").arg(QString::fromLatin1(names[i])), spins[i]);
    }

    // Rough on-screen preview only (naive CMYK -> RGB), not a proof.
    auto* swatch = new QLabel(&dialog);
    swatch->setFixedHeight(24);
    swatch->setAutoFillBackground(true);
    auto updateSwatch = [spins, swatch]() {
        const double c = spins[0]->value() / 100.0;
        const double m = spins[1]->value() / 100.0;
        const double y = spins[2]->value() / 100.0;
        const double k = spins[3]->value() / 100.0;
        QPalette pal = swatch->palette();
        pal.setColor(QPalette::Window, QColor::fromRgbF((1 - c) * (1 - k), (1 - m) * (1 - k),
                                                        (1 - y) * (1 - k)));
        swatch->setPalette(pal);
    };
    for (QDoubleSpinBox* spin : spins) {
        connect(spin, &QDoubleSpinBox::valueChanged, &dialog, [updateSwatch](double) { updateSwatch(); });
    }
    updateSwatch();
    form->addRow(tr("Preview:"), swatch);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);

    if (dialog.exec() != QDialog::Accepted) return false;
    for (int i = 0; i < 4; ++i) cmykOut[i] = static_cast<float>(spins[i]->value() / 100.0);
    return true;
}

void MainWindow::addReplaceRuleFor(const pdffix::ObjColor& source) {
    if (!source.present) return;
    float cmyk[4] = {0.f, 0.f, 0.f, 0.f};
    if (!askCmykTarget(source, cmyk)) return;

    pdffix::ReplaceRule rule;
    rule.mode = pdffix::ReplaceRule::Mode::SetCmyk;
    rule.source = source;
    rule.tolerance = toleranceFraction();
    for (int i = 0; i < 4; ++i) rule.cmyk[i] = cmyk[i];
    addRule(rule);
}

void MainWindow::addConvertRuleFor(const pdffix::ObjColor& source) {
    if (!source.present || !isSpotColor(source)) return;
    pdffix::ReplaceRule rule;
    rule.mode = pdffix::ReplaceRule::Mode::ConvertToCmyk;
    rule.source = source;
    rule.anyTint = true;  // every tint of this spot
    addRule(rule);
}

void MainWindow::replaceReferenceColor() {
    if (primary_ < 0 || primary_ >= static_cast<int>(objects_.objects.size())) {
        statusBar()->showMessage(tr("Click an object first, then choose Edit > Replace color."), 4000);
        return;
    }
    const pdffix::PageObject& o = objects_.objects[static_cast<size_t>(primary_)];
    const pdffix::ObjColor& source = o.fill.present ? o.fill : o.stroke;
    if (!source.present) {
        statusBar()->showMessage(tr("The selected object has no color to replace."), 4000);
        return;
    }
    addReplaceRuleFor(source);
}

void MainWindow::convertAllSpotsToCmyk() {
    pdffix::ReplaceRule rule;
    rule.mode = pdffix::ReplaceRule::Mode::ConvertToCmyk;
    rule.anySpot = true;
    addRule(rule);
}

void MainWindow::showColorsContextMenu(const QPoint& pos) {
    QTreeWidgetItem* item = colorsTree_->itemAt(pos);
    if (!item) return;
    const size_t index = static_cast<size_t>(item->data(0, Qt::UserRole).toInt());
    if (index >= colorTable_.size()) return;
    const pdffix::ObjColor color = colorTable_[index].color;

    QMenu menu(this);
    QAction* replace = menu.addAction(tr("Replace with CMYK..."));
    QAction* convert = nullptr;
    if (isSpotColor(color)) {
        convert = menu.addAction(tr("Convert this spot to CMYK (its alternate)"));
    }
    QAction* convertAll = menu.addAction(tr("Convert all spot colors to CMYK"));

    QAction* chosen = menu.exec(colorsTree_->viewport()->mapToGlobal(pos));
    if (!chosen) return;
    if (chosen == replace) {
        addReplaceRuleFor(color);
    } else if (convert && chosen == convert) {
        addConvertRuleFor(color);
    } else if (chosen == convertAll) {
        convertAllSpotsToCmyk();
    }
}

void MainWindow::removeSelectedRule() {
    const int row = rulesList_->currentRow();
    if (row < 0 || row >= static_cast<int>(rules_.size())) return;
    rules_.erase(rules_.begin() + row);
    refreshRuleList();
}

void MainWindow::clearRules() {
    rules_.clear();
    refreshRuleList();
}

void MainWindow::saveWithReplacements() {
    if (replaceBusy_ || busy_) {
        statusBar()->showMessage(tr("Please wait for the current operation to finish."), 3000);
        return;
    }
    if (currentPath_.isEmpty()) {
        statusBar()->showMessage(tr("Open a PDF first."), 3000);
        return;
    }
    if (rules_.empty()) {
        statusBar()->showMessage(
            tr("No replacements yet. Right-click a color in \"Colors on page\", or use Edit > Replace color."),
            6000);
        return;
    }

    const QFileInfo source(currentPath_);
    const QString suggested =
        source.absolutePath() + QStringLiteral("/") + source.completeBaseName() +
        QStringLiteral("_recolored.pdf");
    const QString outPath = QFileDialog::getSaveFileName(this, tr("Save recolored PDF"), suggested,
                                                         tr("PDF files (*.pdf)"));
    if (outPath.isEmpty()) return;

    if (QFileInfo(outPath).absoluteFilePath() == source.absoluteFilePath()) {
        QMessageBox::warning(this, tr("Choose another file"),
                             tr("The original file is never overwritten. Pick a different name."));
        return;
    }

    replaceBusy_ = true;
    setCursor(Qt::BusyCursor);
    statusBar()->showMessage(tr("Writing %1...").arg(QFileInfo(outPath).fileName()));

    const std::string in = currentPath_.toUtf8().toStdString();
    const std::string out = outPath.toUtf8().toStdString();
    const std::vector<pdffix::ReplaceRule> rules = rules_;
    const int pageIndex = allPagesCheck_->isChecked() ? -1 : pageIndex_;

    replaceWatcher_.setFuture(QtConcurrent::run([in, out, rules, pageIndex, outPath]() {
        ReplaceResult result;
        result.outPath = outPath;
        result.ok = pdffix::replaceColorsInFile(in, out, rules, pageIndex, &result.stats, &result.error);
        return result;
    }));
}

void MainWindow::convertTextToOutlines() {
    if (replaceBusy_ || busy_) {
        statusBar()->showMessage(tr("Please wait for the current operation to finish."), 3000);
        return;
    }
    if (currentPath_.isEmpty()) {
        statusBar()->showMessage(tr("Open a PDF first."), 3000);
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Convert text to outlines"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(
        tr("Text becomes filled shapes: it looks the same but can no longer be searched, copied or edited, "
           "and no fonts are needed. A NEW file is written; the original is never changed."),
        &dialog));
    static_cast<QLabel*>(layout->itemAt(0)->widget())->setWordWrap(true);
    auto* allPages = new QCheckBox(tr("All pages (otherwise only the current page)"), &dialog);
    allPages->setChecked(true);
    auto* nonEmbedded = new QCheckBox(
        tr("Also convert fonts that are not embedded (uses a substitute font's shapes)"), &dialog);
    auto* verify = new QCheckBox(tr("Compare every ink plate with the original afterwards"), &dialog);
    verify->setChecked(true);
    layout->addWidget(allPages);
    layout->addWidget(nonEmbedded);
    layout->addWidget(verify);
    layout->addWidget(new QLabel(
        tr("Pages with invisible text, stroked or clipping text, or vertical writing are left unchanged."),
        &dialog));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;

    const QFileInfo source(currentPath_);
    const QString suggested = source.absolutePath() + QStringLiteral("/") + source.completeBaseName() +
                              QStringLiteral("_outlined.pdf");
    const QString outPath =
        QFileDialog::getSaveFileName(this, tr("Save PDF with outlined text"), suggested, tr("PDF files (*.pdf)"));
    if (outPath.isEmpty()) return;
    if (QFileInfo(outPath).absoluteFilePath() == source.absoluteFilePath()) {
        QMessageBox::warning(this, tr("Choose another file"),
                             tr("The original file is never overwritten. Pick a different name."));
        return;
    }

    replaceBusy_ = true;
    setCursor(Qt::BusyCursor);
    statusBar()->showMessage(tr("Converting text to outlines..."));

    const std::string in = currentPath_.toUtf8().toStdString();
    const std::string out = outPath.toUtf8().toStdString();
    pdffix::TextOutlineOptions options;
    options.pageIndex = allPages->isChecked() ? -1 : pageIndex_;
    options.includeNonEmbedded = nonEmbedded->isChecked();
    options.verify = verify->isChecked();

    outlineWatcher_.setFuture(QtConcurrent::run([in, out, options, outPath]() {
        OutlineResult result;
        result.outPath = outPath;
        result.ok = pdffix::outlineTextInFile(in, out, options, &result.stats, &result.error);
        return result;
    }));
}

void MainWindow::onOutlineFinished() {
    replaceBusy_ = false;
    unsetCursor();
    statusBar()->clearMessage();

    const OutlineResult result = outlineWatcher_.future().result();
    if (!result.ok) {
        QMessageBox::warning(this, tr("Convert text to outlines failed"), QString::fromStdString(result.error));
        return;
    }

    QString details;
    for (const pdffix::OutlinePageResult& page : result.stats.pages) {
        using S = pdffix::OutlinePageStatus;
        const QString label = tr("Page %1: ").arg(page.pageIndex + 1);
        if (page.status == S::Skipped || page.status == S::Failed) {
            details += label + tr("left unchanged - %1\n").arg(QString::fromStdString(page.reason));
        } else if (page.status == S::Converted) {
            if (page.verified && !page.verifyPassed) {
                details += label + tr("DIFFERS from the original (%1 % of '%2' pixels) - check it\n")
                                       .arg(page.worstDiffPercent, 0, 'f', 2)
                                       .arg(QString::fromStdString(page.worstPlane));
            } else if (!page.reason.empty()) {
                details += label + QString::fromStdString(page.reason) + QStringLiteral("\n");
            } else if (page.fontsRemaining > 0) {
                details += label + tr("converted, but %1 font(s) are still referenced\n").arg(page.fontsRemaining);
            }
        }
    }

    QString summary = tr("Saved %1\n\n%2").arg(QDir::toNativeSeparators(result.outPath),
                                               QString::fromStdString(pdffix::describeOutlineResult(result.stats)));
    if (!details.isEmpty()) summary += QStringLiteral("\n\n") + details.left(1500);
    summary += tr("\n\nOpen the new file now?");

    if (QMessageBox::question(this, tr("Text to outlines finished"), summary) == QMessageBox::Yes) {
        openPath(result.outPath);
    }
}

void MainWindow::onReplaceFinished() {
    replaceBusy_ = false;
    unsetCursor();
    statusBar()->clearMessage();

    const ReplaceResult result = replaceWatcher_.future().result();
    if (!result.ok) {
        QMessageBox::warning(this, tr("Color replace failed"), QString::fromStdString(result.error));
        return;
    }

    QString summary = tr("Saved %1\n\n%2 color setting(s) replaced on %3 page(s).")
                          .arg(QDir::toNativeSeparators(result.outPath))
                          .arg(result.stats.colorsReplaced)
                          .arg(result.stats.pagesProcessed);
    if (result.stats.colorsReplaced == 0) {
        summary += tr("\n\nNo color matched, so the file is unchanged in content.");
    }
    if (result.stats.conversionFailures > 0) {
        summary += tr("\n%1 match(es) could not be converted and were left as they were.")
                       .arg(result.stats.conversionFailures);
    }
    if (result.stats.unreadableColors > 0) {
        summary += tr("\n%1 color(s) could not be read and were left as they were.")
                       .arg(result.stats.unreadableColors);
    }
    summary += tr("\n\nOpen the new file now?");

    if (QMessageBox::question(this, tr("Color replace finished"), summary) == QMessageBox::Yes) {
        openPath(result.outPath);
    }
}
