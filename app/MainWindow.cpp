#include "MainWindow.h"

#include "AboutDialog.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/InkColourReplacementDialog.h"
#include "ui/dialogs/KeyboardShortcutsDialog.h"
#include "ui/dialogs/SettingsDialog.h"
#include "ui/actions/ShortcutManager.h"
#include <QToolButton>
#include "ui/icons/IconProvider.h"
#include "ui/panels/BarcodePanel.h"
#include "ui/panels/ComparePanel.h"
#include "ui/panels/ObjectsPanel.h"
#include "ui/panels/ObjectPropertiesPanel.h"
#include "ui/panels/OverlaysSection.h"
#include "ui/panels/PreflightPanel.h"
#include "ui/panels/SeparationsPanel.h"
#include "ui/theme/OverlayColors.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/EmptyState.h"
#include "ui/widgets/HoverInfoCard.h"
#include "ui/widgets/InkRowDelegate.h"
#include "ui/widgets/SegmentedControl.h"
#include "ui/widgets/StatusInfoBar.h"
#include "ui/widgets/ToolbarGroup.h"
#include "ui/widgets/ZoomControl.h"
#include "ui/workspace/ScreenGeometryUtils.h"
#include "ui/workspace/WorkspaceManager.h"

#include "Bleed.h"
#include "ImageInventoryController.h"
#include "ui/dialogs/ExportForPrintDialog.h"
#include "export/ExportInk.h"
#include "CompareReferenceView.h"
#include "DetailNeed.h"
#include "ImagesPanel.h"
#include "PageView.h"
#include "PreflightReport.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QColor>
#include <QColorDialog>
#include <QCheckBox>
#include <QComboBox>
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QDockWidget>
#include <QDialogButtonBox>
#include <QDialog>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPixmap>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QPlainTextEdit>
#include <QPdfWriter>
#include <QPainter>
#include <QTemporaryDir>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QTableWidget>
#include <QTabWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <utility>

namespace {

enum Column { kColInk = 0, kColSolo = 1, kColCoverage = 2 };
constexpr int kSeverityRole = Qt::UserRole + 2;
// View > Hover inspector (floating object card); on by default.
constexpr const char* kHoverInspectorKey = "view/hoverInspector";

QColor severityColor(pdffix::Severity severity) {
    const auto& tokens = librexpress::ui::ThemeManager::instance().tokens();
    switch (severity) {
        case pdffix::Severity::Error:
            return tokens.error;
        case pdffix::Severity::Warning:
            return tokens.warning;
        default:
            return tokens.info;
    }
}

/** "Save a copy" or "Update this PDF" for the dialogs that write a file; returns the second. */
QRadioButton* addSaveTargetChoice(QDialog* dialog, QVBoxLayout* layout) {
    auto* copy = new QRadioButton(QObject::tr("Save a copy"), dialog);
    auto* update = new QRadioButton(QObject::tr("Update this PDF (the original is kept as a backup)"), dialog);
    copy->setObjectName(QStringLiteral("saveCopy"));
    update->setObjectName(QStringLiteral("updateThisFile"));
    copy->setChecked(true);
    layout->addWidget(copy);
    layout->addWidget(update);
    return update;
}

/** One line for each page that needs a look. */
QString outlineDetails(const pdffix::TextOutlineStats& stats) {
    QString details;
    for (const pdffix::OutlinePageResult& page : stats.pages) {
        using S = pdffix::OutlinePageStatus;
        const QString label = QObject::tr("Page %1: ").arg(page.pageIndex + 1);
        if (page.status == S::Skipped || page.status == S::Failed) {
            details += label + QObject::tr("left unchanged - %1\n").arg(QString::fromStdString(page.reason));
        } else if (page.status == S::Converted) {
            if (page.verified && !page.verifyPassed) {
                details += label + QObject::tr("DIFFERS from the original (%1 % of '%2' pixels) - check it\n")
                                       .arg(page.worstDiffPercent, 0, 'f', 2)
                                       .arg(QString::fromStdString(page.worstPlane));
            } else if (!page.reason.empty()) {
                details += label + QString::fromStdString(page.reason) + QStringLiteral("\n");
            } else if (page.fontsRemaining > 0) {
                details += label + QObject::tr("converted, but %1 font(s) are still referenced\n")
                                       .arg(page.fontsRemaining);
            }
        }
    }
    return details;
}

}  // namespace

MainWindow::MainWindow(const MainWindow* from, const StartupProgress& progress) {
    const auto report = [&progress](const QString& step, int percent) {
        if (progress) progress(step, percent);
    };
    registerWindow();
    setWindowTitle("LibreXpress");
    setAcceptDrops(true);
    report(tr("Building tools and panels…"), 25);
    buildUi();
    report(tr("Restoring workspace layout…"), 55);
    QSettings settings;
    const QByteArray savedGeometry = settings.value("window/geometry").toByteArray();
    if (!savedGeometry.isEmpty()) restoreGeometry(savedGeometry);
    // Dock topology: stateV3 only. Legacy stateV2 is preserved untouched; its single
    // Tools-dock topology is incompatible with independent docks, so it is not applied.
    bool workspaceRestored = false;
    {
        QSettings s;
        QByteArray v3 = s.value(QString::fromLatin1(
                                    librexpress::ui::WorkspaceManager::kStateV3Key))
                            .toByteArray();
        int version = s.value(QString::fromLatin1(
                                  librexpress::ui::WorkspaceManager::kSchemaVersionKey), 0)
                          .toInt();
        // Focus mode hides every panel for one window only, so it is not taken over. The layout is
        // chosen here because Qt can crash on show() when a second restoreState() follows the first.
        if (from && from->workspaceManager_ && !from->workspaceManager_->inFocusMode()) {
            v3 = from->saveState();
            version = librexpress::ui::WorkspaceManager::kSchemaVersion;
            workspaceManager_->adoptPreset(from->workspaceManager_->activePreset());
        }
        if (librexpress::ui::WorkspaceManager::validateStateV3(v3, version)) {
            workspaceRestored = restoreState(v3);
        }
    }
    if (!workspaceRestored && workspaceManager_) {
        workspaceManager_->applyPreset(librexpress::ui::WorkspacePreset::Default);
    }
    if (workspaceManager_) workspaceManager_->ensureDocksAccessible();
    syncPanelActions();
    syncWorkspaceMenuChecks();
    report(tr("Loading preflight profile…"), 65);
    const QString profilePath = settings.value("preflight/profilePath").toString();
    if (!profilePath.isEmpty() && QFileInfo::exists(profilePath)) {
        std::string error;
        pdffix::PreflightProfile loaded;
        if (pdffix::loadPreflightProfile(profilePath.toUtf8().toStdString(), &loaded, &error)) {
            activeProfile_ = std::move(loaded);
            activeProfilePath_ = profilePath;
            profileCombo_->insertItem(3, QString::fromStdString(activeProfile_.name) + tr(" (custom)"), profilePath);
            profileCombo_->setCurrentIndex(3);
            applyProfileToControls();
        }
    } else {
        const QString lastName = settings.value("preflight/profileName", "Label flexo").toString();
        const int index = profileCombo_->findText(lastName);
        if (index >= 0) profileCombo_->setCurrentIndex(index);
    }

    report(tr("Loading colour profile…"), 75);
    // CMYK display profile: the saved choice, else the first ISO Coated v2 300 % profile found.
    {
        const bool simple = settings.value("display/cmykSimple", false).toBool();
        QString path = settings.value("display/cmykProfile").toString();
        if (!simple) {
            if (path.isEmpty() || !QFileInfo::exists(path)) {
                path.clear();
                QStringList candidates = {
                    QCoreApplication::applicationDirPath() +
                        QStringLiteral("/profiles/ISOcoated_v2_300_eci.icc"),
                };
                for (const QString& root : {QStringLiteral("C:/Program Files/Corel"),
                                            QStringLiteral("C:/Program Files (x86)/Corel")}) {
                    const QDir corel(root);
                    for (const QString& suite : corel.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                        candidates << corel.filePath(suite + QStringLiteral("/Color/ISOcoated_v2_300_eci.icc"));
                }
                candidates << QStringLiteral("C:/Windows/System32/spool/drivers/color/ISOcoated_v2_300_eci.icc")
                           << QStringLiteral("C:/Windows/System32/spool/drivers/color/RSWOP.icm");
                for (const QString& candidate : candidates) {
                    if (QFileInfo::exists(candidate)) { path = candidate; break; }
                }
            }
            if (!path.isEmpty()) loadCmykDisplayProfile(path, false);
        }
        QSignalBlocker blocker(simpleCmykAction_);
        simpleCmykAction_->setChecked(!cmykDisplay_);
        updateCmykLabel();
    }

    connect(&watcher_, &QFutureWatcher<RenderResult>::finished, this,
            &MainWindow::onRenderFinished);
    connect(&replaceWatcher_, &QFutureWatcher<ReplaceResult>::finished, this,
            &MainWindow::onReplaceFinished);
    connect(&outlineWatcher_, &QFutureWatcher<OutlineResult>::finished, this,
            &MainWindow::onOutlineFinished);
    connect(&inPlaceWatcher_, &QFutureWatcher<InPlaceResult>::finished, this,
            &MainWindow::onInPlaceWritten);
    connect(&fixupWatcher_, &QFutureWatcher<FixupTaskResult>::finished, this,
            &MainWindow::onFixupTaskFinished);
}

MainWindow::~MainWindow() {
    unregisterWindow();
    // The all-pages worker borrows engine_ and docCancel_. Stop it before
    // destroying any dependent state. Progress is atomic-only in the worker;
    // joining never depends on dispatching a GUI callback.
    docCancel_.store(true);
    disconnect(&docWatcher_, nullptr, this, nullptr);
    docWatcher_.waitForFinished();
    // Export workers borrow inventoryGeneration_ during source acquisition and own all rendering
    // state after snapshotting. Join them before MainWindow members are destroyed.
    if (exportDialog_) {
        exportDialog_->cancelAndWait();
        delete exportDialog_;
        exportDialog_ = nullptr;
    }
    // The inventory worker uses engine_; cancel and join it before anything goes away.
    if (imageInventoryController_) imageInventoryController_->cancelAndWait();
    cancelInkMeasurement(true);
    // A render in flight uses engine_; wait for it before the members go away.
    watcher_.waitForFinished();
    previewTimer_.stop();
    previewSwapTimer_.stop();
    pendingPreviewClose_ = false;
    previewCancel_.requestCancel();
    previewWatcher_.waitForFinished();
    replaceCancel_.requestCancel();
    replaceWatcher_.waitForFinished();
    outlineWatcher_.waitForFinished();
    inPlaceWatcher_.waitForFinished();
    fixupWatcher_.waitForFinished();
    detailWatcher_.waitForFinished();
    compareCancel_.requestCancel();
    disconnect(&compareWatcher_, nullptr, this, nullptr);
    compareWatcher_.waitForFinished();
    disconnect(&barcodeWatcher_, nullptr, this, nullptr);
    stopBarcodeCheck();
    if (!closing_) saveWindowSettings();
}

void MainWindow::saveWindowSettings() {
    QSettings settings;
    settings.setValue("window/geometry", saveGeometry());
    // stateV3 dock topology; legacy stateV2 remains untouched for downgrade safety.
    settings.setValue(QString::fromLatin1(librexpress::ui::WorkspaceManager::kStateV3Key),
                      saveState());
    settings.setValue(QString::fromLatin1(librexpress::ui::WorkspaceManager::kSchemaVersionKey),
                      librexpress::ui::WorkspaceManager::kSchemaVersion);
    if (workspaceManager_) {
        settings.setValue(
            QString::fromLatin1(librexpress::ui::WorkspaceManager::kActivePresetKey),
            librexpress::ui::WorkspaceManager::presetId(
                workspaceManager_->inFocusMode() ? workspaceManager_->activePreset()
                                                 : workspaceManager_->activePreset()));
    }
    settings.setValue("preflight/profileName", QString::fromStdString(activeProfile_.name));
    settings.setValue("preflight/profilePath", activeProfilePath_);
}

void MainWindow::buildUi() {
    auto* canvasHost = new QWidget(this);
    canvasHost->setObjectName(QStringLiteral("canvasHost"));
    auto* canvasLayout = new QVBoxLayout(canvasHost);
    canvasLayout->setContentsMargins(0, 0, 0, 0);
    canvasLayout->setSpacing(0);
    view_ = new PageView(canvasHost);
    view_->setObjectName(QStringLiteral("pageView"));
    view_->setCanvasBackground(librexpress::ui::ThemeManager::instance().resolvedCanvasColor());
    canvasLayout->addWidget(view_, 1);
    setCentralWidget(canvasHost);

    // --- centralized action registry -----------------------------------
    using librexpress::ui::ActionRegistry;
    using librexpress::ui::ActionSpec;
    using librexpress::ui::CanvasBackgroundMode;
    using librexpress::ui::IconProvider;
    using librexpress::ui::SegmentedControl;
    using librexpress::ui::ThemeManager;
    using librexpress::ui::ThemeMode;
    using librexpress::ui::ToolbarDisplayMode;
    using librexpress::ui::ToolbarGroup;
    namespace acts = librexpress::ui::actions;

    // Phase 7.4: inventory backend foundation. No UI consumes it yet (Images dock = 7.6).
    imageInventoryController_ = new ImageInventoryController(&engine_, &inventoryGeneration_, this);

    actionRegistry_ = new ActionRegistry(this);
    auto reg = [&](ActionSpec spec) { return actionRegistry_->registerAction(spec); };

    QAction* openAction = reg({
        acts::kFileOpen, tr("&Open..."), tr("Open"), QStringLiteral("folder-open"),
        QKeySequence::Open, tr("Open a PDF document"), tr("Open PDF"),
        tr("Choose a PDF file to inspect and prepare for press"),
    });
    connect(openAction, &QAction::triggered, this, &MainWindow::chooseFile);

    QAction* saveInPlaceAction = reg({
        acts::kFileSave, tr("&Save"), tr("Save"), QStringLiteral("save"), QKeySequence(Qt::CTRL | Qt::Key_S),
        tr("Save colour replacements and ticked fix-ups in this PDF"), tr("Save"),
        tr("Write the pending changes into the open PDF and keep the original as a backup"),
    });
    connect(saveInPlaceAction, &QAction::triggered, this, &MainWindow::saveInPlace);

    QAction* printAction = reg({
        acts::kFilePrint, tr("Pr&int..."), tr("Print"), QString(), QKeySequence(Qt::CTRL | Qt::Key_P),
        tr("Print pages of the shown version on a printer"), tr("Print"),
        tr("Print the pages at their real size, with all inks, in the colours of the screen"),
    });
    connect(printAction, &QAction::triggered, this, &MainWindow::printDocument);

    QAction* exportForPrintAction = reg({
        acts::kFileExportForPrint, tr("Export for &Print…"), tr("Export for Print"),
        QStringLiteral("download"), QKeySequence(),
        tr("Plan and export verified TIFF output for print production"),
        tr("Export for Print"),
        tr("Open the professional TIFF print-export planner"),
        QStringLiteral("actionExportForPrint"), false, false, true,
    });
    connect(exportForPrintAction, &QAction::triggered, this, &MainWindow::exportForPrint);

    QAction* stepRepeatAction = reg({
        acts::kFileStepRepeat, tr("Step and &repeat..."), tr("Step and repeat"), QStringLiteral("copy"),
        QKeySequence(), tr("Place one label many times in a new PDF"), tr("Step and repeat"),
        tr("Place one label in rows and columns in a new PDF, for a sheet or a repeat of a roll"),
    });
    connect(stepRepeatAction, &QAction::triggered, this, &MainWindow::stepAndRepeat);

    QAction* impositionAction = reg({
        acts::kFileImposition, tr("&Imposition..."), tr("Imposition"), QStringLiteral("copy"),
        QKeySequence(), tr("Place several pages on each sheet in a new PDF"), tr("Imposition"),
        tr("Place the pages in rows and columns on sheets in a new PDF, with bleed and crop marks"),
    });
    connect(impositionAction, &QAction::triggered, this, &MainWindow::imposition);

    QAction* gangLabelsAction = reg({
        acts::kFileGangLabels, tr("&Gang labels..."), tr("Gang labels"), QStringLiteral("copy"),
        QKeySequence(), tr("Place labels of different sizes on one layout in a new PDF"), tr("Gang labels"),
        tr("Place labels of different sizes and quantities on one roll or sheet in a new PDF, with the number of impressions"),
    });
    connect(gangLabelsAction, &QAction::triggered, this, &MainWindow::gangLabels);

    QAction* whitePlateAction = reg({
        acts::kFileWhitePlate, tr("&White plate..."), tr("White plate"), QStringLiteral("layers"),
        QKeySequence(), tr("Add a white underprint spot plate as a new PDF"), tr("White plate"),
        tr("Create a new PDF with one white underprint spot ink under the artwork"),
    });
    connect(whitePlateAction, &QAction::triggered, this, &MainWindow::whitePlate);

    QAction* trappingAction = reg({
        acts::kFileTrapping, tr("&Trapping..."), tr("Trapping"), QStringLiteral("layers"),
        QKeySequence(), tr("Add overprint traps between touching flat colours as a new PDF"), tr("Trapping"),
        tr("Create a new PDF with overprint trap strips where flat colours touch"),
    });
    connect(trappingAction, &QAction::triggered, this, &MainWindow::trapping);

    QAction* cropPagesAction = reg({
        acts::kFileCropPages, tr("Crop &Pages..."), tr("Crop Pages"), QStringLiteral("crop"),
        QKeySequence(), tr("Crop page margins (CropBox) across a page range"), tr("Crop Pages"),
        tr("Set CropBox margins with page range and even/odd filtering"),
    });
    connect(cropPagesAction, &QAction::triggered, this, &MainWindow::cropPages);

    QAction* quitAction = reg({
        acts::kFileQuit, tr("&Quit"), tr("Quit"), QStringLiteral("log-out"),
        QKeySequence::Quit, tr("Quit LibreXpress"), tr("Quit"),
        tr("Close every window and quit"),
    });
    connect(quitAction, &QAction::triggered, this, &MainWindow::quitApplication);

    QAction* closeAction = reg({
        acts::kFileClose, tr("&Close window"), tr("Close"), QString(),
        QKeySequence(Qt::CTRL | Qt::Key_W), tr("Close this window"), tr("Close window"),
        tr("Close this window and its document; other windows stay open"),
    });
    connect(closeAction, &QAction::triggered, this, &QWidget::close);

    QAction* fitAction = reg({
        acts::kViewFit, tr("&Fit to window"), tr("Fit"), QStringLiteral("maximize-2"),
        QKeySequence(Qt::CTRL | Qt::Key_0), tr("Fit the entire page in the viewport"),
        tr("Fit to window"), tr("Scale the current page to fit inside the workspace"),
    });
    connect(fitAction, &QAction::triggered, view_, &PageView::fitToWindow);

    QAction* fitWidthAction = reg({
        acts::kViewFitWidth, tr("Fit &width"), tr("Fit width"), QStringLiteral("move-horizontal"),
        QKeySequence(), tr("Scale the page to fit the viewport width"),
        tr("Fit width"), tr("Scale the current page horizontally across the workspace"),
    });
    connect(fitWidthAction, &QAction::triggered, view_, &PageView::fitToWidth);

    canvasFocusAction_ = reg({
        acts::kViewCanvasFocus, tr("Focus &canvas"), tr("Canvas"), QString(),
        QKeySequence(Qt::Key_F11),
        tr("Move keyboard focus to the document canvas"),
        tr("Focus document canvas"),
        tr("Return keyboard focus to the page view"),
    });
    connect(canvasFocusAction_, &QAction::triggered, view_, qOverload<>(&QWidget::setFocus));

    QAction* actualAction = reg({
        acts::kViewActual, tr("&Actual pixels"), tr("1:1"), QStringLiteral("scan-search"),
        QKeySequence(Qt::CTRL | Qt::Key_1), tr("Display the base raster at 100% actual pixels"),
        tr("Actual pixels"), tr("Reset zoom to 100% raster pixel scale"),
    });
    connect(actualAction, &QAction::triggered, view_, &PageView::actualSize);

    QAction* zoomInAction = reg({
        acts::kViewZoomIn, tr("Zoom &in"), tr("Zoom in"), QStringLiteral("zoom-in"),
        QKeySequence(Qt::CTRL | Qt::Key_Equal), tr("Zoom in on the page"),
        tr("Zoom in"), tr("Increase display zoom"),
    });
    connect(zoomInAction, &QAction::triggered, view_, &PageView::zoomIn);

    QAction* zoomOutAction = reg({
        acts::kViewZoomOut, tr("Zoom &out"), tr("Zoom out"), QStringLiteral("zoom-out"),
        QKeySequence(Qt::CTRL | Qt::Key_Minus), tr("Zoom out from the page"),
        tr("Zoom out"), tr("Decrease display zoom"),
    });
    connect(zoomOutAction, &QAction::triggered, view_, &PageView::zoomOut);

    QAction* sameFillAction = reg({
        acts::kSelectSameFill, tr("Same &fill color"), tr("Fill"), QStringLiteral("paint-bucket"),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F),
        tr("Select all objects matching the reference object's fill color"),
        tr("Select same fill color"),
        tr("Select every object on the page with a matching fill color"),
    });
    connect(sameFillAction, &QAction::triggered, this,
            [this]() { selectSame(pdffix::ColorRole::Fill); });

    QAction* sameStrokeAction = reg({
        acts::kSelectSameStroke, tr("Same &stroke color"), tr("Stroke"), QStringLiteral("pen-tool"),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S),
        tr("Select all objects matching the reference object's stroke color"),
        tr("Select same stroke color"),
        tr("Select every object on the page with a matching stroke color"),
    });
    connect(sameStrokeAction, &QAction::triggered, this,
            [this]() { selectSame(pdffix::ColorRole::Stroke); });

    QAction* clearAction = reg({
        acts::kSelectClear, tr("&Clear selection"), tr("Clear"), QStringLiteral("circle-x"),
        QKeySequence(Qt::Key_Escape), tr("Clear the current object selection"),
        tr("Clear selection"), tr("Deselect all currently selected objects"),
    });
    connect(clearAction, &QAction::triggered, this, &MainWindow::clearSelection);

    QAction* replaceAction = reg({
        acts::kEditReplaceColor, tr("&Replace Matching Colour…"), tr("Replace"), QStringLiteral("palette"),
        QKeySequence(Qt::CTRL | Qt::Key_R), tr("Sample a paint colour and replace matching values"),
        tr("Replace Matching Colour"), tr("Create a document-wide rule using a selected paint colour as a sample"),
    });
    connect(replaceAction, &QAction::triggered, this, &MainWindow::replaceReferenceColor);

    QAction* convertSpotsAction = reg({
        acts::kEditConvertSpots, tr("Convert &all spot colors to CMYK"), tr("Spots to CMYK"),
        QStringLiteral("blend"), QKeySequence(),
        tr("Add a rule converting all spot inks to process CMYK"),
        tr("Convert all spot colors to CMYK"),
        tr("Convert every spot ink on the document to its CMYK alternate"),
        QStringLiteral("actionConvertSpots"),
    });
    connect(convertSpotsAction, &QAction::triggered, this, &MainWindow::convertAllSpotsToCmyk);

    QAction* allowSpotToCmykAction = reg({
        acts::kEditAllowSpotToCmyk, tr("Allow replacing &spot colours with CMYK"), tr("Spot to CMYK values"),
        QString(), QKeySequence(),
        tr("Lets Replace Matching Colour give a spot ink your own CMYK values, in every tint and on all pages"),
        tr("Allow replacing spot colours with CMYK"),
        tr("When on, the Replace Matching Colour window can replace a spot ink with CMYK values"),
        QString(), true, QSettings().value("edit/allowSpotToCmyk", false).toBool(),
    });
    connect(allowSpotToCmykAction, &QAction::toggled, this, [](bool on) {
        QSettings().setValue("edit/allowSpotToCmyk", on);
        for (MainWindow* window : openWindows())  // one setting for every window
            if (QAction* action = window->actionRegistry_->action(acts::kEditAllowSpotToCmyk)) action->setChecked(on);
    });

    QAction* outlineAction = reg({
        acts::kEditTextToOutlines, tr("Convert &text to outlines..."), tr("Outline text"),
        QStringLiteral("type"), QKeySequence(),
        tr("Convert document text to vector outlines in a new PDF"),
        tr("Convert text to outlines"),
        tr("Write a new PDF with text converted to filled paths"),
    });
    connect(outlineAction, &QAction::triggered, this, &MainWindow::convertTextToOutlines);

    QAction* saveAction = reg({
        acts::kEditSaveReplacements, tr("Save with replacements &as..."), tr("Save as"),
        QStringLiteral("save"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A),
        tr("Save a new PDF with color replacement rules applied"),
        tr("Save with replacements as"),
        tr("Write a new PDF applying pending color replacements without altering the original"),
    });
    connect(saveAction, &QAction::triggered, this, &MainWindow::saveWithReplacements);

    // Before / After view of pending edits (mutually exclusive) + independent Live Preview toggle.
    beforeAction_ = reg({
        acts::kViewBefore, tr("Before"), tr("Before"), QString(), QKeySequence(),
        tr("Show the original file."), tr("Before (original)"),
        tr("Display the unmodified original PDF page"),
        QStringLiteral("actionBefore"), true, true, true, true,
    });
    afterAction_ = reg({
        acts::kViewAfter, tr("After"), tr("After"), QString(), QKeySequence(),
        tr("Show the page with all pending rules and fix-ups applied "
           "(a temporary preview; nothing is saved)."),
        tr("After (preview)"),
        tr("Display the temporary preview with pending rules and fix-ups applied"),
        QStringLiteral("actionAfter"), true, false, false, true,
    });
    auto* viewGroup = new QActionGroup(this);
    viewGroup->setExclusive(true);
    viewGroup->addAction(beforeAction_);
    viewGroup->addAction(afterAction_);

    liveAction_ = reg({
        acts::kViewLivePreview, tr("Live preview"), tr("Live"), QStringLiteral("zap"),
        QKeySequence(),
        tr("Update the After view automatically after every change. "
           "Turn off for very large files."),
        tr("Live preview"),
        tr("Toggle automatic background updates for the After preview"),
        QStringLiteral("actionLive"), true, QSettings().value("view/livePreview", true).toBool(),
        true, true,
    });

    QAction* toggleViewAction = reg({
        acts::kViewToggleBeforeAfter, tr("Toggle &before / after"), tr("Toggle"),
        QStringLiteral("columns-2"), QKeySequence(Qt::CTRL | Qt::Key_B),
        tr("Switch between the original Before view and the After preview"),
        tr("Toggle before and after"),
        tr("Toggle between original PDF and pending-edits preview"),
    });
    connect(toggleViewAction, &QAction::triggered, this, [this]() {
        if (showingPreview_) {
            beforeAction_->trigger();
        } else if (afterAction_->isEnabled()) {
            afterAction_->trigger();
        }
    });
    addAction(toggleViewAction);
    connect(beforeAction_, &QAction::triggered, this, [this]() {
        showReference(false);
        previewWantSwitch_ = false;
        setPreviewView(false);
    });
    connect(afterAction_, &QAction::triggered, this, [this]() {
        showReference(false);
        const auto ops = pdffix::pexport::makeWinFileOps();
        if (previewLoaded_ && !previewStale_ && replacementSource_ &&
            pdffix::replacementSourceMatches(*ops, currentPath_.toUtf8().toStdString(), *replacementSource_))
            setPreviewView(true);
        else startPreview(true);
    });
    connect(liveAction_, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue("view/livePreview", on);
        if (statusInfoBar_) statusInfoBar_->setPreviewState(showingPreview_, on);
        if (on) schedulePreview();
    });

    QAction* cmykProfileAction = reg({
        acts::kViewCmykProfile, tr("CMYK display &profile..."), tr("CMYK profile"),
        QStringLiteral("palette"), QKeySequence(),
        tr("Soft-proof C, M, Y and K through an ICC profile such as "
           "ISO Coated v2 300%, so on-screen colours match prepress software."),
        tr("Choose CMYK display profile"),
        tr("Select an ICC profile for CMYK process plate soft-proofing"),
    });
    connect(cmykProfileAction, &QAction::triggered, this, &MainWindow::chooseCmykProfile);

    simpleCmykAction_ = reg({
        acts::kViewSimpleCmyk, tr("&Simple CMYK display (no profile)"), tr("Simple CMYK"),
        QString(), QKeySequence(),
        tr("Use simple analytic CMYK-to-RGB conversion without an ICC profile"),
        tr("Simple CMYK display"),
        tr("Disable ICC soft-proofing for process plates"),
        QString(), true, false, true, false,
    });
    connect(simpleCmykAction_, &QAction::toggled, this, &MainWindow::useSimpleCmykDisplay);

    hoverInspectorAction_ = reg({
        acts::kViewHoverInspector, tr("&Hover inspector"), tr("Inspector"), QString(),
        QKeySequence(),
        tr("Show a small card next to the cursor that describes the object under it "
           "(kind, colours, image info, overprint, position and ink values)."),
        tr("Hover inspector"),
        tr("Toggle the floating object card that follows the cursor"),
        QStringLiteral("actionHoverInspector"), true,
        QSettings().value(QString::fromLatin1(kHoverInspectorKey), true).toBool(), true, false,
    });
    connect(hoverInspectorAction_, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QString::fromLatin1(kHoverInspectorKey), on);
        if (view_) view_->setHoverCardEnabled(on);
    });
    if (view_) view_->setHoverCardEnabled(hoverInspectorAction_->isChecked());

    editProfileAction_ = reg({
        acts::kPreflightEditProfile, tr("Edit profile..."), tr("Edit"),
        QStringLiteral("sliders-horizontal"), QKeySequence(),
        tr("Edit the active preflight profile thresholds, spot names and rules"),
        tr("Edit preflight profile"),
        tr("Open the preflight profile editor dialog"),
        QStringLiteral("actionEditProfile"),
    });
    connect(editProfileAction_, &QAction::triggered, this, &MainWindow::editProfile);

    QAction* aboutAction = reg({
        acts::kHelpAbout, tr("&About LibreXpress..."), tr("About"), QStringLiteral("info"),
        QKeySequence(), tr("Show application information, third-party credits and license"),
        tr("About LibreXpress"), tr("Open the About LibreXpress dialog"),
    });
    connect(aboutAction, &QAction::triggered, this, [this] {
        librexpress::AboutDialog dialog(QString::fromLatin1(pdffix::PdfSeparationEngine::mupdfVersion()), this);
        dialog.exec();
    });

    // Qt's own About box carries the LGPL attribution for the Qt libraries.
    QAction* aboutQtAction = reg({
        acts::kHelpAboutQt, tr("About &Qt..."), tr("About Qt"), QString(), QKeySequence(),
        tr("Show information about the Qt framework"), tr("About Qt"),
        tr("Open the Qt framework attribution dialog"),
    });
    connect(aboutQtAction, &QAction::triggered, qApp, &QApplication::aboutQt);

    // --- menus (reusing registry QActions) -----------------------------
    QMenu* fileMenu = menuBar()->addMenu(tr("&File"));
    fileMenu->addAction(openAction);
    fileMenu->addAction(saveInPlaceAction);
    QMenu* exportMenu = fileMenu->addMenu(tr("&Export"));
    exportMenu->addAction(exportForPrintAction);
    fileMenu->addAction(printAction);
    fileMenu->addAction(stepRepeatAction);
    fileMenu->addAction(impositionAction);
    fileMenu->addAction(gangLabelsAction);
    fileMenu->addAction(whitePlateAction);
    fileMenu->addAction(trappingAction);
    fileMenu->addAction(cropPagesAction);
    fileMenu->addSeparator();
    fileMenu->addAction(closeAction);
    fileMenu->addAction(quitAction);

    QMenu* selectMenu = menuBar()->addMenu(tr("&Select"));
    selectMenu->addAction(sameFillAction);
    selectMenu->addAction(sameStrokeAction);
    selectMenu->addSeparator();
    selectMenu->addAction(clearAction);

    QMenu* editMenu = menuBar()->addMenu(tr("&Edit"));
    editMenu->addAction(replaceAction);
    editMenu->addAction(convertSpotsAction);
    editMenu->addAction(allowSpotToCmykAction);
    editMenu->addAction(outlineAction);
    editMenu->addSeparator();
    editMenu->addAction(saveAction);
    editMenu->addSeparator();
    QAction* settingsAction = reg({
        acts::kEditSettings, tr("Se&ttings..."), tr("Settings"),
        QString(), QKeySequence(Qt::CTRL | Qt::Key_Comma),
        tr("Change how the application looks and behaves"),
        tr("Settings"), tr("Open the application settings window"),
    });
    editMenu->addAction(settingsAction);
    // The window drives the menus' own actions, looked up when it opens (several are made below).
    connect(settingsAction, &QAction::triggered, this, [this] {
        const auto action = [this](const char* id) { return actionRegistry_->action(QLatin1String(id)); };
        librexpress::ui::SettingsDialog::Actions actions;
        actions.theme = {themeLightAction_, themeDarkAction_, themeSystemAction_};
        actions.canvas = {canvasNeutralAction_, canvasDarkAction_, canvasLightAction_,
                          canvasWhiteAction_, canvasCustomAction_, canvasThemeAction_};
        actions.toolbar = {toolbarIconsOnlyAction_, toolbarIconsAndTextAction_, toolbarCompactAction_};
        actions.hoverInspector = hoverInspectorAction_;
        actions.chooseCmykProfile = action(acts::kViewCmykProfile);
        actions.simpleCmyk = simpleCmykAction_;
        actions.spotToCmyk = action(acts::kEditAllowSpotToCmyk);
        actions.livePreview = liveAction_;
        librexpress::ui::SettingsDialog(actions, this).exec();
    });

    QMenu* viewMenu = menuBar()->addMenu(tr("&View"));
    viewMenu->addAction(zoomInAction);
    viewMenu->addAction(zoomOutAction);
    viewMenu->addAction(fitAction);
    viewMenu->addAction(fitWidthAction);
    viewMenu->addAction(actualAction);
    viewMenu->addSeparator();
    viewMenu->addAction(beforeAction_);
    viewMenu->addAction(afterAction_);
    viewMenu->addAction(liveAction_);
    viewMenu->addAction(toggleViewAction);
    viewMenu->addSeparator();
    createCompareActions(viewMenu);
    viewMenu->addSeparator();
    viewMenu->addAction(cmykProfileAction);
    viewMenu->addAction(simpleCmykAction_);
    viewMenu->addSeparator();
    viewMenu->addAction(hoverInspectorAction_);
    viewMenu->addSeparator();

    // Theme submenu
    QMenu* themeMenu = viewMenu->addMenu(tr("&Theme"));
    themeMenu->setObjectName(QStringLiteral("themeMenu"));
    auto* themeGroup = new QActionGroup(this);
    themeGroup->setExclusive(true);
    auto addThemeAction = [&](const char* id, const QString& label, const QString& iconName,
                              const QString& objName, ThemeMode mode) {
        QAction* action = reg({
            QLatin1String(id), label, QString(), iconName, QKeySequence(),
            tr("Switch application theme to %1").arg(label).remove('&'), QString(), QString(),
            objName, true, false, true, false,
        });
        themeMenu->addAction(action);
        themeGroup->addAction(action);
        connect(action, &QAction::triggered, this, [mode]() {
            ThemeManager::instance().setThemeMode(mode);
        });
        return action;
    };
    themeLightAction_ = addThemeAction(acts::kViewThemeLight, tr("&Light"), QStringLiteral("sun"),
                                       QStringLiteral("actionThemeLight"), ThemeMode::Light);
    themeDarkAction_ = addThemeAction(acts::kViewThemeDark, tr("&Dark"), QStringLiteral("moon"),
                                      QStringLiteral("actionThemeDark"), ThemeMode::Dark);
    themeSystemAction_ = addThemeAction(acts::kViewThemeSystem, tr("&System"), QStringLiteral("monitor"),
                                        QStringLiteral("actionThemeSystem"), ThemeMode::System);
    syncThemeMenuChecks();

    // Canvas background submenu
    QMenu* canvasMenu = viewMenu->addMenu(tr("&Canvas background"));
    canvasMenu->setObjectName(QStringLiteral("canvasMenu"));
    auto* canvasGroup = new QActionGroup(this);
    canvasGroup->setExclusive(true);
    auto addCanvasAction = [&](const char* id, const QString& label, const QString& objName,
                               CanvasBackgroundMode mode) {
        QAction* action = reg({
            QLatin1String(id), label, QString(), QString(), QKeySequence(),
            tr("Set workspace canvas surround to %1").arg(label).remove('&'), QString(), QString(),
            objName, true, false, true, false,
        });
        canvasMenu->addAction(action);
        canvasGroup->addAction(action);
        connect(action, &QAction::triggered, this, [mode]() {
            ThemeManager::instance().setCanvasMode(mode);
        });
        return action;
    };
    canvasNeutralAction_ = addCanvasAction(acts::kViewCanvasNeutral, tr("&Neutral gray"),
                                           QStringLiteral("actionCanvasNeutral"), CanvasBackgroundMode::NeutralGray);
    canvasDarkAction_ = addCanvasAction(acts::kViewCanvasDark, tr("&Dark gray"),
                                        QStringLiteral("actionCanvasDark"), CanvasBackgroundMode::DarkGray);
    canvasLightAction_ = addCanvasAction(acts::kViewCanvasLight, tr("&Light gray"),
                                         QStringLiteral("actionCanvasLight"), CanvasBackgroundMode::LightGray);
    canvasWhiteAction_ = addCanvasAction(acts::kViewCanvasWhite, tr("&White"),
                                         QStringLiteral("actionCanvasWhite"), CanvasBackgroundMode::White);
    canvasCustomAction_ = reg({
        acts::kViewCanvasCustom, tr("&Custom color..."), QString(), QStringLiteral("palette"),
        QKeySequence(), tr("Choose a custom canvas surround color"), tr("Custom canvas color"),
        tr("Select a custom color for the workspace surround"),
        QStringLiteral("actionCanvasCustom"), true, false, true, false,
    });
    canvasMenu->addAction(canvasCustomAction_);
    canvasGroup->addAction(canvasCustomAction_);
    connect(canvasCustomAction_, &QAction::triggered, this, &MainWindow::chooseCustomCanvasColor);
    canvasThemeAction_ = addCanvasAction(acts::kViewCanvasTheme, tr("&Follow application theme"),
                                         QStringLiteral("actionCanvasTheme"), CanvasBackgroundMode::FollowTheme);
    syncCanvasMenuChecks();

    // Toolbar display mode submenu (shared with toolbar context menu)
    toolbarModeMenu_ = viewMenu->addMenu(tr("Tool&bar"));
    toolbarModeMenu_->setObjectName(QStringLiteral("toolbarModeMenu"));
    auto* toolbarModeGroup = new QActionGroup(this);
    toolbarModeGroup->setExclusive(true);
    auto addToolbarModeAction = [&](const char* id, const QString& label, const QString& objName,
                                    ToolbarDisplayMode mode) {
        QAction* action = reg({
            QLatin1String(id), label, QString(), QString(), QKeySequence(),
            tr("Display toolbar using %1 style").arg(label).remove('&'), QString(), QString(),
            objName, true, false, true, false,
        });
        toolbarModeMenu_->addAction(action);
        toolbarModeGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, mode]() {
            setToolbarDisplayMode(mode, true);
        });
        return action;
    };
    toolbarIconsOnlyAction_ = addToolbarModeAction(acts::kViewToolbarIconsOnly, tr("&Icons only"),
                                                   QStringLiteral("actionToolbarIconsOnly"),
                                                   ToolbarDisplayMode::IconsOnly);
    toolbarIconsAndTextAction_ = addToolbarModeAction(acts::kViewToolbarIconsAndText, tr("Icons and &text"),
                                                      QStringLiteral("actionToolbarIconsAndText"),
                                                      ToolbarDisplayMode::IconsAndText);
    toolbarCompactAction_ = addToolbarModeAction(acts::kViewToolbarCompact, tr("&Compact"),
                                                 QStringLiteral("actionToolbarCompact"),
                                                 ToolbarDisplayMode::Compact);

    // --- Workspace submenu & panel visibility -----------------------------
    QMenu* workspaceMenu = viewMenu->addMenu(tr("&Workspace"));
    workspaceMenu->setObjectName(QStringLiteral("workspaceMenu"));
    auto* workspaceGroup = new QActionGroup(this);
    workspaceGroup->setExclusive(true);
    auto addWorkspaceAction = [&](const char* id, const QString& label, const QString& objName,
                                  librexpress::ui::WorkspacePreset preset, QKeySequence shortcut) {
        QAction* action = reg({
            QLatin1String(id), label, QString(), QString(), shortcut,
            tr("Switch to the %1 workspace layout").arg(label).remove('&'), QString(), QString(),
            objName, true, false, true, false,
        });
        workspaceMenu->addAction(action);
        workspaceGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, preset]() {
            if (workspaceManager_) workspaceManager_->applyPreset(preset);
            syncWorkspaceMenuChecks();
        });
        return action;
    };
    workspaceDefaultAction_ =
        addWorkspaceAction(acts::kWorkspaceDefault, tr("&Default"), QStringLiteral("actionWorkspaceDefault"),
                           librexpress::ui::WorkspacePreset::Default, QKeySequence());
    workspaceInspectAction_ =
        addWorkspaceAction(acts::kWorkspaceInspect, tr("&Inspect"), QStringLiteral("actionWorkspaceInspect"),
                           librexpress::ui::WorkspacePreset::Inspect, QKeySequence());
    workspaceFixupsAction_ =
        addWorkspaceAction(acts::kWorkspaceFixups, tr("Fix-&ups"), QStringLiteral("actionWorkspaceFixups"),
                           librexpress::ui::WorkspacePreset::Fixups, QKeySequence());
    workspaceFocusAction_ =
        addWorkspaceAction(acts::kWorkspaceFocus, tr("&Focus"), QStringLiteral("actionWorkspaceFocus"),
                           librexpress::ui::WorkspacePreset::Focus, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F11));

    workspaceRestorePrevAction_ = reg({
        acts::kWorkspaceRestorePrevious, tr("&Restore previous workspace"), QString(), QString(),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F12),
        tr("Leave Focus mode and restore the previous arrangement"), tr("Restore previous workspace"),
        tr("Restore the workspace arrangement used before Focus mode"),
    });
    workspaceRestorePrevAction_->setEnabled(false);
    workspaceMenu->addAction(workspaceRestorePrevAction_);
    connect(workspaceRestorePrevAction_, &QAction::triggered, this, [this]() {
        if (workspaceManager_) {
            workspaceManager_->restorePrevious();
            syncWorkspaceMenuChecks();
        }
    });

    workspaceMenu->addSeparator();
    workspaceSaveLayoutAction_ = reg({
        acts::kWorkspaceSaveLayout, tr("&Save current layout"), QString(), QString(), QKeySequence(),
        tr("Save the current panel arrangement as the startup layout"),
        tr("Save current layout"), tr("Persist the current dock arrangement"),
    });
    workspaceMenu->addAction(workspaceSaveLayoutAction_);
    connect(workspaceSaveLayoutAction_, &QAction::triggered, this, [this]() {
        if (!workspaceManager_) return;
        QString error;
        if (workspaceManager_->saveCurrentLayout(&error)) {
            showStatusMessage(tr("Workspace layout saved."), 4000);
        } else if (!error.isEmpty()) {
            showStatusMessage(error, 6000);
        }
    });

    workspaceRestoreLayoutAction_ = reg({
        acts::kWorkspaceRestoreLayout, tr("Rest&ore saved layout"), QString(), QString(),
        QKeySequence(), tr("Restore the previously saved panel arrangement"),
        tr("Restore saved layout"), tr("Apply the persisted dock arrangement"),
    });
    workspaceMenu->addAction(workspaceRestoreLayoutAction_);
    connect(workspaceRestoreLayoutAction_, &QAction::triggered, this, [this]() {
        if (!workspaceManager_) return;
        QString error;
        if (!workspaceManager_->restorePersisted(&error) && !error.isEmpty()) {
            showStatusMessage(error, 8000);
        }
        syncWorkspaceMenuChecks();
    });

    workspaceResetAction_ = reg({
        acts::kWorkspaceReset, tr("Reset la&yout"), QString(), QString(), QKeySequence(),
        tr("Reset panels to the Default workspace layout"),
        tr("Reset layout"), tr("Clear the saved layout and apply the Default workspace"),
    });
    workspaceMenu->addAction(workspaceResetAction_);
    connect(workspaceResetAction_, &QAction::triggered, this, [this]() {
        if (!workspaceManager_) return;
        workspaceManager_->resetLayout();
        syncWorkspaceMenuChecks();
        showStatusMessage(tr("Workspace layout reset to Default."), 4000);
    });

    workspaceMenu->addSeparator();
    panelsMenu_ = workspaceMenu->addMenu(tr("&Panels"));
    panelsMenu_->setObjectName(QStringLiteral("panelsMenu"));
    if (canvasFocusAction_) {
        viewMenu->addSeparator();
        viewMenu->addAction(canvasFocusAction_);
    }

    if (workspaceManager_) {
        connect(workspaceManager_, &librexpress::ui::WorkspaceManager::presetApplied, this,
                [this](librexpress::ui::WorkspacePreset preset) {
                    if (workspaceRestorePrevAction_) {
                        workspaceRestorePrevAction_->setEnabled(
                            workspaceManager_ && workspaceManager_->inFocusMode());
                    }
                    syncWorkspaceMenuChecks();
                    if (preset == librexpress::ui::WorkspacePreset::Focus) {
                        const QString key = workspaceRestorePrevAction_
                            ? workspaceRestorePrevAction_->shortcut().toString(QKeySequence::NativeText)
                            : QString();
                        showStatusMessage(
                            key.isEmpty()
                                ? tr("Focus workspace: use View > Workspace to restore the previous layout.")
                                : tr("Focus workspace: press %1 to restore the previous layout.").arg(key),
                            6000);
                    }
                });
    }

    syncWorkspaceMenuChecks();

    windowMenu_ = menuBar()->addMenu(tr("&Window"));
    windowMenu_->setObjectName(QStringLiteral("windowMenu"));
    connect(windowMenu_, &QMenu::aboutToShow, this, &MainWindow::rebuildWindowMenu);
    rebuildWindowMenu();

    QMenu* helpMenu = menuBar()->addMenu(tr("&Help"));
    shortcutsHelpAction_ = reg({
        acts::kHelpShortcuts, tr("&Keyboard shortcuts..."), tr("Shortcuts"), QString(),
        QKeySequence(Qt::Key_F1),
        tr("Show and change keyboard shortcuts"), tr("Keyboard shortcuts"),
        tr("Open the list of keyboard shortcuts, where you can change them"),
    });
    connect(shortcutsHelpAction_, &QAction::triggered, this, [this]() {
        if (!actionRegistry_) return;
        librexpress::ui::KeyboardShortcutsDialog dialog(*actionRegistry_, this);
        dialog.exec();
    });
    helpMenu->addAction(shortcutsHelpAction_);
    helpMenu->addAction(aboutAction);
    helpMenu->addAction(aboutQtAction);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this](librexpress::ui::ResolvedTheme, ThemeMode) {
                syncThemeMenuChecks();
                restyleSeverityItems();
            });
    connect(&ThemeManager::instance(), &ThemeManager::canvasBackgroundChanged, this,
            [this](const QColor& color, CanvasBackgroundMode) {
                if (view_) view_->setCanvasBackground(color);
                syncCanvasMenuChecks();
            });
    connect(&IconProvider::instance(), &IconProvider::iconsInvalidated, this, [this]() {
        if (mainToolBar_) mainToolBar_->update();
        if (menuBar()) menuBar()->update();
    });

    // --- grouped modern toolbar ----------------------------------------
    mainToolBar_ = addToolBar(tr("Main"));
    mainToolBar_->setObjectName(QStringLiteral("mainToolBar"));
    mainToolBar_->setMovable(false);
    mainToolBar_->setFloatable(false);
    mainToolBar_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mainToolBar_, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (toolbarModeMenu_) toolbarModeMenu_->exec(mainToolBar_->mapToGlobal(pos));
    });

    auto addGroup = [&](const QString& title, const QString& objName) {
        auto* group = new ToolbarGroup(title, mainToolBar_);
        group->setObjectName(objName);
        if (!toolbarGroups_.isEmpty()) mainToolBar_->addSeparator();
        mainToolBar_->addWidget(group);
        toolbarGroups_.append(group);
        return group;
    };

    // 1. File
    auto* fileGroup = addGroup(tr("File"), QStringLiteral("toolbarGroupFile"));
    fileGroup->addAction(openAction);

    // 2. Navigation
    auto* navGroup = addGroup(tr("Navigation"), QStringLiteral("toolbarGroupNavigation"));
    navGroup->addAction(fitAction);
    navGroup->addAction(actualAction);

    // 3. Selection
    auto* selectGroup = addGroup(tr("Selection"), QStringLiteral("toolbarGroupSelection"));
    selectGroup->addAction(sameFillAction);
    selectGroup->addAction(sameStrokeAction);
    selectGroup->addAction(clearAction);

    // 4. Comparison: mutually exclusive Before/After segmented control + independent Live toggle
    auto* compareGroup = addGroup(tr("Comparison"), QStringLiteral("toolbarGroupComparison"));
    compareSegment_ = new SegmentedControl(compareGroup);
    compareSegment_->setObjectName(QStringLiteral("compareSegmentedControl"));
    compareSegment_->setAccessibleName(tr("Before and After comparison"));
    compareSegment_->addAction(beforeAction_);
    compareSegment_->addAction(afterAction_);
    compareGroup->addWidget(compareSegment_);
    compareGroup->addAction(liveAction_, true);  // Always keep Live label visible

    previewTimer_.setSingleShot(true);
    previewTimer_.setInterval(500);
    connect(&previewTimer_, &QTimer::timeout, this, [this]() { startPreview(false); });
    previewSwapTimer_.setSingleShot(true);
    previewSwapTimer_.setInterval(150);
    connect(&previewSwapTimer_, &QTimer::timeout, this, [this]() { finishPreviewSwap(); });
    connect(&previewWatcher_, &QFutureWatcher<PreviewResult>::finished, this,
            [this]() { onPreviewFinished(); });

    // 5. Raster settings: Page navigation & raster width (always labelled)
    auto* rasterGroup = addGroup(tr("Raster settings"), QStringLiteral("toolbarGroupRaster"));
    pageSpin_ = new QSpinBox(rasterGroup);
    pageSpin_->setObjectName(QStringLiteral("pageSpin"));
    pageSpin_->setAccessibleName(tr("Page number"));
    pageSpin_->setToolTip(tr("Current page number"));
    pageSpin_->setRange(1, 1);
    pageSpin_->setEnabled(false);
    rasterGroup->addCaption(tr("Page"), pageSpin_);
    rasterGroup->addWidget(pageSpin_);
    pageCountLabel_ = new QLabel(tr("/ 0"), rasterGroup);
    pageCountLabel_->setProperty("lxToolbarCaption", true);
    rasterGroup->addWidget(pageCountLabel_);
    // Changing the page re-renders; valueChanged fires on every spin click, and
    // renderCurrentPage() coalesces requests made while a render is running.
    connect(pageSpin_, &QSpinBox::valueChanged, this, [this](int value) {
        if (pageCount_ <= 0 || value - 1 == pageIndex_) return;
        pageIndex_ = value - 1;
        pendingResetView_ = true;
        renderCurrentPage();
        if (!imagesWholeDocumentScope_ && haveDocument()) startImageScan();
    });

    resolutionCombo_ = new QComboBox(rasterGroup);
    resolutionCombo_->setObjectName(QStringLiteral("rasterWidth"));
    resolutionCombo_->setAccessibleName(tr("Raster width"));
    resolutionCombo_->setToolTip(tr("Base rasterization width in pixels"));
    for (int px : {1600, 2400, 3200, 4096}) {
        resolutionCombo_->addItem(tr("%1 px").arg(px), px);
    }
    resolutionCombo_->setCurrentIndex(1);
    rasterGroup->addCaption(tr("Raster"), resolutionCombo_);
    rasterGroup->addWidget(resolutionCombo_);
    connect(resolutionCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        pendingResetView_ = false;
        renderCurrentPage();
    });

    // 6. Preflight profile: Profile selector + Edit profile action (always labelled)
    auto* profileGroup = addGroup(tr("Preflight profile"), QStringLiteral("toolbarGroupProfile"));
    profileCombo_ = new QComboBox(profileGroup);
    profileCombo_->setObjectName(QStringLiteral("profileCombo"));
    profileCombo_->setAccessibleName(tr("Preflight profile"));
    profileCombo_->setToolTip(tr("Active preflight profile"));
    for (const auto& profile : pdffix::builtInProfiles())
        profileCombo_->addItem(QString::fromStdString(profile.name), QString::fromStdString(profile.name));
    profileCombo_->insertSeparator(profileCombo_->count());
    profileCombo_->addItem(tr("Load profile..."), QStringLiteral("@load"));
    profileCombo_->addItem(tr("Save profile as..."), QStringLiteral("@save"));
    profileGroup->addCaption(tr("Profile"), profileCombo_);
    profileGroup->addWidget(profileCombo_);
    profileGroup->addAction(editProfileAction_);
    connect(profileCombo_, &QComboBox::currentIndexChanged, this, &MainWindow::selectProfile);

    // Load saved toolbar display mode (invalid/missing falls back safely to IconsAndText).
    {
        bool ok = false;
        const ToolbarDisplayMode savedMode = ToolbarGroup::toolbarModeFromString(
            QSettings().value(QString::fromLatin1(ToolbarGroup::kToolbarModeKey)).toString(), &ok);
        setToolbarDisplayMode(ok ? savedMode : ToolbarDisplayMode::IconsAndText, false);
    }

    // --- extracted tool panels (hosted in independent QDockWidgets below) -

    // Separations panel + overlays section (extracted components).
    separationsPanel_ = new librexpress::ui::SeparationsPanel(this);
    overlays_ = separationsPanel_->overlaysSection();
    for (int i = 0; i < 5; ++i) {
        boxChecks_[i] = overlays_->findChild<QCheckBox*>(
            QStringLiteral("box%1").arg(QStringList{"Media", "Crop", "Bleed", "Trim", "Art"}[i]));
    }
    safeCheck_ = overlays_->findChild<QCheckBox*>(QStringLiteral("safeMargin"));
    dielineCheck_ = overlays_->findChild<QCheckBox*>(QStringLiteral("dielineHighlight"));
    wireframeCheck_ = overlays_->findChild<QCheckBox*>(QStringLiteral("wireframe"));
    connect(separationsPanel_, &librexpress::ui::SeparationsPanel::visibilityToggled, this,
            &MainWindow::onPanelVisibilityToggled);
    connect(separationsPanel_, &librexpress::ui::SeparationsPanel::soloToggled, this,
            &MainWindow::onPanelSoloToggled);
    connect(separationsPanel_, &librexpress::ui::SeparationsPanel::showAllRequested, this,
            &MainWindow::onPanelShowAll);
    connect(separationsPanel_, &librexpress::ui::SeparationsPanel::hideAllRequested, this,
            &MainWindow::onPanelHideAll);
    connect(separationsPanel_, &librexpress::ui::SeparationsPanel::mergeInkRequested, this,
            &MainWindow::mergeInk);
    connect(overlays_, &librexpress::ui::OverlaysSection::overlayToggled, this,
            &MainWindow::refreshOverlays);
    connect(overlays_, &librexpress::ui::OverlaysSection::editPageBoxesRequested, this,
            &MainWindow::editPageBoxesRequested);
    connect(overlays_, &librexpress::ui::OverlaysSection::cropPagesRequested, this,
            &MainWindow::cropPagesRequested);
    separationsPanel_->setEmptyStateVisible(true);
    separationsPanel_->setActionsEnabled(false);

    // --- Preflight panel (extracted component) ---------------------------
    preflightPanel_ = new librexpress::ui::PreflightPanel(this);
    connect(&docWatcher_, &QFutureWatcher<std::vector<pdffix::PageReport>>::finished, this,
            [this]() { onDocumentCheckFinished(); });
    connect(preflightPanel_, &librexpress::ui::PreflightPanel::copyReportRequested, this,
            [this]() { copyReport(); });
    connect(preflightPanel_, &librexpress::ui::PreflightPanel::checkAllPagesRequested, this,
            [this]() { startDocumentCheck(); });
    connect(preflightPanel_, &librexpress::ui::PreflightPanel::pdfxCheckRequested, this,
            &MainWindow::startPdfxCheck);
    connect(preflightPanel_, &librexpress::ui::PreflightPanel::exportReportRequested, this,
            &MainWindow::exportReport);
    connect(preflightPanel_, &librexpress::ui::PreflightPanel::findingActivated, this,
            &MainWindow::onFindingActivatedIndex);
    // Only the limit the user edited is written to the profile (Phase 7.1 fix: the former handler
    // rewrote every limit, flattening independent colour / gray / 1-bit thresholds).
    connect(preflightPanel_, &librexpress::ui::PreflightPanel::limitEdited, this,
            [this](pdffix::PreflightLimitField field) {
                if (syncingProfileControls_) return;
                docReports_.clear();
                pdffix::applyLimitEdit(&activeProfile_.limits, field,
                                       preflightPanel_->limits().profileValue(field));
                fixupsSaved_ = false;  // the limits steer the fix-ups
                syncImagesThresholds();
                runPreflightChecks();
                updateObjectProperties();
            });
    connect(preflightPanel_, &librexpress::ui::PreflightPanel::tacHighlightChanged, this,
            [this]() { recomposite(); });

    // --- Objects panel (extracted component) -----------------------------
    objectsPanel_ = new librexpress::ui::ObjectsPanel(this);
    connect(objectsPanel_, &librexpress::ui::ObjectsPanel::colorActivated, this,
            &MainWindow::onColorActivatedIndex);
    connect(objectsPanel_, &librexpress::ui::ObjectsPanel::colorContextMenuRequested, this,
            &MainWindow::showColorsContextMenuAt);
    connect(objectsPanel_, &librexpress::ui::ObjectsPanel::selectSameFillRequested, this,
            [this]() { selectSame(pdffix::ColorRole::Fill); });
    connect(objectsPanel_, &librexpress::ui::ObjectsPanel::selectSameStrokeRequested, this,
            [this]() { selectSame(pdffix::ColorRole::Stroke); });
    connect(objectsPanel_, &librexpress::ui::ObjectsPanel::clearSelectionRequested, this,
            &MainWindow::clearSelection);
    // --- Fix-ups panel (extracted component) -----------------------------
    fixupsPanel_ = new librexpress::ui::FixupsPanel(this);
    auto invalidateFixupPreview = [this]() {
        fixupsSaved_ = false;  // a changed choice can be saved again
        if (!syncingProfileControls_) fixupsPanel_->clearReport();
        if (fixupsPanel_->fixupChecks().bleed || fixupsPanel_->spotMappingText().isEmpty()) {
            fixupsPanel_->setPendingPreviewIndicator(false);
        }
        schedulePreview();
    };
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::fixupCheckToggled, this,
            [this, invalidateFixupPreview]() {
                if (!syncingProfileControls_) {
                    const auto checks = fixupsPanel_->fixupChecks();
                    activeProfile_.fixups["hairline"] = checks.hairlines;
                    activeProfile_.fixups["black-text-overprint"] = checks.blackText;
                    activeProfile_.fixups["dieline-overprint"] = checks.dielines;
                    activeProfile_.fixups["spot-mapping"] = checks.spotMapping;
                }
                invalidateFixupPreview();
            });
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::spotMappingChanged, this,
            [this, invalidateFixupPreview]() {
                if (!syncingProfileControls_) {
                    bool valid = false;
                    const auto selection = currentFixupSelection(&valid);
                    if (valid) activeProfile_.spotMappings = selection.spotNames;
                }
                invalidateFixupPreview();
            });
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::bleedToggled, this,
            [this, invalidateFixupPreview]() {
                if (!syncingProfileControls_) {
                    activeProfile_.fixups["bleed"] = fixupsPanel_->fixupChecks().bleed;
                }
                invalidateFixupPreview();
            });
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::bleedModeChanged, this,
            [this, invalidateFixupPreview](int index) {
                if (syncingProfileControls_) return;
                const char* name = index == 1 ? "extend" : index == 2 ? "scale" : "mirror";
                activeProfile_.bleedMode = name;
                invalidateFixupPreview();
            });
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::previewAllPagesRequested, this,
            &MainWindow::previewDocumentFixups);
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::saveFixedPdfRequested, this,
            &MainWindow::saveDocumentFixups);
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::previewBleedInViewerRequested, this,
            &MainWindow::previewBleedInViewer);
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::copyReportRequested, this, [this]() {
        QGuiApplication::clipboard()->setText(fixupsPanel_->reportText());
    });
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::removeRuleRequested, this,
            &MainWindow::removeSelectedRule);
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::clearRulesRequested, this,
            &MainWindow::clearRules);
    connect(fixupsPanel_, &librexpress::ui::FixupsPanel::saveReplacementsRequested, this,
            &MainWindow::saveWithReplacements);
    // --- independent dockable tool panels ---------------------------------
    workspaceManager_ = new librexpress::ui::WorkspaceManager(this, this);

    auto makeToolDock = [&](const QString& objName, const QString& title, QWidget* contents,
                            const char* panelActionId, const QString& accDesc,
                            QKeySequence::StandardKey shortcutKey, QKeySequence customShortcut,
                            QAction** outAction) {
        auto* dock = new QDockWidget(title, this);
        dock->setObjectName(objName);
        dock->setWidget(contents);
        dock->setMinimumWidth(260);
        dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
        dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable |
                          QDockWidget::DockWidgetFloatable);
        addDockWidget(Qt::LeftDockWidgetArea, dock);
        toolDocks_.append(dock);
        workspaceManager_->registerDock(dock);

        QAction* action = reg({
            QLatin1String(panelActionId), tr("Show %1").arg(title).remove('&'), QString(),
            QString(), shortcutKey, accDesc, title,
            tr("Show or hide the %1 panel").arg(title),
            objName, true, true, true, false,
        });
        if (shortcutKey == QKeySequence::UnknownKey && !customShortcut.isEmpty()) {
            action->setShortcut(customShortcut);
        }
        connect(action, &QAction::toggled, dock, &QDockWidget::setVisible);
        connect(dock, &QDockWidget::visibilityChanged, this, [this, action](bool visible) {
            QSignalBlocker b(action);
            action->setChecked(visible);
        });
        *outAction = action;
        panelToggleActions_.append(action);
        return dock;
    };

    QKeySequence sepShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_1);
    QKeySequence objShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_2);
    QKeySequence preflightShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_3);
    QKeySequence fixupsShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_4);

    makeToolDock(QStringLiteral("dockSeparations"), tr("Separations"), separationsPanel_,
                 acts::kPanelsSeparations,
                 tr("Show or hide the Separations panel with page overlays"),
                 QKeySequence::UnknownKey, sepShortcut, &panelSeparationsAction_);
    makeToolDock(QStringLiteral("dockObjects"), tr("Objects"), objectsPanel_,
                 acts::kPanelsObjects, tr("Show or hide the Objects inspection panel"),
                 QKeySequence::UnknownKey, objShortcut, &panelObjectsAction_);
    makeToolDock(QStringLiteral("dockPreflight"), tr("Preflight"), preflightPanel_,
                 acts::kPanelsPreflight, tr("Show or hide the Preflight panel"),
                 QKeySequence::UnknownKey, preflightShortcut, &panelPreflightAction_);
    makeToolDock(QStringLiteral("dockFixups"), tr("Fix-ups"), fixupsPanel_,
                 acts::kPanelsFixups, tr("Show or hide the Fix-ups panel"),
                 QKeySequence::UnknownKey, fixupsShortcut, &panelFixupsAction_);

    // --- Images dock (Phase 7.6, decision D5: the independent fifth dock) -----------------
    imagesPanel_ = new librexpress::ui::ImagesPanel(this);
    QKeySequence imagesShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_5);
    makeToolDock(QStringLiteral("dockImages"), tr("Images"), imagesPanel_,
                 acts::kPanelsImages, tr("Show or hide the Images inspection panel"),
                 QKeySequence::UnknownKey, imagesShortcut, &panelImagesAction_);
    connect(imagesPanel_, &librexpress::ui::ImagesPanel::scopeChanged, this, [this](bool wholeDocument) {
        imagesWholeDocumentScope_ = wholeDocument;
        if (haveDocument()) startImageScan();
    });
    connect(imagesPanel_, &librexpress::ui::ImagesPanel::scanRequested, this, [this] {
        if (haveDocument()) startImageScan();
    });
    connect(imagesPanel_, &librexpress::ui::ImagesPanel::cancelRequested, this,
            [this]() { imageInventoryController_->cancel(); });
    connect(imagesPanel_, &librexpress::ui::ImagesPanel::placementActivated, this,
            [this](int pageIndex, int paintOrdinal) { activateImagePlacement(pageIndex, paintOrdinal, false); });
    connect(imagesPanel_, &librexpress::ui::ImagesPanel::placementRevealRequested, this,
            [this](int pageIndex, int paintOrdinal) { activateImagePlacement(pageIndex, paintOrdinal, false); });
    connect(imagesPanel_, &librexpress::ui::ImagesPanel::placementZoomRequested, this,
            [this](int pageIndex, int paintOrdinal) { activateImagePlacement(pageIndex, paintOrdinal, true); });
    connect(imageInventoryController_, &ImageInventoryController::progressUpdated, this,
            [this](pdffix::InventoryJobProgress progress) {
                imagesPanel_->setProgress(progress.pagesScanned, progress.total, progress.observations);
            });
    connect(imageInventoryController_, &ImageInventoryController::scanFinished, this,
            [this](bool accepted, const pdffix::InventoryJobResult& result) {
                if (!accepted) {
                    // A stale result never touches the panel: only the CURRENT request may report
                    // Superseded (i.e. its own cancellation/supersession), stale generations are
                    // silently dropped (the document they describe is gone).
                    imagesPanel_->setState(librexpress::ui::ImagesPanel::PanelState::Superseded);
                    return;
                }
                const bool isPreview = imageInventoryController_->acceptedVersion() == pdffix::DocumentVersion::Preview;
                const QString versionLabel = isPreview
                                                 ? tr("preview rev %1").arg(imageInventoryController_->acceptedPreviewRevision())
                                                 : tr("original document");
                const QString scope = imagesWholeDocumentScope_
                                          ? tr("All pages (%1)").arg(versionLabel)
                                          : tr("Current page %1 (%2)").arg(pageIndex_ + 1).arg(versionLabel);
                imagesPanel_->setInventory(result.inventory, scope);
                switch (result.status) {
                    case pdffix::InventoryStatus::Complete:
                    case pdffix::InventoryStatus::CompleteWithFailures:
                        imagesPanel_->setState(librexpress::ui::ImagesPanel::PanelState::Completed);
                        if (result.status == pdffix::InventoryStatus::CompleteWithFailures)
                            showStatusMessage(tr("Image inventory finished with page failures."), 6000);
                        break;
                    case pdffix::InventoryStatus::Cancelled:
                        imagesPanel_->setState(librexpress::ui::ImagesPanel::PanelState::Cancelled);
                        break;
                    default:
                        imagesPanel_->setState(librexpress::ui::ImagesPanel::PanelState::Failed);
                        break;
                }
                if (pendingCanvasSyncObjectId_ >= 0 && havePage_) {
                    const int syncObjId = pendingCanvasSyncObjectId_;
                    pendingCanvasSyncObjectId_ = -1;
                    if (const auto* obs = imagesPanel_->model()->observationForObject(pageIndex_, syncObjId)) {
                        imagesPanel_->selectPlacement(pageIndex_, obs->paintOrdinal);
                    }
                    updateImageHighlight();
                }
            });
    // --- Properties dock (OE-1A: read-only selected-object inspector) -----
    propertiesPanel_ = new librexpress::ui::ObjectPropertiesPanel(this);
    propertiesPanel_->setReplacementAction(actionRegistry_->action(acts::kEditReplaceColor));
    QKeySequence propertiesShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_6);
    makeToolDock(QStringLiteral("dockProperties"), tr("Properties"), propertiesPanel_,
                 acts::kPanelsProperties, tr("Show or hide the read-only Properties panel"),
                 QKeySequence::UnknownKey, propertiesShortcut, &panelPropertiesAction_);
    if (auto* propertiesDock = workspaceManager_->dock(QStringLiteral("dockProperties"))) {
        // Available but hidden until the user opens it (or the Inspect preset tabifies it).
        propertiesDock->hide();
        connect(propertiesDock, &QDockWidget::visibilityChanged, this,
                [this](bool visible) {
                    if (visible) updateObjectProperties();
                });
    }
    connect(propertiesPanel_, &librexpress::ui::ObjectPropertiesPanel::clearSelectionRequested,
            this, &MainWindow::clearSelection);

    // --- Compare dock: hidden until a comparison starts or the user opens it -----
    comparePanel_ = new librexpress::ui::ComparePanel(this);
    makeToolDock(QStringLiteral("dockCompare"), tr("Compare"), comparePanel_, acts::kPanelsCompare,
                 tr("Show or hide the panel that compares this PDF with a reference"),
                 QKeySequence::UnknownKey, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_7), &panelCompareAction_);
    workspaceManager_->dock(QStringLiteral("dockCompare"))->hide();
    connectComparePanel();

    // --- Barcodes dock: hidden until the user opens it ---------------------------
    barcodePanel_ = new librexpress::ui::BarcodePanel(this);
    makeToolDock(QStringLiteral("dockBarcodes"), tr("Barcodes"), barcodePanel_, acts::kPanelsBarcodes,
                 tr("Show or hide the panel that checks the barcodes of the page"),
                 QKeySequence::UnknownKey, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_8), &panelBarcodesAction_);
    workspaceManager_->dock(QStringLiteral("dockBarcodes"))->hide();
    connectBarcodePanel();
    if (panelsMenu_) {
        for (QAction* action : panelToggleActions_) {
            if (action) panelsMenu_->addAction(action);
        }
    }
    syncImagesThresholds();
    syncPanelActions();
    bindShortcuts();  // every action is registered by now

    // --- status bar (reusable StatusInfoBar + embedded ZoomControl) -----
    statusInfoBar_ = new librexpress::ui::StatusInfoBar(this);
    statusBar()->addPermanentWidget(statusInfoBar_, 1);
    usageSegment_ = new SegmentedControl(statusBar());
    usageSegment_->setObjectName(QStringLiteral("usageSegmentedControl"));
    usageSegment_->setAccessibleName(tr("Rendering usage"));
    usageSegment_->setCompact(true);
    usageSegment_->addSegment(
        tr("View"),
        tr("Display PDF content according to screen-viewing visibility."),
        tr("View visibility"));
    usageSegment_->addSegment(
        tr("Print"),
        tr("Display PDF content according to supported print visibility."),
        tr("Print visibility"));
    usageSegment_->setCurrentIndex(0);
    connect(usageSegment_, &SegmentedControl::currentIndexChanged, this, [this](int index) {
        setRenderUsage(index == 1 ? pdffix::RenderUsage::Print : pdffix::RenderUsage::View);
    });
    statusBar()->addPermanentWidget(usageSegment_, 0);
    if (auto* zc = statusInfoBar_->zoomControl()) {
        connect(zc, &librexpress::ui::ZoomControl::zoomOutRequested, view_, &PageView::zoomOut);
        connect(zc, &librexpress::ui::ZoomControl::zoomInRequested, view_, &PageView::zoomIn);
        connect(zc, &librexpress::ui::ZoomControl::zoomRequested, view_, &PageView::setZoom);
        connect(zc, &librexpress::ui::ZoomControl::fitToWindowRequested, view_,
                &PageView::fitToWindow);
        connect(zc, &librexpress::ui::ZoomControl::fitToWidthRequested, view_,
                &PageView::fitToWidth);
        connect(zc, &librexpress::ui::ZoomControl::actualSizeRequested, view_,
                &PageView::actualSize);
    }
    setReadout(tr("No document"));
    followShortcutsInWidgets();
    setDocumentActionsEnabled(false);  // no PDF yet; loadPath() enables them

    connect(view_, &PageView::emptyDoubleClicked, this, &MainWindow::chooseFile);
    if (auto* empty = view_->emptyState()) {
        empty->setOpenAction(openAction);
        empty->setRecentFiles(librexpress::ui::EmptyState::loadRecentFiles());
        connect(empty, &librexpress::ui::EmptyState::recentFileRequested, this,
                [this](const QString& path) {
                    if (!QFileInfo::exists(path)) {
                        librexpress::ui::EmptyState::removeRecentFile(path);
                        if (auto* e = view_->emptyState()) {
                            e->setRecentFiles(librexpress::ui::EmptyState::loadRecentFiles());
                        }
                        showStatusMessage(
                            tr("File no longer exists: %1").arg(QDir::toNativeSeparators(path)),
                            5000);
                        return;
                    }
                    openFiles({path});
                });
    }
    connect(view_, &PageView::hoverPoint, this, &MainWindow::onHoverPoint);
    connect(view_, &PageView::clickedPoint, this, &MainWindow::onClickedPoint);
    connect(view_, &PageView::zoomChanged, this, [this](double s) {
        zoomPercent_ = s * 100.0;
        updateZoomLabel();
    });

    // Tab order for primary workspace navigation: canvas -> page spin -> raster width -> profile.
    QWidget::setTabOrder(view_, pageSpin_);
    QWidget::setTabOrder(pageSpin_, resolutionCombo_);
    QWidget::setTabOrder(resolutionCombo_, profileCombo_);

    // Detail re-render: wait until zooming / panning has paused.
    detailTimer_.setSingleShot(true);
    detailTimer_.setInterval(300);
    connect(&detailTimer_, &QTimer::timeout, this, [this]() { startDetailRender(); });
    connect(view_, &PageView::viewChanged, this, [this]() { scheduleDetail(); });
    connect(&inkWatcher_, &QFutureWatcher<InkResult>::finished, this, [this]() { onInkMeasured(); });
    connect(&detailWatcher_, &QFutureWatcher<DetailResult>::finished, this, [this]() { onDetailFinished(); });
}

// ---------------------------------------------------------------------------
// Opening documents
// ---------------------------------------------------------------------------

void MainWindow::bindShortcuts() {
    auto& shortcuts = librexpress::ui::ShortcutManager::instance();
    const QStringList ids = actionRegistry_->allIds();
    for (const QString& id : ids) {
        QAction* action = actionRegistry_->action(id);
        // A key assigned by the user must work even for a command that is in no menu.
        addAction(action);
        shortcuts.registerCommand(
            id, action->property(librexpress::ui::ActionRegistry::kPropAccessibleName).toString(),
            action->shortcut());
        shortcuts.bindAction(id, action);
    }
}

void MainWindow::followShortcutsInWidgets() {
    using librexpress::ui::ActionRegistry;
    namespace acts = librexpress::ui::actions;
    const auto follow = [this](QWidget* widget, const char* id, const QString& text) {
        ActionRegistry::followShortcut(widget, actionRegistry_->action(QLatin1String(id)), text);
    };
    if (auto* zoom = statusInfoBar_->zoomControl()) {
        follow(zoom->zoomOutButton(), acts::kViewZoomOut, tr("Zoom out"));
        follow(zoom->zoomInButton(), acts::kViewZoomIn, tr("Zoom in"));
        follow(zoom->fitWindowButton(), acts::kViewFit, tr("Fit to window"));
        follow(zoom->actualSizeButton(), acts::kViewActual, tr("Actual pixels 1:1 raster scale"));
    }
    if (auto* objects = objectsPanel_) {
        follow(objects->sameFillButton(), acts::kSelectSameFill, tr("Select same fill color"));
        follow(objects->sameStrokeButton(), acts::kSelectSameStroke, tr("Select same stroke color"));
        follow(objects->clearSelectionButton(), acts::kSelectClear, tr("Clear selection"));
    }
}

QString MainWindow::previewBannerText() const {
    const QAction* toggle =
        actionRegistry_->action(QLatin1String(librexpress::ui::actions::kViewToggleBeforeAfter));
    const QString key = toggle ? toggle->shortcut().toString(QKeySequence::NativeText) : QString();
    return key.isEmpty() ? tr("PREVIEW - changes not saved")
                         : tr("PREVIEW - changes not saved (%1: original)").arg(key);
}

void MainWindow::chooseFile() {
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Open PDF"), QString(),
                                                            tr("PDF files (*.pdf);;All files (*)"));
    if (!paths.isEmpty()) openFiles(paths);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event) {
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls())
        if (url.isLocalFile()) paths << url.toLocalFile();
    if (!paths.isEmpty()) openFiles(paths);
}

void MainWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    if (!firstShowDone_) {
        firstShowDone_ = true;
        // Qt resolves tabified-dock visibility only once shown; make the first tool dock the
        // active tab deterministically, then sync the panel/workspace action states.
        if (!toolDocks_.isEmpty() && toolDocks_.first()) {
            toolDocks_.first()->show();
            toolDocks_.first()->raise();
        }
        if (workspaceManager_) workspaceManager_->ensureDocksAccessible();
    }
    syncPanelActions();
    syncWorkspaceMenuChecks();
}

void MainWindow::openPath(const QString& path) {
    if (busy_ || replaceBusy_ || docBusy_ || fixupBusy_) {
        showStatusMessage(tr("Wait for the current operation to finish."), 3000);
        return;
    }
    // M15: Open into a temporary engine first so a failed open leaves the
    // currently loaded document, engine_, and all UI panels completely intact.
    std::string error;
    if (!canOpen(path, &error)) {
        QMessageBox::warning(this, tr("Cannot open PDF"), QString::fromStdString(error));
        return;
    }
    loadPath(path);
}

bool MainWindow::canOpen(const QString& path, std::string* error) {
    pdffix::PdfSeparationEngine tempEngine;
    return tempEngine.loadDocument(path.toUtf8().toStdString(), error);
}

void MainWindow::loadPath(const QString& path, int keepPage) {
    const QFileInfo openedInfo(path);
    const qint64 openedSize = openedInfo.size();
    const QDateTime openedModified = openedInfo.lastModified();
    const auto sourceOps = pdffix::pexport::makeWinFileOps();
    pdffix::pexport::FileStat sourceStamp;
    const auto sourcePath = QFileInfo(path).absoluteFilePath().toUtf8().toStdString();
    const bool haveSourceStamp = sourceOps->stat(sourcePath, &sourceStamp).ok;

    std::string error;
    if (imageInventoryController_) imageInventoryController_->cancelAndWait();
    cancelInkMeasurement(true);
    if (!engine_.loadDocument(path.toUtf8().toStdString(), &error)) {
        QMessageBox::warning(this, tr("Cannot open PDF"), QString::fromStdString(error));
        return;
    }
    replacementSource_.reset();
    if (haveSourceStamp && pdffix::replacementSourceMatches(*sourceOps, sourcePath, sourceStamp))
        replacementSource_ = sourceStamp;

    inventoryGeneration_.bump();  // plan amendment 7: any running inventory scan is now stale
    if (imageInventoryController_) imageInventoryController_->clearCache();
    activeImageLocator_ = pdffix::PlacementLocator{};
    pendingImageLocator_ = pdffix::PlacementLocator{};
    pendingImageZoom_ = false;
    pendingCanvasSyncObjectId_ = -1;
    if (view_) view_->clearImageHighlights();
    pageImages_ = pdffix::PageImageScan{};
    observationDetail_ = pdffix::ImageDetail::None;
    const bool firstDocument = currentPath_.isEmpty();
    const bool sameDocument = !currentPath_.isEmpty() && QFileInfo(path) == QFileInfo(currentPath_);
    currentPath_ = QFileInfo(path).absoluteFilePath();
    if (sameDocument) markComparisonStale();
    else closeComparison();
    clearBarcodes();
    if (!sameDocument) barcodePanel_->clearExpected();
    openedSize_ = openedSize;
    openedModified_ = openedModified;
    librexpress::ui::EmptyState::recordRecentFile(path);
    if (auto* empty = view_->emptyState()) {
        empty->setRecentFiles(librexpress::ui::EmptyState::loadRecentFiles());
    }
    fixupsSaved_ = false;
    resetPreviewState();
    docReports_.clear();
    detailTimer_.stop();
    clearDetail();
    docReports_.clear();
    if (docTree_) docTree_->clear();
    if (docDialog_) docDialog_->hide();
    pendingSelectPage_ = -1;
    pendingSelect_.clear();
    rules_.clear();
    inkMerges_ = {};
    refreshRuleList();
    pageCount_ = engine_.pageCount();
    if (imageInventoryController_) imageInventoryController_->setPageCount(pageCount_);
    pageIndex_ = std::clamp(keepPage, 0, std::max(0, pageCount_ - 1));
    havePage_ = false;
    planeSignature_.clear();
    states_.clear();
    selected_.clear();
    primary_ = -1;
    propertyContext_ = {};
    if (propertiesPanel_) propertiesPanel_->clear();
    colorTable_.clear();
    if (objectsPanel_) {
        objectsPanel_->clear();
        objectsPanel_->setHasDocument(true);
    }
    findings_.clear();
    if (preflightPanel_) {
        preflightPanel_->clearFindings(librexpress::ui::PreflightPanel::State::NotChecked);
    }

    pageSpin_->blockSignals(true);
    pageSpin_->setRange(1, std::max(1, pageCount_));
    pageSpin_->setValue(pageIndex_ + 1);
    pageSpin_->setEnabled(pageCount_ > 1);
    pageSpin_->blockSignals(false);
    pageCountLabel_->setText(tr("/ %1").arg(pageCount_));

    if (imagesPanel_) {
        imagesPanel_->setHasDocument(true);
        syncImagesThresholds();
    }
    // Only once: a window keeps a document from here on, and Compare manages these afterwards.
    if (firstDocument) setDocumentActionsEnabled(true);
    updateViewTitle();
    pendingResetView_ = keepPage < 0;
    renderCurrentPage();
    startImageScan();
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

void MainWindow::renderCurrentPage() {
    if (pageCount_ <= 0) return;
    // No old scan data during an async render, also when this render has to queue behind another one.
    if (propertiesPanel_) propertiesPanel_->clear();
    cancelInkMeasurement(false);  // the engine is needed for the new page
    if (busy_) {
        pendingRender_ = true;  // run again (with the latest page / width) when this one ends
        return;
    }

    busy_ = true;
    objectScanBusy_ = true;
    pendingRender_ = false;
    showStatusMessage(tr("Rendering page %1...").arg(pageIndex_ + 1));
    setCursor(Qt::BusyCursor);

    const int pageIndex = pageIndex_;
    const auto renderContext = currentPropertyContext();
    const int width = resolutionCombo_->currentData().toInt();
    pdffix::PdfSeparationEngine* engine = activeEngine();
    const pdffix::ImageDetail detail = requiredImageDetail(activeProfile_);

    const pdffix::RenderUsage usage = viewerUsage_;
    watcher_.setFuture(QtConcurrent::run([engine, pageIndex, width, detail, renderContext, usage]() {
        RenderResult result;
        result.pageIndex = pageIndex;
        result.propertyContext = renderContext;
        result.detail = detail;
        result.ok = engine->extractPage(pageIndex, width, &result.page, &result.error, true, usage);
        if (result.ok) {
            // Object pass for hover / selection; a failure here does not discard the render.
            // The image rules' required detail level rides along (PageObjects are identical in
            // every mode; the observations feed the current-page preflight).
            pdffix::ScanOptions options;
            options.imageDetail = detail;
            options.qualifyCmykReplacementSample = renderContext.documentVersion == 0;
            options.usage = usage;
            result.objectsOk = engine->scanObjects(pageIndex, options, &result.objects,
                detail == pdffix::ImageDetail::None ? nullptr : &result.images, &result.objectsError);
            std::string ignored;
            result.geometryOk = engine->pageGeometry(pageIndex, &result.geometry, &ignored);
            if (usage == pdffix::RenderUsage::Print) {
                engine->detectUnsupportedVisibility(pageIndex, &result.visibilityWarnings, &ignored);
            }
        }
        return result;
    }));
}

void MainWindow::onRenderFinished() {
    busy_ = false;
    objectScanBusy_ = false;
    if (pendingPreviewClose_) closePreviewEngineSafely();
    unsetCursor();
    clearStatusMessage();

    RenderResult result = watcher_.future().takeResult();

    if (pendingRender_) {
        // The user changed page or resolution while this render ran; this result is stale.
        renderCurrentPage();
        return;
    }
    if (!(result.propertyContext == currentPropertyContext())) { renderCurrentPage(); return; }

    if (!result.ok) {
        QMessageBox::warning(this, tr("Cannot render page"),
                             QString::fromStdString(result.error));
        if (havePage_) runPreflightChecks();  // the previous page stays shown; finish its ink check
        return;
    }

    // Keep the selection when only the raster width changed (same page, same object order).
    const bool samePage = havePage_ && objects_.pageIndex == result.pageIndex && result.objectsOk &&
        propertyContext_.documentGeneration == result.propertyContext.documentGeneration &&
        propertyContext_.previewRevision == result.propertyContext.previewRevision &&
        propertyContext_.documentVersion == result.propertyContext.documentVersion;

    page_ = std::move(result.page);
    havePage_ = true;
    rebuildChannelTree();

    objects_ = result.objectsOk ? std::move(result.objects) : pdffix::PageObjects{};
    propertyContext_ = result.propertyContext;
    propertyContext_.scannerRevision = ++scannerRevision_;
    if (result.objectsOk && result.detail != pdffix::ImageDetail::None) {
        pageImages_ = std::move(result.images);
        observationDetail_ = result.detail;
    } else {
        pageImages_ = pdffix::PageImageScan{};
        observationDetail_ = pdffix::ImageDetail::None;
    }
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
    objectsPanel_->setHasDocument(true);
    rebuildColorTable();
    visibilityWarnings_ = result.visibilityWarnings;
    runPreflightChecks();
    const bool preserveResourceSelection =
        !syncingImagePanel_ && imagesPanel_ &&
        imagesPanel_->viewMode() == librexpress::ui::ImagesInventoryModel::ViewMode::Resources &&
        selected_.empty() && !pendingImageLocator_.isValid();
    if (preserveResourceSelection) syncingImagePanel_ = true;
    updateSelectionUi();
    if (preserveResourceSelection) syncingImagePanel_ = false;
    view_->setHoverRect(QRectF());
    objectsPanel_->setHoverText(QString());
    if (!result.objectsOk) {
        showStatusMessage(
            tr("Object scan failed (separations still work): %1")
                .arg(QString::fromStdString(result.objectsError)),
            8000);
    } else if (objects_.truncated) {
        showStatusMessage(tr("Page has too many objects; the object list is incomplete."), 8000);
    } else if (!visibilityWarnings_.empty()) {
        showStatusMessage(QString::fromStdString(visibilityWarnings_.front()), 8000);
    }

    if (statusInfoBar_) {
        statusInfoBar_->setDocumentInfo(QFileInfo(currentPath_).fileName(), pageIndex_ + 1,
                                        pageCount_, page_.pageWidthPt, page_.pageHeightPt);
    }

    const bool reset = pendingResetView_;
    pendingResetView_ = false;
    // A new base raster invalidates the engine's cached region raster.
    detailActive_ = false;
    detailPageIndex_ = -1;
    detailPage_ = pdffix::PageSeparation{};
    view_->clearDetail();
    updateZoomLabel();
    recomposite(reset);
    refreshOverlays();
    scheduleDetail();
    setReadout(tr("Move the mouse over the page to read ink values."));

    if (pendingImageLocator_.isValid()) {
        if (pendingImageLocator_.matchesContext(inventoryGeneration_.current(), activeDocumentVersion(),
                                                previewRevision_, viewerUsage_) &&
            pendingImageLocator_.pageIndex == result.pageIndex) {
            const pdffix::PlacementLocator loc = pendingImageLocator_;
            const bool zoom = pendingImageZoom_;
            pendingImageLocator_ = pdffix::PlacementLocator{};
            pendingImageZoom_ = false;
            applyImageLocator(loc, zoom);
        } else {
            pendingImageLocator_ = pdffix::PlacementLocator{};
            pendingImageZoom_ = false;
        }
    }
    syncComparison();
    syncBarcodes();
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
    applyInkRowsToPanel();
}

void MainWindow::applyInkRowsToPanel() {
    QVector<librexpress::ui::InkRowData> rows;
    rows.reserve(static_cast<int>(page_.planes.size()));
    for (size_t i = 0; i < page_.planes.size(); ++i) {
        const pdffix::InkPlane& plane = page_.planes[i];
        librexpress::ui::InkRowData row;
        row.name = QString::fromStdString(plane.name);
        row.coveragePercent = QStringLiteral("%1").arg(plane.coveragePercent, 0, 'f', 1);
        row.isSpot = plane.kind == pdffix::kInkSpot;
        row.visible = i < states_.size() && states_[i].visible;
        row.solo = i < states_.size() && states_[i].solo;
        pdffix::RgbF shown = plane.rgb;
        if (cmykDisplay_ && i < 4 && plane.kind != pdffix::kInkSpot) {
            float ink[4] = {0.f, 0.f, 0.f, 0.f};
            ink[i] = 1.f;  // the solid ink as the profile prints it
            float rgb[3];
            cmykDisplay_->toRgb(ink[0], ink[1], ink[2], ink[3], rgb);
            shown = pdffix::RgbF{rgb[0], rgb[1], rgb[2]};
        }
        QImage swatchImage(14, 14, QImage::Format_ARGB32_Premultiplied);
        swatchImage.fill(QColor::fromRgbF(shown.r, shown.g, shown.b));
        row.swatch = QPixmap::fromImage(swatchImage);
        rows.append(row);
    }
    separationsPanel_->setInks(rows);
    separationsPanel_->setEmptyStateVisible(page_.planes.empty());
    separationsPanel_->setActionsEnabled(!page_.planes.empty());
}

void MainWindow::onPanelVisibilityToggled(int row, bool visible) {
    if (row < 0 || row >= static_cast<int>(states_.size())) return;
    states_[static_cast<size_t>(row)].visible = visible;
    recomposite();
}

void MainWindow::onPanelSoloToggled(int row, bool solo) {
    if (row < 0 || row >= static_cast<int>(states_.size())) return;
    states_[static_cast<size_t>(row)].solo = solo;
    recomposite();
}

void MainWindow::onPanelShowAll() {
    for (auto& state : states_) state.visible = true;
    applyInkRowsToPanel();
    recomposite();
}

void MainWindow::onPanelHideAll() {
    for (auto& state : states_) state.visible = false;
    applyInkRowsToPanel();
    recomposite();
}

pdffix::CompositeOptions MainWindow::compositeOptions() const {
    pdffix::CompositeOptions options;
    options.tacThresholdPercent = static_cast<float>(preflightPanel_->tacThresholdPercent());
    options.highlightStrength = preflightPanel_->isTacHighlightEnabled() ? 0.85f : 0.f;
    options.cmykTransform = cmykDisplay_.get();
    return options;
}

void MainWindow::recomposite(bool resetView) {
    if (!havePage_ || busy_) return;

    const std::vector<pdffix::PlateStyle> styles = pdffix::makePlateStyles(page_, states_);

    const pdffix::CompositeOptions options = compositeOptions();
    if (referenceView_) referenceView_->recomposite();

    QImage image(page_.widthPx, page_.heightPx, QImage::Format_RGBA8888);
    if (image.isNull()) {
        QMessageBox::warning(this, tr("Out of memory"), tr("Cannot allocate the preview image."));
        return;
    }
    if (!pdffix::compositeRgba(page_, styles, options, image.bits(),
                               static_cast<size_t>(image.bytesPerLine()))) {
        showStatusMessage(tr("Compositing failed."), 5000);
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
    if (!statusInfoBar_) return;
    if (view_ && statusInfoBar_->zoomControl()) {
        statusInfoBar_->zoomControl()->setZoomScale(view_->zoom());
    }
    int ppi = 0;
    if (detailActive_ && detailRegionPt_.width() > 0.0 && detailPage_.widthPx > 0) {
        ppi = static_cast<int>(std::lround(detailPage_.widthPx / detailRegionPt_.width() * 72.0));
    }
    statusInfoBar_->setDetailPpi(ppi);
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

    const bool shown = detailActive_ && detailPageIndex_ == pageIndex_;
    const DetailNeed detail = detailNeed(*view_, page_, shown ? detailRegionPt_ : QRectF(), detailPage_.widthPx);
    if (detail.kind == DetailNeed::Kind::BaseIsEnough && detailActive_) {
        clearDetail();
        recomposite();
    }
    if (detail.kind != DetailNeed::Kind::Render) return;
    const QRectF region = detail.regionPt;
    const double scale = detail.scale;

    busy_ = true;
    detailBusy_ = true;
    setCursor(Qt::BusyCursor);
    showStatusMessage(tr("Rendering detail..."));

    const int pageIndex = pageIndex_;
    pdffix::PdfSeparationEngine* engine = activeEngine();
    const float x0 = static_cast<float>(region.left()), y0 = static_cast<float>(region.top());
    const float x1 = static_cast<float>(region.right()), y1 = static_cast<float>(region.bottom());
    const float sc = static_cast<float>(scale);

    const pdffix::RenderUsage usage = viewerUsage_;
    detailWatcher_.setFuture(QtConcurrent::run([engine, pageIndex, x0, y0, x1, y1, sc, usage]() {
        DetailResult result;
        result.pageIndex = pageIndex;
        result.usage = usage;
        result.regionPt = QRectF(QPointF(x0, y0), QPointF(x1, y1));
        result.ok = engine->extractRegion(pageIndex, x0, y0, x1, y1, sc, &result.page, &result.error, usage);
        return result;
    }));
}

void MainWindow::onDetailFinished() {
    busy_ = false;
    detailBusy_ = false;
    if (pendingPreviewClose_) closePreviewEngineSafely();
    unsetCursor();
    clearStatusMessage();
    DetailResult result = detailWatcher_.future().takeResult();

    if (pendingRender_) {  // the user changed page or width meanwhile
        renderCurrentPage();
        return;
    }
    if (!result.ok) {  // no automatic retry: it would fail again the same way
        showStatusMessage(tr("Detail render failed: %1").arg(QString::fromStdString(result.error)), 6000);
        return;
    }
    if (result.pageIndex != pageIndex_ || result.usage != viewerUsage_) {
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
    if (statusInfoBar_) statusInfoBar_->setReadout(text);
}

void MainWindow::showStatusMessage(const QString& text, int timeoutMs) {
    if (statusInfoBar_) statusInfoBar_->showMessage(text, timeoutMs);
}

void MainWindow::clearStatusMessage() {
    if (statusInfoBar_) statusInfoBar_->clearMessage();
}

void MainWindow::onHoverPoint(const QPointF& pos) {
    // A render holds the engine lock for its whole duration; never wait on it from the UI.
    if (!havePage_ || busy_) {
        view_->clearHoverCard();
        return;
    }
    if (!std::isfinite(pos.x()) || !std::isfinite(pos.y()) ||
        pos.x() < 0 || pos.y() < 0 || pos.x() >= page_.widthPx || pos.y() >= page_.heightPx) {
        view_->setHoverRect(QRectF());
        objectsPanel_->setHoverText(QString());
        setReadout(tr("Move the mouse over the page to read ink values."));
        view_->clearHoverCard();
        return;
    }
    const int hit = updateHoverObject(pos);

    // Position in page points from the top-left; the sharp detail raster is used when it covers the cursor.
    const double ptPerPx = page_.pageWidthPt / page_.widthPx;
    const double xPt = pos.x() * ptPerPx;
    const double yPt = pos.y() * ptPerPx;

    pdffix::InkSample sample;
    bool sampled = false;
    // H10: sampleInk does not take the engine mutex, so it never waits for an inventory scan.
    if (detailActive_ && detailPageIndex_ == pageIndex_ && detailRegionPt_.contains(QPointF(xPt, yPt)) &&
        detailRegionPt_.width() > 0.0 && detailRegionPt_.height() > 0.0) {
        const int rx = static_cast<int>(std::floor((xPt - detailRegionPt_.x()) * detailPage_.widthPx / detailRegionPt_.width()));
        const int ry = static_cast<int>(std::floor((yPt - detailRegionPt_.y()) * detailPage_.heightPx / detailRegionPt_.height()));
        sampled = activeEngine()->sampleInk(detailPage_, rx, ry, true, &sample);
    }
    if (!sampled) {
        sampled = activeEngine()->sampleInk(page_, static_cast<int>(std::floor(pos.x())),
                                            static_cast<int>(std::floor(pos.y())), false, &sample);
    }
    if (!sampled) {
        setReadout(tr("Ink sampling unavailable for the displayed raster."));
        view_->clearHoverCard();
        return;
    }

    // The status-bar read-out is "<position>    <inks>"; the hover card shows the same two strings.
    const QString positionText = positionReadout(QPointF(xPt, yPt));
    const QString inkText = inkReadout(page_, sample);
    setReadout(positionText + QStringLiteral("    ") + inkText);

    if (hit < 0) {
        view_->clearHoverCard();
        return;
    }
    librexpress::ui::HoverCardContent card = hoverCardFor(objects_.objects[static_cast<size_t>(hit)]);
    card.position = positionText;
    card.inks = inkText;
    view_->setHoverCardContent(card);
}

QString MainWindow::positionReadout(const QPointF& positionPt) {
    return QStringLiteral("x %1 mm  y %2 mm").arg(positionPt.x() * 25.4 / 72.0, 0, 'f', 1).arg(positionPt.y() * 25.4 / 72.0, 0, 'f', 1);
}

QString MainWindow::inkReadout(const pdffix::PageSeparation& page, const pdffix::InkSample& sample) {
    QStringList process;
    QStringList spots;
    const int count = std::min<int>(sample.channelCount, static_cast<int>(page.planes.size()));
    for (int i = 0; i < count; ++i) {
        const pdffix::InkPlane& plane = page.planes[static_cast<size_t>(i)];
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

    QString inkText = QStringLiteral("%1    TAC %2%")
                          .arg(process.join(QStringLiteral("  ")))
                          .arg(sample.tac, 0, 'f', 0);
    if (!spots.isEmpty()) {
        inkText += QStringLiteral("    |    ") + spots.join(QStringLiteral("   "));
    }
    return inkText;
}

// ---------------------------------------------------------------------------
// Objects: hover, selection, colors table
// ---------------------------------------------------------------------------

namespace {
double ptToMm(double pt) { return pt * 25.4 / 72.0; }
}  // namespace

float MainWindow::toleranceFraction() const {
    return static_cast<float>(preflightPanel_->colorTolerancePercent() / 100.0);
}

QRectF MainWindow::objectImageRect(const pdffix::PageObject& o) const {
    if (page_.pageWidthPt <= 0.f || page_.pageHeightPt <= 0.f) return QRectF();
    const double sx = static_cast<double>(page_.widthPx) / page_.pageWidthPt;
    const double sy = static_cast<double>(page_.heightPx) / page_.pageHeightPt;
    return QRectF(o.x0 * sx, o.y0 * sy, (o.x1 - o.x0) * sx, (o.y1 - o.y0) * sy);
}

librexpress::ui::HoverCardContent MainWindow::hoverCardFor(const pdffix::PageObject& o) {
    // Same strings as the "Under cursor" panel: both come from describeObjectParts().
    const pdffix::ObjectDescription d = pdffix::describeObjectParts(o);
    librexpress::ui::HoverCardContent card;
    card.header = QString::fromStdString(d.header);
    card.fill = QString::fromStdString(d.fill);
    card.stroke = QString::fromStdString(d.stroke);
    const auto swatch = [](const pdffix::ObjColor& c) {
        return c.present && c.hasRgb ? QColor::fromRgbF(c.rgb.r, c.rgb.g, c.rgb.b) : QColor();
    };
    card.fillSwatch = swatch(o.fill);
    card.strokeSwatch = swatch(o.stroke);
    card.overprint = d.overprint;
    return card;
}

int MainWindow::updateHoverObject(const QPointF& pos) {
    if (pos.x() < 0 || pos.y() < 0 || objects_.objects.empty() || page_.widthPx <= 0) {
        view_->setHoverRect(QRectF());
        objectsPanel_->setHoverText(QString());
        return -1;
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
        objectsPanel_->setHoverText(tr("(no object)"));
        return -1;
    }
    const pdffix::PageObject& o = objects_.objects[static_cast<size_t>(hit)];
    view_->setHoverRect(objectImageRect(o));
    objectsPanel_->setHoverText(QString::fromStdString(pdffix::describeObject(o)));
    return hit;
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
        showStatusMessage(tr("Click an object first."), 3000);
        return;
    }
    const pdffix::PageObject& ref = objects_.objects[static_cast<size_t>(primary_)];
    const pdffix::ObjColor& wanted = role == pdffix::ColorRole::Fill ? ref.fill : ref.stroke;
    if (!wanted.present) {
        showStatusMessage(role == pdffix::ColorRole::Fill
                                     ? tr("The selected object has no fill color.")
                                     : tr("The selected object has no stroke color."),
                                 4000);
        return;
    }
    selected_ = pdffix::selectSameColor(objects_, ref, role, toleranceFraction());
    showStatusMessage(tr("%1 objects with the same %2 color.")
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

void MainWindow::onColorActivatedIndex(int colorIndex) {
    if (colorIndex < 0 || static_cast<size_t>(colorIndex) >= colorTable_.size()) return;
    const pdffix::ColorUsage& usage = colorTable_[static_cast<size_t>(colorIndex)];

    selected_ = usage.fillIds;
    selected_.insert(selected_.end(), usage.strokeIds.begin(), usage.strokeIds.end());
    std::sort(selected_.begin(), selected_.end());
    selected_.erase(std::unique(selected_.begin(), selected_.end()), selected_.end());
    primary_ = selected_.empty() ? -1 : selected_.front();
    showStatusMessage(tr("%1 objects use this color.").arg(selected_.size()), 4000);
    updateSelectionUi();
}

pdffix::PreflightLimits MainWindow::currentLimits() const {
    return activeProfile_.limits;
}

bool MainWindow::inkCoverageEnabled(const pdffix::PreflightProfile& profile) {
    const auto it = profile.rules.find("tac");
    return it == profile.rules.end() || it->second.enabled;
}

pdffix::PropertyContext MainWindow::shownPageInkKey() const {
    pdffix::PropertyContext key = propertyContext_;
    key.scannerRevision = 0;  // rendering the same page at another width does not change its ink
    return key;
}

void MainWindow::startInkMeasurement() {
    if (objectScanBusy_) return;  // another page is being rendered; its completion runs the checks again
    const pdffix::PropertyContext key = shownPageInkKey();
    const bool preview = key.documentVersion == static_cast<int>(pdffix::DocumentVersion::Preview);
    if (key.documentGeneration != inventoryGeneration_.current() ||
        (preview && (!previewLoaded_ || key.previewRevision != previewRevision_)))
        return;  // the shown page's document is gone
    if (inkBusy_) {
        if (inkRunningKey_ == key && !inkCancel_) return;
        inkCancel_ = true;
        inkRestart_ = true;
        return;
    }
    inkBusy_ = true;
    inkRestart_ = false;
    inkCancel_ = false;
    inkRunningKey_ = key;
    pdffix::PdfSeparationEngine* engine = preview ? &previewEngine_ : &engine_;
    const std::atomic<bool>* cancel = &inkCancel_;
    const int pageIndex = objects_.pageIndex;
    const float width = objects_.pageWidthPt, height = objects_.pageHeightPt;
    const auto usage = static_cast<pdffix::RenderUsage>(key.renderUsage);
    inkWatcher_.setFuture(QtConcurrent::run([engine, cancel, key, pageIndex, width, height, usage]() {
        InkResult result;
        result.key = key;
        result.tac = pdffix::measurePageProcessTac(*engine, pageIndex, width, height, usage, cancel, &result.error);
        // Also when it finished: a request to stop means the document or page is changing.
        result.cancelled = cancel->load();
        return result;
    }));
}

void MainWindow::cancelInkMeasurement(bool wait) {
    inkRestart_ = false;
    if (!inkBusy_) return;
    inkCancel_ = true;
    if (wait) inkWatcher_.waitForFinished();
}

void MainWindow::cancelPreviewInkMeasurement() {
    // Before the preview file is closed or replaced. A measurement of the original goes on.
    if (inkRunningKey_.documentVersion == static_cast<int>(pdffix::DocumentVersion::Preview))
        cancelInkMeasurement(true);
}

void MainWindow::onInkMeasured() {
    inkBusy_ = false;
    InkResult result = inkWatcher_.future().takeResult();
    if (!result.cancelled && !inkCancel_ && havePage_ && result.key == shownPageInkKey()) {
        ink_ = std::move(result);
        haveInk_ = true;
        inkRestart_ = false;
        if (docBusy_) inkRefreshDeferred_ = true;  // the panel shows the all-pages progress
        else runPreflightChecks();
        return;
    }
    if (inkRestart_ && havePage_) startInkMeasurement();
}

std::vector<pdffix::PreflightFinding> MainWindow::currentPageReportFindings() const {
    std::vector<pdffix::PreflightFinding> findings = findings_;
    if (inkPending_)
        findings.push_back({pdffix::Severity::Warning, "incomplete-scan",
                            "Ink coverage was still being measured; small heavy-ink areas can be missing", {}});
    return findings;
}

void MainWindow::runPreflightChecks() {
    findings_.clear();
    inkPending_ = false;
    preflightPanel_->setInkCheckPending(false);
    if (!havePage_) {
        preflightPanel_->clearFindings(librexpress::ui::PreflightPanel::State::NoDocument);
        return;
    }
    if (objects_.objects.empty() && objects_.patternArtwork.empty()) {
        preflightPanel_->clearFindings(librexpress::ui::PreflightPanel::State::NoObjects);
        return;
    }
    // Phase 7.5 closure: keep the current-page evaluation on the SAME approved semantics as the
    // all-pages run. When the active profile's image rules need a richer observation level than
    // the stored page carries, refresh asynchronously (the render completion re-runs the checks);
    // never evaluate with stale-level data presented as current.
    const pdffix::ImageDetail required = requiredImageDetail(activeProfile_);
    if (required > observationDetail_) {
        renderCurrentPage();
        return;
    }
    // Until the background measurement is done, ink coverage comes from the displayed raster.
    const bool needsInk = inkCoverageEnabled(activeProfile_);
    const bool inkReady = needsInk && haveInk_ && ink_.key == shownPageInkKey();
    inkPending_ = needsInk && !inkReady;
    findings_ = pdffix::runPreflight(objects_, activeProfile_, haveGeometry_ ? &geometry_ : nullptr,
                                     havePage_ ? &page_ : nullptr,
                                     observationDetail_ >= pdffix::ImageDetail::Geometry ? &pageImages_ : nullptr,
                                     inkReady ? &ink_.tac : nullptr);
    if (inkReady && !ink_.tac.available)
        pdffix::addUnavailableFinding(&findings_, activeProfile_,
            "Rendered ink coverage could not be checked" + (ink_.error.empty() ? "" : ": " + ink_.error));
    if (!haveGeometry_)
        pdffix::addUnavailableFinding(&findings_, activeProfile_, pdffix::geometryUnavailableMessage({}));
    if (viewerUsage_ == pdffix::RenderUsage::Print) {
        for (const auto& w : visibilityWarnings_) {
            findings_.push_back(pdffix::PreflightFinding{
                pdffix::Severity::Error, "unsupported-print-visibility", w, {}});
        }
    }
    QVector<librexpress::ui::PreflightFindingRow> rows;
    rows.reserve(static_cast<int>(findings_.size()));
    for (const pdffix::PreflightFinding& f : findings_) {
        rows.append({f.severity, QString::fromStdString(f.message),
                     static_cast<int>(f.objectIds.size())});
    }
    preflightPanel_->setInkCheckPending(inkPending_);
    preflightPanel_->setFindings(objects_.pageIndex + 1, rows);
    if (inkPending_) startInkMeasurement();
}

pdffix::DocumentVersion MainWindow::activeDocumentVersion() const {
    return (showingPreview_ && previewLoaded_) ? pdffix::DocumentVersion::Preview
                                                : pdffix::DocumentVersion::Original;
}

void MainWindow::syncImagesThresholds() {
    if (!imagesPanel_) return;
    imagesPanel_->setThresholds(activeProfile_.limits.minColorImagePpi,
                                activeProfile_.limits.minGrayImagePpi,
                                activeProfile_.limits.minBitmapImagePpi);
}

void MainWindow::startImageScan() {
    if (!imageInventoryController_ || !haveDocument()) return;
    imageInventoryController_->setPageCount(pageCount_);
    imageInventoryController_->setSource(activeEngine(), activeDocumentVersion(), previewRevision_);
    if (imagesWholeDocumentScope_) {
        imagesPanel_->setState(librexpress::ui::ImagesPanel::PanelState::Scanning);
        imageInventoryController_->startDocumentScan();
    } else if (pageIndex_ >= 0 && pageIndex_ < pageCount_) {
        imagesPanel_->setState(librexpress::ui::ImagesPanel::PanelState::Scanning);
        imagesPanel_->setProgress(0, 1, 0);
        imageInventoryController_->startPageScan(pageIndex_);
    }
}

const pdffix::ImageObservation* MainWindow::findObservationForObject(int pageIndex, int objectId) const {
    if (imagesPanel_ && imagesPanel_->model()) {
        if (const auto* obs = imagesPanel_->model()->observationForObject(pageIndex, objectId)) {
            return obs;
        }
    }
    if (pageImages_.pageIndex == pageIndex) {
        for (const auto& obs : pageImages_.observations) {
            if (obs.objectId && *obs.objectId == objectId) return &obs;
        }
    }
    return nullptr;
}

QPolygonF MainWindow::observationHighlightPolygon(const pdffix::ImageObservation* obs,
                                                  const pdffix::PageObject* fallbackObj,
                                                  bool* approximateOut) const {
    if (approximateOut) *approximateOut = true;
    if (!havePage_ || page_.pageWidthPt <= 0.f || page_.pageHeightPt <= 0.f) return {};
    const double sx = static_cast<double>(page_.widthPx) / page_.pageWidthPt;
    const double sy = static_cast<double>(page_.heightPx) / page_.pageHeightPt;
    if (obs && obs->placement.geometry.corners[0] && obs->placement.geometry.corners[1] &&
        obs->placement.geometry.corners[2] && obs->placement.geometry.corners[3]) {
        QPolygonF poly;
        for (int i = 0; i < 4; ++i) {
            const auto& c = *obs->placement.geometry.corners[i];
            poly << QPointF(c.x * sx, c.y * sy);
        }
        if (approximateOut) *approximateOut = false;
        return poly;
    }
    if (fallbackObj) {
        const QRectF r = objectImageRect(*fallbackObj);
        return QPolygonF(r);
    }
    return {};
}

void MainWindow::updateImageHighlight() {
    if (!view_) return;
    if (!havePage_ || primary_ < 0 || primary_ >= static_cast<int>(objects_.objects.size())) {
        view_->clearImageHighlights();
        return;
    }
    const pdffix::PageObject& obj = objects_.objects[static_cast<size_t>(primary_)];
    if (obj.kind != pdffix::ObjKind::Image && obj.kind != pdffix::ObjKind::ImageMask) {
        view_->clearImageHighlights();
        return;
    }
    const pdffix::ImageObservation* obs = nullptr;
    if (activeImageLocator_.matchesContext(inventoryGeneration_.current(), activeDocumentVersion(),
                                           previewRevision_, viewerUsage_) &&
        activeImageLocator_.pageIndex == pageIndex_ &&
        activeImageLocator_.objectId && *activeImageLocator_.objectId == primary_ &&
        imagesPanel_ && imagesPanel_->model()) {
        obs = imagesPanel_->model()->observationFor(activeImageLocator_.pageIndex, activeImageLocator_.paintOrdinal);
    }
    if (!obs) {
        obs = findObservationForObject(pageIndex_, primary_);
    }
    bool approx = true;
    const QPolygonF poly = observationHighlightPolygon(obs, &obj, &approx);
    if (poly.isEmpty()) {
        view_->clearImageHighlights();
        return;
    }
    view_->setImageHighlights({PageView::ImageHighlight{poly, approx}});
}

void MainWindow::activateImagePlacement(int pageIndex, int paintOrdinal, bool zoomToImage) {
    if (!haveDocument() || pageIndex < 0 || pageIndex >= pageCount_ || !imagesPanel_) return;
    const pdffix::ImageObservation* obs = imagesPanel_->model()->observationFor(pageIndex, paintOrdinal);
    if (!obs) {
        showStatusMessage(tr("Selected image placement is no longer in the current inventory."), 4000);
        return;
    }
    if (obs->disposition != pdffix::ObservationDisposition::Selectable || !obs->objectId) {
        // Non-selectable observation: never invent a PageObject id or hit-test rectangle.
        selected_.clear();
        primary_ = -1;
        activeImageLocator_ = pdffix::PlacementLocator{};
        pendingImageLocator_ = pdffix::PlacementLocator{};
        pendingImageZoom_ = false;
        if (view_) view_->clearImageHighlights();
        syncingImagePanel_ = true;
        updateSelectionUi();
        syncingImagePanel_ = false;
        if (pageIndex != pageIndex_ && !busy_) {
            pageSpin_->setValue(pageIndex + 1);
        }
        showStatusMessage(tr("Observation on page %1 (#%2) is not a selectable page object (%3).")
                              .arg(pageIndex + 1)
                              .arg(paintOrdinal)
                              .arg(QString::fromLatin1(pdffix::dispositionName(obs->disposition))),
                          5000);
        return;
    }

    pdffix::PlacementLocator locator;
    locator.generation = inventoryGeneration_.current();
    locator.version = activeDocumentVersion();
    locator.previewRevision = previewRevision_;
    locator.usage = viewerUsage_;
    locator.pageIndex = pageIndex;
    locator.paintOrdinal = paintOrdinal;
    locator.resourceKey = obs->resourceKey;
    locator.objectId = obs->objectId;

    if (pageIndex == pageIndex_ && havePage_ && objects_.pageIndex == pageIndex && !busy_) {
        applyImageLocator(locator, zoomToImage);
        return;
    }

    pendingImageLocator_ = locator;
    pendingImageZoom_ = zoomToImage;
    pendingSelectPage_ = pageIndex;
    pendingSelect_ = {*obs->objectId};
    if (pageIndex != pageIndex_) {
        pageSpin_->setValue(pageIndex + 1);
    } else if (!busy_) {
        renderCurrentPage();
    }
}

void MainWindow::applyImageLocator(const pdffix::PlacementLocator& locator, bool zoomToImage) {
    if (!locator.matchesContext(inventoryGeneration_.current(), activeDocumentVersion(),
                                previewRevision_, viewerUsage_)) {
        return;
    }
    if (!havePage_ || objects_.pageIndex != locator.pageIndex || !locator.objectId) return;
    const int objId = *locator.objectId;
    if (objId < 0 || objId >= static_cast<int>(objects_.objects.size())) return;

    const pdffix::PageObject& obj = objects_.objects[static_cast<size_t>(objId)];
    if (obj.kind != pdffix::ObjKind::Image && obj.kind != pdffix::ObjKind::ImageMask) return;

    activeImageLocator_ = locator;
    selected_.assign(1, objId);
    primary_ = objId;

    syncingImagePanel_ = true;
    updateSelectionUi();
    if (imagesPanel_) {
        imagesPanel_->selectPlacement(locator.pageIndex, locator.paintOrdinal);
    }
    syncingImagePanel_ = false;

    const pdffix::ImageObservation* obs =
        imagesPanel_ ? imagesPanel_->model()->observationFor(locator.pageIndex, locator.paintOrdinal) : nullptr;
    bool approx = true;
    const QPolygonF poly = observationHighlightPolygon(obs, &obj, &approx);
    const QRectF targetRect = poly.isEmpty() ? objectImageRect(obj) : poly.boundingRect();
    if (view_ && targetRect.isValid()) {
        if (zoomToImage) view_->zoomToImageRect(targetRect);
        else view_->ensureImageRectVisible(targetRect);
    }
}

void MainWindow::setDocumentActionsEnabled(bool enabled) {
    namespace acts = librexpress::ui::actions;
    // After, Show reference and the difference commands have their own conditions.
    static constexpr const char* kDocumentActions[] = {
        acts::kFileSave, acts::kFilePrint, acts::kFileExportForPrint, acts::kFileStepRepeat, acts::kFileImposition,
        acts::kFileGangLabels, acts::kFileWhitePlate, acts::kFileTrapping, acts::kFileCropPages,
        acts::kViewFit, acts::kViewFitWidth, acts::kViewActual, acts::kViewZoomIn, acts::kViewZoomOut,
        acts::kViewBefore, acts::kViewToggleBeforeAfter, acts::kViewCompare,
        acts::kSelectSameFill, acts::kSelectSameStroke, acts::kSelectClear,
        acts::kEditReplaceColor, acts::kEditConvertSpots, acts::kEditTextToOutlines,
        acts::kEditSaveReplacements,
    };
    for (const char* id : kDocumentActions)
        if (QAction* action = actionRegistry_->action(QLatin1String(id))) action->setEnabled(enabled);
    if (statusInfoBar_ && statusInfoBar_->zoomControl()) statusInfoBar_->zoomControl()->setEnabled(enabled);
}

bool MainWindow::haveDocument() const {
    return pageCount_ > 0 && !currentPath_.isEmpty();
}

void MainWindow::exportForPrint() {
    if (exportDialog_) {
        exportDialog_->raise();
        exportDialog_->activateWindow();
        return;
    }
    if (busy_ || replaceBusy_ || docBusy_ || !haveDocument()) {
        showStatusMessage(tr("Wait for document processing to finish before exporting."), 3500);
        return;
    }
    librexpress::ui::ExportForPrintDialog::Sources sources;
    sources.original.kind = pdffix::pexport::SourceKind::OriginalPdf;
    sources.original.path = currentPath_.toUtf8().toStdString();
    sources.original.generation = inventoryGeneration_.current();
    sources.previewAvailable = previewLoaded_ && !previewStale_ && !previewPath_.isEmpty();
    if (sources.previewAvailable) {
        sources.acceptedPreview.kind = pdffix::pexport::SourceKind::AcceptedAfterPreview;
        sources.acceptedPreview.path = previewPath_.toUtf8().toStdString();
        sources.acceptedPreview.generation = inventoryGeneration_.current();
        sources.acceptedPreview.previewRevision = previewRevision_;
    }
    sources.currentPageIndex = pageIndex_;
    auto* dialog = new librexpress::ui::ExportForPrintDialog(sources, &inventoryGeneration_, this);
    exportDialog_ = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    std::vector<pdffix::pexport::InkIdentity> visibleInks;
    const size_t count = std::min(page_.planes.size(), states_.size());
    for (size_t i = 0; i < count; ++i) {
        if (!states_[i].visible) continue;
        const auto& plane = page_.planes[i];
        switch (plane.kind) {
            case pdffix::kInkCyan:
                visibleInks.push_back(pdffix::pexport::makeProcessInk(pdffix::pexport::ProcessChannel::Cyan));
                break;
            case pdffix::kInkMagenta:
                visibleInks.push_back(pdffix::pexport::makeProcessInk(pdffix::pexport::ProcessChannel::Magenta));
                break;
            case pdffix::kInkYellow:
                visibleInks.push_back(pdffix::pexport::makeProcessInk(pdffix::pexport::ProcessChannel::Yellow));
                break;
            case pdffix::kInkBlack:
                visibleInks.push_back(pdffix::pexport::makeProcessInk(pdffix::pexport::ProcessChannel::Black));
                break;
            case pdffix::kInkSpot:
                visibleInks.push_back(pdffix::pexport::makeSpotInk(plane.name));
                break;
        }
    }
    dialog->setVisibleViewerInks(visibleInks);
    dialog->setModal(false);
    dialog->show();
    dialog->raise();
}

pdffix::ImageDetail MainWindow::requiredImageDetail(const pdffix::PreflightProfile& profile) {
    // Mirrors the selection in pdffix::preflightDocument: Metadata when the mask rule needs
    // declared mask dimensions, Geometry when any resolution/shape rule needs placement
    // observations, otherwise the plain object scan.
    const auto enabled = [&](const char* code) {
        const auto it = profile.rules.find(code);
        return it == profile.rules.end() || it->second.enabled;
    };
    if (enabled("image-mask-low-res")) return pdffix::ImageDetail::Metadata;
    if (enabled("low-res-image") || enabled("low-res-image-gray") || enabled("low-res-image-bitmap") ||
        enabled("image-nonuniform-scale"))
        return pdffix::ImageDetail::Geometry;
    return pdffix::ImageDetail::None;
}

void MainWindow::applyProfileToControls() {
    syncingProfileControls_ = true;
    const auto& limits = activeProfile_.limits;
    librexpress::ui::PreflightPanel::LimitsData limData;
    limData.maxTacPercent = limits.maxTacPercent;
    limData.minLineWidthPt = limits.minLineWidthPt;
    limData.minColorImagePpi = static_cast<int>(std::lround(limits.minColorImagePpi));
    limData.minGrayImagePpi = static_cast<int>(std::lround(limits.minGrayImagePpi));
    limData.minBitmapImagePpi = static_cast<int>(std::lround(limits.minBitmapImagePpi));
    limData.minBleedMm = limits.minBleedPt * 25.4 / 72.0;
    limData.flagRgb = limits.flagRgb;
    preflightPanel_->setLimits(limData);
    librexpress::ui::FixupsPanel::FixupCheckState checks;
    checks.hairlines = activeProfile_.fixups["hairline"];
    checks.blackText = activeProfile_.fixups["black-text-overprint"];
    checks.dielines = activeProfile_.fixups["dieline-overprint"];
    checks.spotMapping = activeProfile_.fixups["spot-mapping"];
    checks.bleed = activeProfile_.fixups["bleed"];
    fixupsPanel_->setFixupChecks(checks);
    pdffix::BleedMode bleedMode = pdffix::BleedMode::Mirror;
    if (!pdffix::bleedModeFromName(activeProfile_.bleedMode, &bleedMode))
        bleedMode = pdffix::BleedMode::Mirror;
    fixupsPanel_->setBleedModeIndex(bleedMode == pdffix::BleedMode::ExtendEdges ? 1
                                    : bleedMode == pdffix::BleedMode::ScaleArtwork ? 2 : 0);
    updateBleedAmountLabel();
    QStringList mappings;
    for (const auto& [source, destination] : activeProfile_.spotMappings)
        mappings << QString::fromStdString(source) + QStringLiteral(" = ") +
                    QString::fromStdString(destination);
    fixupsPanel_->setSpotMappingText(mappings.join('\n'));
    fixupsPanel_->clearReport();
    syncingProfileControls_ = false;
    docReports_.clear();
    syncImagesThresholds();
    runPreflightChecks();
    updateObjectProperties();
    refreshOverlays();
    schedulePreview();
}

void MainWindow::refreshOverlays() {
    if (!view_ || !havePage_ || !page_.pageWidthPt || !page_.pageHeightPt) return;
    const double sx = static_cast<double>(page_.widthPx) / page_.pageWidthPt;
    const double sy = static_cast<double>(page_.heightPx) / page_.pageHeightPt;
    auto imageRect = [&](const float* box) {
        return QRectF(box[0] * sx, box[1] * sy,
                      (box[2] - box[0]) * sx, (box[3] - box[1]) * sy);
    };
    QList<PageView::OverlayRect> overlays;
    if (haveGeometry_ && geometry_.available) {
        const float* boxes[5] = {geometry_.media, geometry_.crop, geometry_.bleed,
                                 geometry_.trim, geometry_.art};
        const bool present[5] = {true, true, geometry_.hasBleed, geometry_.hasTrim, geometry_.hasArt};
        namespace oc = librexpress::ui::overlay_colors;
        const QColor colors[5] = {oc::kMediaBox, oc::kCropBox, oc::kBleedBox,
                                  oc::kTrimBox, oc::kArtBox};
        const QString labels[5] = {tr("Media"), tr("Crop"), tr("Bleed"), tr("Trim"), tr("Art")};
        for (int i = 0; i < 5; ++i) {
            if (present[i] && boxChecks_[i] && boxChecks_[i]->isChecked())
                overlays.append({imageRect(boxes[i]), colors[i], labels[i], Qt::SolidLine});
        }
        if (safeCheck_ && safeCheck_->isChecked() && geometry_.hasTrim) {
            const float d = activeProfile_.limits.minSafeMarginPt;
            float safe[4] = {};
            if (pdffix::insetPageBox(geometry_.trim, d, safe))
                overlays.append({imageRect(safe), oc::kSafeMargin, tr("Safe margin"), Qt::DashLine});
        }
    }
    if (dielineCheck_ && dielineCheck_->isChecked()) {
        auto normalize = [](const std::string& text) {
            std::string key;
            for (unsigned char c : text)
                if (std::isalnum(c)) key.push_back(static_cast<char>(std::toupper(c)));
            return key;
        };
        for (const auto& object : objects_.objects) {
            bool match = false;
            for (const auto* ink : {&object.fill, &object.stroke}) {
                if (!ink->present || (ink->kind != pdffix::ColorSpaceKind::Separation &&
                                      ink->kind != pdffix::ColorSpaceKind::DeviceN)) continue;
                for (const auto& colorant : ink->colorants)
                    for (const auto& name : activeProfile_.dielineSpotNames)
                        if (normalize(colorant) == normalize(name)) match = true;
            }
            if (match) {
                const float rect[4] = {object.x0, object.y0, object.x1, object.y1};
                overlays.append({imageRect(rect), librexpress::ui::overlay_colors::kTechnicalSpot,
                                 tr("Technical spot"), Qt::DashLine});
            }
        }
    }
    overlays += compareOverlays();
    overlays += barcodeOverlays();
    view_->setOverlays(overlays);
    QList<PageView::Outline> outlines;
    if (wireframeCheck_ && wireframeCheck_->isChecked()) {
        for (const auto& object : objects_.objects) {
            if (object.kind == pdffix::ObjKind::Image || object.kind == pdffix::ObjKind::ImageMask)
                continue;
            QPainterPath path;
            if (object.kind == pdffix::ObjKind::Path && !object.polys.empty()) {
                for (const auto& line : object.polys) {
                    if (line.pts.empty()) continue;
                    path.moveTo(line.pts[0].x * sx, line.pts[0].y * sy);
                    for (size_t i = 1; i < line.pts.size(); ++i)
                        path.lineTo(line.pts[i].x * sx, line.pts[i].y * sy);
                    if (line.closed) path.closeSubpath();
                }
            } else {
                const float bounds[4] = {object.x0, object.y0, object.x1, object.y1};
                path.addRect(imageRect(bounds));
            }
            namespace oc = librexpress::ui::overlay_colors;
            const QColor color = object.kind == pdffix::ObjKind::Text ? oc::kWireframeText
                                 : object.kind == pdffix::ObjKind::Shading ? oc::kWireframeShading
                                 : oc::kWireframePath;
            outlines.append({path, color});
        }
    }
    view_->setWireframe(wireframeCheck_ && wireframeCheck_->isChecked(), outlines);
}

void MainWindow::editPageBoxesRequested() { editPageBoxes(); }

void MainWindow::editPageBoxes() {
    if (referenceInTheWay()) return;
    if (busy_ || replaceBusy_ || docBusy_ || fixupBusy_ || !havePage_ || !haveGeometry_ || !geometry_.available) {
        showStatusMessage(tr("Wait for the PDF page and its boxes to load."), 4000);
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Edit page boxes - page %1").arg(pageIndex_ + 1));
    auto* layout = new QVBoxLayout(&dialog);
    auto* instructions = new QLabel(
        tr("Millimetres from the rotated CropBox's top-left (X right, Y down). "
           "Only checked boxes are written."), &dialog);
    instructions->setWordWrap(true);
    layout->addWidget(instructions);
    struct Editor {
        QCheckBox* enabled;
        QDoubleSpinBox* values[4];
    };
    Editor editors[3] = {};
    const float* source[3] = {geometry_.trim, geometry_.bleed, geometry_.art};
    const bool present[3] = {geometry_.hasTrim, geometry_.hasBleed, geometry_.hasArt};
    const QString labels[3] = {tr("TrimBox"), tr("BleedBox"), tr("ArtBox")};
    const QString coords[4] = {tr("Left"), tr("Top"), tr("Right"), tr("Bottom")};
    for (int box = 0; box < 3; ++box) {
        auto* row = new QHBoxLayout();
        editors[box].enabled = new QCheckBox(labels[box], &dialog);
        editors[box].enabled->setChecked(present[box]);
        row->addWidget(editors[box].enabled);
        for (int coordinate = 0; coordinate < 4; ++coordinate) {
            auto* spin = new QDoubleSpinBox(&dialog);
            spin->setRange(-10000, 10000);
            spin->setDecimals(3);
            spin->setSuffix(tr(" mm"));
            spin->setToolTip(coords[coordinate]);
            const float fallback = coordinate == 0 || coordinate == 1 ? 0.f
                                   : coordinate == 2 ? geometry_.cropWidthPt : geometry_.cropHeightPt;
            const float value = present[box] ? source[box][coordinate] :
                                geometry_.hasTrim ? geometry_.trim[coordinate] : fallback;
            spin->setValue(value * 25.4 / 72.0);
            editors[box].values[coordinate] = spin;
            row->addWidget(new QLabel(coords[coordinate], &dialog));
            row->addWidget(spin, 1);
        }
        layout->addLayout(row);
    }
    auto* helper = new QHBoxLayout();
    auto* distance = new QDoubleSpinBox(&dialog);
    distance->setRange(0, 100);
    distance->setDecimals(2);
    distance->setValue(3);
    distance->setSuffix(tr(" mm"));
    auto* calculate = new QPushButton(tr("BleedBox = TrimBox + N mm"), &dialog);
    helper->addWidget(calculate);
    helper->addWidget(distance);
    layout->addLayout(helper);
    connect(calculate, &QPushButton::clicked, &dialog, [&]() {
        editors[1].enabled->setChecked(true);
        for (int c = 0; c < 4; ++c)
            editors[1].values[c]->setValue(editors[0].values[c]->value() +
                                           ((c < 2) ? -distance->value() : distance->value()));
    });
    QRadioButton* updateThisFile = addSaveTargetChoice(&dialog, layout);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;
    pdffix::BoxChange change;
    change.pageIndex = pageIndex_;
    change.setTrim = editors[0].enabled->isChecked();
    change.setBleed = editors[1].enabled->isChecked();
    change.setArt = editors[2].enabled->isChecked();
    if (!change.setTrim && !change.setBleed && !change.setArt) {
        QMessageBox::warning(this, tr("No changes"), tr("Select at least one box to save."));
        return;
    }
    float* target[3] = {change.trim, change.bleed, change.art};
    for (int box = 0; box < 3; ++box)
        for (int c = 0; c < 4; ++c)
            target[box][c] = static_cast<float>(editors[box].values[c]->value() * 72.0 / 25.4);
    if ((change.setTrim && !pdffix::validPageBox(change.trim)) ||
        (change.setBleed && !pdffix::validPageBox(change.bleed)) ||
        (change.setArt && !pdffix::validPageBox(change.art))) {
        QMessageBox::warning(this, tr("Invalid box"), tr("Right must exceed Left and Bottom must exceed Top."));
        return;
    }
    if (updateThisFile->isChecked()) {
        InPlaceJob job;
        job.changes << tr("Page boxes of page %1").arg(pageIndex_ + 1);
        job.write = [change](const std::string& input, const QString& folder, const pdffix::CancellationToken& cancel) {
            InPlaceResult result;
            result.staged = QDir(folder).filePath(QStringLiteral("boxes.pdf"));
            result.ok = pdffix::writePageBoxes(input, result.staged.toUtf8().toStdString(), {change}, cancel,
                                               nullptr, nullptr, nullptr, &result.error);
            return result;
        };
        startInPlaceSave(std::move(job));
        return;
    }
    const QString output = QFileDialog::getSaveFileName(
        this, tr("Save edited page boxes as a new PDF"),
        QDir(QFileInfo(currentPath_).absolutePath()).filePath(
            QFileInfo(currentPath_).completeBaseName() + QStringLiteral("_boxes.pdf")),
        tr("PDF files (*.pdf)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (output.isEmpty()) return;
    if (QFileInfo::exists(output)) {
        QMessageBox::warning(this, tr("Output exists"), tr("Choose a new filename; existing files cannot be replaced."));
        return;
    }
    // M16: Execute page-box rewrite off the GUI thread.
    fixupBusy_ = true;
    const std::string inPath = currentPath_.toUtf8().toStdString();
    const std::string outPath = output.toUtf8().toStdString();
    setCursor(Qt::WaitCursor);
    showStatusMessage(tr("Saving edited page boxes..."), 0);
    fixupWatcher_.setFuture(QtConcurrent::run([inPath, outPath, change, output]() {
        FixupTaskResult res;
        res.kind = FixupTaskResult::Kind::WriteBoxes;
        res.outPath = output;
        res.ok = pdffix::writePageBoxes(inPath, outPath, {change}, &res.error);
        return res;
    }));
}

void MainWindow::selectProfile(int index) {
    if (index < 0) return;
    const QString data = profileCombo_->itemData(index).toString();
    if (data == QStringLiteral("@load")) {
        const QSignalBlocker blocker(profileCombo_);
        const int restore = activeProfilePath_.isEmpty() ? profileCombo_->findText(QString::fromStdString(activeProfile_.name))
                                                         : profileCombo_->findData(activeProfilePath_);
        if (restore >= 0) profileCombo_->setCurrentIndex(restore);
        loadProfileFromFile();
        return;
    }
    if (data == QStringLiteral("@save")) {
        const QSignalBlocker blocker(profileCombo_);
        const int restore = activeProfilePath_.isEmpty() ? profileCombo_->findText(QString::fromStdString(activeProfile_.name))
                                                         : profileCombo_->findData(activeProfilePath_);
        if (restore >= 0) profileCombo_->setCurrentIndex(restore);
        saveProfileAs();
        return;
    }
    if (index < 3) {
        const auto profiles = pdffix::builtInProfiles();
        activeProfile_ = profiles[static_cast<size_t>(index)];
        activeProfilePath_.clear();
        applyProfileToControls();
        return;
    }
    if (data.isEmpty()) return;
    std::string error;
    pdffix::PreflightProfile loaded;
    if (!pdffix::loadPreflightProfile(data.toUtf8().toStdString(), &loaded, &error)) {
        QMessageBox::warning(this, tr("Load profile failed"), QString::fromStdString(error));
        return;
    }
    activeProfile_ = std::move(loaded);
    activeProfilePath_ = data;
    applyProfileToControls();
}

void MainWindow::loadProfileFromFile() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Load preflight profile"), QString(),
                                                       tr("JSON profiles (*.json)"));
    if (path.isEmpty()) return;
    std::string error;
    pdffix::PreflightProfile loaded;
    if (!pdffix::loadPreflightProfile(path.toUtf8().toStdString(), &loaded, &error)) {
        QMessageBox::warning(this, tr("Load profile failed"), QString::fromStdString(error));
        return;
    }
    activeProfile_ = std::move(loaded);
    activeProfilePath_ = path;
    int index = profileCombo_->findData(path);
    if (index < 0) {
        index = std::max(3, profileCombo_->count() - 3);
        profileCombo_->insertItem(index, QString::fromStdString(activeProfile_.name) + tr(" (custom)"), path);
    } else {
        profileCombo_->setItemText(index, QString::fromStdString(activeProfile_.name) + tr(" (custom)"));
    }
    profileCombo_->setCurrentIndex(index);
    applyProfileToControls();
}

void MainWindow::saveProfileAs() {
    const QString suggested = activeProfile_.name.empty()
                                  ? QStringLiteral("preflight-profile.json")
                                  : QString::fromStdString(activeProfile_.name).toLower().replace(' ', '-') +
                                        QStringLiteral(".json");
    const QString path = QFileDialog::getSaveFileName(this, tr("Save profile as"),
                                                       QDir::current().filePath(suggested),
                                                       tr("JSON profiles (*.json)"));
    if (path.isEmpty()) return;
    std::string error;
    if (!pdffix::savePreflightProfile(activeProfile_, path.toUtf8().toStdString(), &error)) {
        QMessageBox::warning(this, tr("Save profile failed"), QString::fromStdString(error));
        return;
    }
    activeProfilePath_ = path;
    int index = profileCombo_->findData(path);
    if (index < 0) {
        index = std::max(3, profileCombo_->count() - 3);
        profileCombo_->insertItem(index, QString::fromStdString(activeProfile_.name) + tr(" (custom)"), path);
    }
    profileCombo_->setItemText(index, QString::fromStdString(activeProfile_.name) + tr(" (custom)"));
    profileCombo_->setCurrentIndex(index);
}

void MainWindow::editProfile() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Edit preflight profile: %1").arg(QString::fromStdString(activeProfile_.name)));
    dialog.resize(640, 650);
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout();
    auto makeDecimal = [&](double value, double min, double max, int decimals, const QString& suffix) {
        auto* spin = new QDoubleSpinBox(&dialog);
        spin->setRange(min, max); spin->setDecimals(decimals); spin->setValue(value); spin->setSuffix(suffix);
        return spin;
    };
    auto makePpi = [&](int value) {
        auto* spin = new QSpinBox(&dialog);
        spin->setRange(10, 2400); spin->setSingleStep(10); spin->setSuffix(" ppi"); spin->setValue(value);
        return spin;
    };
    const auto& limits = activeProfile_.limits;
    auto* tac = makeDecimal(limits.maxTacPercent, 100, 500, 0, " %");
    auto* line = makeDecimal(limits.minLineWidthPt, 0, 5, 2, " pt");
    auto* positive = makeDecimal(limits.minPositiveTextPt, 0, 100, 1, " pt");
    auto* reverse = makeDecimal(limits.minReverseTextPt, 0, 100, 1, " pt");
    auto* bleed = makeDecimal(limits.minBleedPt * 25.4 / 72.0, 0, 20, 1, " mm");
    auto* margin = makeDecimal(limits.minSafeMarginPt * 25.4 / 72.0, 0, 20, 1, " mm");
    auto* colorPpi = makePpi(static_cast<int>(limits.minColorImagePpi));
    auto* grayPpi = makePpi(static_cast<int>(limits.minGrayImagePpi));
    auto* bitmapPpi = makePpi(static_cast<int>(limits.minBitmapImagePpi));
    auto* rgb = new QCheckBox(tr("Flag RGB colors/images"), &dialog); rgb->setChecked(limits.flagRgb);
    auto* dielineNames = new QLineEdit(&dialog);
    QStringList nameList;
    for (const std::string& name : activeProfile_.dielineSpotNames)
        nameList.push_back(QString::fromStdString(name));
    dielineNames->setText(nameList.join(QStringLiteral(", ")));
    form->addRow(tr("Maximum total ink"), tac);
    form->addRow(tr("Minimum line width"), line);
    form->addRow(tr("Minimum positive text"), positive);
    form->addRow(tr("Minimum reverse text"), reverse);
    form->addRow(tr("Minimum bleed"), bleed);
    form->addRow(tr("Safe margin"), margin);
    form->addRow(tr("Color image resolution"), colorPpi);
    form->addRow(tr("Grayscale image resolution"), grayPpi);
    form->addRow(tr("1-bit image resolution"), bitmapPpi);
    form->addRow(tr("Technical spot names"), dielineNames);
    form->addRow(QString(), rgb);
    layout->addLayout(form);

    auto* table = new QTableWidget(static_cast<int>(activeProfile_.rules.size()), 3, &dialog);
    table->setHorizontalHeaderLabels({tr("Rule"), tr("Enabled"), tr("Severity")});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    int row = 0;
    for (const auto& entry : activeProfile_.rules) {
        table->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(entry.first)));
        auto* enabled = new QTableWidgetItem();
        enabled->setFlags(enabled->flags() | Qt::ItemIsUserCheckable);
        enabled->setCheckState(entry.second.enabled ? Qt::Checked : Qt::Unchecked);
        table->setItem(row, 1, enabled);
        auto* severity = new QComboBox(table);
        severity->addItems({tr("Error"), tr("Warning"), tr("Info")});
        severity->setCurrentIndex(entry.second.severity == pdffix::Severity::Error ? 0 :
                                  entry.second.severity == pdffix::Severity::Warning ? 1 : 2);
        table->setCellWidget(row, 2, severity);
        ++row;
    }
    layout->addWidget(new QLabel(tr("Rules"), &dialog));
    layout->addWidget(table, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;

    activeProfile_.limits.maxTacPercent = static_cast<float>(tac->value());
    activeProfile_.limits.minLineWidthPt = static_cast<float>(line->value());
    activeProfile_.limits.minPositiveTextPt = static_cast<float>(positive->value());
    activeProfile_.limits.minReverseTextPt = static_cast<float>(reverse->value());
    activeProfile_.limits.minBleedPt = static_cast<float>(bleed->value() * 72.0 / 25.4);
    activeProfile_.limits.minSafeMarginPt = static_cast<float>(margin->value() * 72.0 / 25.4);
    activeProfile_.limits.minColorImagePpi = static_cast<float>(colorPpi->value());
    activeProfile_.limits.minGrayImagePpi = static_cast<float>(grayPpi->value());
    activeProfile_.limits.minBitmapImagePpi = static_cast<float>(bitmapPpi->value());
    activeProfile_.limits.minImagePpi = activeProfile_.limits.minColorImagePpi;
    activeProfile_.limits.flagRgb = rgb->isChecked();
    activeProfile_.dielineSpotNames.clear();
    for (const QString& name : dielineNames->text().split(',', Qt::SkipEmptyParts)) {
        const QString trimmed = name.trimmed();
        if (!trimmed.isEmpty()) activeProfile_.dielineSpotNames.push_back(trimmed.toStdString());
    }
    row = 0;
    for (auto& entry : activeProfile_.rules) {
        entry.second.enabled = table->item(row, 1)->checkState() == Qt::Checked;
        const int severity = qobject_cast<QComboBox*>(table->cellWidget(row, 2))->currentIndex();
        entry.second.severity = severity == 0 ? pdffix::Severity::Error :
                                severity == 1 ? pdffix::Severity::Warning : pdffix::Severity::Info;
        ++row;
    }
    const int activeIndex = activeProfilePath_.isEmpty()
                                ? profileCombo_->findText(QString::fromStdString(activeProfile_.name))
                                : profileCombo_->findData(activeProfilePath_);
    if (activeIndex >= 0)
        profileCombo_->setItemText(activeIndex, QString::fromStdString(activeProfile_.name) + tr(" (custom)"));
    applyProfileToControls();
}

void MainWindow::onFindingActivatedIndex(int findingIndex) {
    if (findingIndex < 0 || static_cast<size_t>(findingIndex) >= findings_.size()) return;
    const pdffix::PreflightFinding& f = findings_[static_cast<size_t>(findingIndex)];
    if (f.objectIds.empty()) return;
    selected_ = f.objectIds;
    primary_ = selected_.front();
    showStatusMessage(tr("%1 object(s) selected.").arg(selected_.size()), 4000);
    updateSelectionUi();
}

void MainWindow::startDocumentCheck() {
    if (pageCount_ <= 0) {
        showStatusMessage(tr("Open a PDF first."), 3000);
        return;
    }
    if (busy_ || docBusy_ || replaceBusy_ || fixupBusy_) {
        showStatusMessage(tr("Wait for the current operation to finish."), 3000);
        return;
    }
    docBusy_ = true;
    busy_ = true;  // keeps page changes and renders from touching the engine meanwhile
    docCancel_ = false;
    docCancelled_ = false;
    docReportPageCount_ = pageCount_;
    docReportGeneration_ = inventoryGeneration_.current();
    if (preflightPanel_) {
        preflightPanel_->setState(librexpress::ui::PreflightPanel::State::Checking);
    }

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
    const pdffix::PreflightProfile profile = activeProfile_;
    std::atomic<bool>* cancel = &docCancel_;
    // Only the GUI thread touches the dialog. No cross-thread QPointer read
    // (nor a raw widget captured in a queued call racing widget destruction).
    auto completed = std::make_shared<std::atomic<int>>(0);
    auto* progressTimer = new QTimer(progress);
    connect(progressTimer, &QTimer::timeout, progress, [progress, completed]() {
        progress->setValue(completed->load());
    });
    progressTimer->start(50);
    docWatcher_.setFuture(QtConcurrent::run([engine, profile, cancel, completed]() {
        return pdffix::preflightDocument(*engine, profile, cancel, [completed](int done, int) {
            completed->store(done);
        });
    }));
}

void MainWindow::onDocumentCheckFinished() {
    docBusy_ = false;
    busy_ = false;
    if (pendingPreviewClose_) closePreviewEngineSafely();
    docReports_ = docWatcher_.future().takeResult();
    docCancelled_ = docCancel_.load() || static_cast<int>(docReports_.size()) < docReportPageCount_;
    if (preflightPanel_ && havePage_) {
        preflightPanel_->setState(objects_.objects.empty()
                                      ? librexpress::ui::PreflightPanel::State::NoObjects
                                      : librexpress::ui::PreflightPanel::State::Ready);
    }
    if (inkRefreshDeferred_) {
        inkRefreshDeferred_ = false;
        if (havePage_) runPreflightChecks();
    }
    if (pendingRender_) renderCurrentPage();
    if (docReports_.empty()) {
        showStatusMessage(tr("The check was cancelled."), 4000);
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
            QString prefix = tr("Info");
            if (f.severity == pdffix::Severity::Error) { prefix = tr("Error"); }
            else if (f.severity == pdffix::Severity::Warning) { prefix = tr("Warning"); }
            auto* child = new QTreeWidgetItem(node);
            child->setText(0, prefix + QStringLiteral(": ") + QString::fromStdString(f.message));
            child->setForeground(0, severityColor(f.severity));
            child->setData(0, Qt::UserRole, static_cast<int>(pi));
            child->setData(0, Qt::UserRole + 1, static_cast<int>(fi));
            child->setData(0, kSeverityRole, static_cast<int>(f.severity));
        }
        node->setExpanded(pe + pw > 0);
    }
    QString summary;
    if (docCancelled_ || static_cast<int>(docReports_.size()) < pageCount_) {
        summary = tr("Partial (%1 of %2 pages — cancelled): %3 error(s), %4 warning(s); %5 page(s) without findings.")
                      .arg(docReports_.size()).arg(pageCount_).arg(errors).arg(warnings).arg(clean);
    } else {
        summary = tr("%1 page(s) checked: %2 error(s), %3 warning(s); %4 page(s) without findings.")
                      .arg(docReports_.size()).arg(errors).arg(warnings).arg(clean);
    }
    if (failed > 0) summary += tr(" %1 page(s) could not be checked.").arg(failed);
    docSummary_->setText(summary);
    showStatusMessage(summary, 8000);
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
        showStatusMessage(tr("Wait for the current render to finish."), 3000);
        return;
    }
    // M14: Verify the report matches the loaded Original (Before) document generation.
    if (docReportGeneration_ != inventoryGeneration_.current()) {
        showStatusMessage(tr("This report is from a different document. Re-run Check all pages."), 5000);
        return;
    }
    if (showingPreview_) {
        pendingSelectPage_ = page.pageIndex;
        pendingSelect_ = ids;
        setPreviewView(false);
        if (page.pageIndex != pageIndex_) pageSpin_->setValue(page.pageIndex + 1);
        showStatusMessage(tr("Switched to Original (Before) view to select finding from all-pages report."), 5000);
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
    if (docCancelled_ || static_cast<int>(docReports_.size()) < pageCount_) {
        text += tr("Partial (%1 of %2 pages — cancelled)\n").arg(docReports_.size()).arg(pageCount_);
    }
    text += QString::fromStdString(pdffix::formatDocumentReport(docReports_));
    QGuiApplication::clipboard()->setText(text);
    showStatusMessage(tr("Report copied to the clipboard."), 3000);
}

void MainWindow::exportReport() {
    if (!havePage_) {
        showStatusMessage(tr("Open a PDF first."), 3000);
        return;
    }
    std::vector<pdffix::PageReport> pages;
    if (!docReports_.empty()) {
        QMessageBox scope(this);
        scope.setWindowTitle(tr("Export report"));
        const bool isPartial = docCancelled_ || static_cast<int>(docReports_.size()) < pageCount_;
        scope.setText(isPartial
                          ? tr("The most recent all-pages check was cancelled (Partial: %1 of %2 pages — cancelled) and cannot be exported as a complete report. Export the current page instead?")
                                .arg(docReports_.size()).arg(pageCount_)
                          : tr("Export the most recent all-pages check, or only the current page?"));
        QPushButton* all = scope.addButton(tr("All pages"), QMessageBox::AcceptRole);
        if (isPartial) all->setEnabled(false);
        QPushButton* current = scope.addButton(tr("Current page"), QMessageBox::ActionRole);
        scope.addButton(QMessageBox::Cancel);
        scope.exec();
        if (!isPartial && scope.clickedButton() == all) pages = docReports_;
        else if (scope.clickedButton() == current) {
            pdffix::PageReport page;
            page.pageIndex = pageIndex_; page.scanned = true; page.findings = currentPageReportFindings();
            pages.push_back(std::move(page));
        } else return;
    } else {
        pdffix::PageReport page;
        page.pageIndex = pageIndex_; page.scanned = true; page.findings = currentPageReportFindings();
        pages.push_back(std::move(page));
    }

    QString selectedFilter = tr("HTML report (*.html)");
    const QString suggested = QDir::current().filePath(QFileInfo(currentPath_).completeBaseName() +
                                                         QStringLiteral("_preflight.html"));
    const QString path = QFileDialog::getSaveFileName(this, tr("Export preflight report"), suggested,
                                                       tr("HTML report (*.html);;CSV report (*.csv);;PDF summary (*.pdf)"),
                                                       &selectedFilter);
    if (path.isEmpty()) return;
    if (QFileInfo::exists(path)) {
        QMessageBox::warning(this, tr("Choose another filename"),
                             tr("Reports are written to a new file. The selected file already exists."));
        return;
    }
    const QString suffix = QFileInfo(path).suffix().toLower();
    const bool pdf = selectedFilter.startsWith("PDF") || suffix == "pdf";
    const bool html = !pdf && (selectedFilter.startsWith("HTML") || suffix == "html");
    if (pdf) {
        QPdfWriter writer(path);
        writer.setTitle(tr("Preflight summary"));
        writer.setCreator(QStringLiteral("LibreXpress"));
        writer.setPageSize(QPageSize(QPageSize::A4));
        QPainter painter(&writer);
        if (!painter.isActive()) {
            QMessageBox::warning(this, tr("Export failed"), tr("Could not create the PDF report."));
            return;
        }
        const QRect pageRect = writer.pageLayout().paintRectPixels(writer.resolution());
        const int margin = writer.resolution() / 2;
        int y = margin;
        QFont heading = painter.font();
        heading.setPointSize(20);
        heading.setBold(true);
        painter.setFont(heading);
        painter.drawText(QRect(margin, y, pageRect.width() - margin * 2, 50), Qt::AlignLeft,
                         tr("Preflight summary"));
        y += 60;
        QFont body = painter.font();
        body.setPointSize(10);
        body.setBold(false);
        painter.setFont(body);
        painter.drawText(margin, y, tr("Profile: %1").arg(QString::fromStdString(activeProfile_.name)));
        y += 22;
        painter.drawText(margin, y, tr("Generated: %1").arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs)));
        y += 36;
        size_t errors = 0, warnings = 0, infos = 0, failed = 0;
        for (const auto& page : pages) {
            if (!page.scanned) { ++failed; continue; }
            for (const auto& finding : page.findings) {
                if (finding.severity == pdffix::Severity::Error) ++errors;
                else if (finding.severity == pdffix::Severity::Warning) ++warnings;
                else ++infos;
            }
        }
        painter.drawText(margin, y, tr("%1 page(s): %2 error(s), %3 warning(s), %4 info item(s), %5 scan failure(s)")
                                       .arg(pages.size()).arg(errors).arg(warnings).arg(infos).arg(failed));
        y += 34;
        const int bottom = pageRect.height() - margin;
        for (const auto& page : pages) {
            QStringList lines;
            if (!page.scanned) {
                lines << tr("Scan failed: %1").arg(QString::fromStdString(page.error));
            } else {
                for (const auto& finding : page.findings) {
                    lines << QStringLiteral("%1  [%2] %3")
                                 .arg(QString::fromLatin1(pdffix::severityName(finding.severity)),
                                      QString::fromStdString(finding.code),
                                      QString::fromStdString(finding.message));
                }
                if (lines.isEmpty()) lines << tr("No findings.");
            }
            const int needed = 26 + static_cast<int>(lines.size()) * 22;
            if (y + needed > bottom) {
                painter.drawText(margin, bottom, tr("Additional findings omitted; export HTML/CSV for full detail."));
                break;
            }
            QFont section = painter.font();
            section.setBold(true);
            painter.setFont(section);
            painter.drawText(margin, y, tr("Page %1").arg(page.pageIndex + 1));
            y += 25;
            painter.setFont(body);
            for (const QString& line : lines) {
                painter.drawText(QRect(margin, y, pageRect.width() - margin * 2, 42),
                                 Qt::AlignLeft | Qt::TextWordWrap, line);
                y += 22;
            }
            y += 8;
        }
        painter.end();
        showStatusMessage(tr("PDF summary exported to %1").arg(QDir::toNativeSeparators(path)), 5000);
        return;
    }
    const std::string contents = html
        ? pdffix::formatHtmlReport(activeProfile_.name,
              QDateTime::currentDateTime().toString(Qt::ISODateWithMs).toStdString(), pages)
        : pdffix::formatCsvReport(pages);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(contents.data(), static_cast<qint64>(contents.size())) != static_cast<qint64>(contents.size())) {
        QMessageBox::warning(this, tr("Export failed"), tr("Could not write the report file."));
        return;
    }
    file.close();
    showStatusMessage(tr("Report exported to %1").arg(QDir::toNativeSeparators(path)), 5000);
}

void MainWindow::copyReport() {
    QString text = tr("Preflight report - %1, page %2\n").arg(QFileInfo(currentPath_).fileName()).arg(pageIndex_ + 1);
    text += QString::fromStdString(pdffix::formatReport(currentPageReportFindings()));
    QGuiApplication::clipboard()->setText(text);
    showStatusMessage(tr("Report copied to the clipboard."), 3000);
}

void MainWindow::rebuildColorTable() {
    colorTable_ = pdffix::buildColorTable(objects_);
    QVector<librexpress::ui::ColorTableRow> rows;
    rows.reserve(static_cast<int>(colorTable_.size()));
    for (const pdffix::ColorUsage& usage : colorTable_) {
        librexpress::ui::ColorTableRow row;
        row.description = QString::fromStdString(pdffix::describeColor(usage.color));
        row.fillCount = static_cast<int>(usage.fillIds.size());
        row.strokeCount = static_cast<int>(usage.strokeIds.size());
        row.swatch = usage.color.hasRgb
                         ? QColor::fromRgbF(usage.color.rgb.r, usage.color.rgb.g, usage.color.rgb.b)
                         : QColor(0x88, 0x88, 0x88);
        rows.append(row);
    }
    objectsPanel_->setColors(rows);
}

void MainWindow::updateSelectionUi() {
    QList<QRectF> rects;
    rects.reserve(static_cast<qsizetype>(selected_.size()));
    for (int id : selected_) {
        if (id < 0 || id >= static_cast<int>(objects_.objects.size())) continue;
        rects.append(objectImageRect(objects_.objects[static_cast<size_t>(id)]));
    }
    view_->setSelectionRects(rects);
    updateObjectProperties();

    if (selected_.empty()) {
        objectsPanel_->setSelectionSummary(0, QString());
        updateImageHighlight();
        if (!syncingImagePanel_ && imagesPanel_) {
            pendingCanvasSyncObjectId_ = -1;
            activeImageLocator_ = pdffix::PlacementLocator{};
            imagesPanel_->clearImageSelection();
        }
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
    objectsPanel_->setSelectionSummary(static_cast<int>(selected_.size()), lines.join(QChar('\n')));
    updateImageHighlight();

    if (!syncingImagePanel_ && imagesPanel_) {
        const bool isImage = primary_ >= 0 && primary_ < static_cast<int>(objects_.objects.size()) &&
                             (objects_.objects[static_cast<size_t>(primary_)].kind == pdffix::ObjKind::Image ||
                              objects_.objects[static_cast<size_t>(primary_)].kind == pdffix::ObjKind::ImageMask);
        if (isImage) {
            if (const auto* obs = imagesPanel_->model()->observationForObject(pageIndex_, primary_)) {
                pendingCanvasSyncObjectId_ = -1;
                activeImageLocator_.generation = inventoryGeneration_.current();
                activeImageLocator_.version = activeDocumentVersion();
                activeImageLocator_.previewRevision = previewRevision_;
                activeImageLocator_.usage = viewerUsage_;
                activeImageLocator_.pageIndex = pageIndex_;
                activeImageLocator_.paintOrdinal = obs->paintOrdinal;
                activeImageLocator_.resourceKey = obs->resourceKey;
                activeImageLocator_.objectId = obs->objectId;
                imagesPanel_->selectPlacement(pageIndex_, obs->paintOrdinal);
            } else if (!imagesWholeDocumentScope_ && imageInventoryController_ &&
                       !imageInventoryController_->isRunning() && haveDocument()) {
                // Request only this page's inventory so canvas-to-panel sync stays lightweight.
                pendingCanvasSyncObjectId_ = primary_;
                startImageScan();
            }
        } else {
            pendingCanvasSyncObjectId_ = -1;
            activeImageLocator_ = pdffix::PlacementLocator{};
            imagesPanel_->clearImageSelection();
        }
    }
}

pdffix::PropertyContext MainWindow::currentPropertyContext() const {
    const auto version = activeDocumentVersion();
    // A regenerated/discarded After PDF does not invalidate the original scan.
    const auto revision = version == pdffix::DocumentVersion::Preview ? previewRevision_ : 0;
    return {inventoryGeneration_.current(), revision, scannerRevision_, static_cast<int>(version),
            pageIndex_, static_cast<int>(viewerUsage_)};
}

void MainWindow::setRenderUsage(pdffix::RenderUsage usage) {
    if (viewerUsage_ == usage) return;
    viewerUsage_ = usage;
    if (usageSegment_) {
        const int targetIdx = usage == pdffix::RenderUsage::Print ? 1 : 0;
        if (usageSegment_->currentIndex() != targetIdx) {
            usageSegment_->setCurrentIndex(targetIdx);
        }
    }
    detailActive_ = false;
    detailPageIndex_ = -1;
    detailPage_ = pdffix::PageSeparation{};
    if (view_) {
        view_->clearDetail();
        view_->clearImageHighlights();
    }
    activeImageLocator_ = pdffix::PlacementLocator{};
    pendingImageLocator_ = pdffix::PlacementLocator{};
    selected_.clear();
    primary_ = -1;
    visibilityWarnings_.clear();
    if (haveDocument()) {
        if (busy_) pendingRender_ = true;
        else renderCurrentPage();
    }
}

void MainWindow::updateObjectProperties() {
    if (!propertiesPanel_) return;
    const auto current = currentPropertyContext();
    pdffix::PropertySelection selection{propertyContext_, selected_};
    pdffix::ObjectPropertySummary summary;
    if (!havePage_ || objectScanBusy_ ||
        !pdffix::summarizeObjectProperties(objects_, current, selection, &summary)) {
        propertiesPanel_->clear();
        return;
    }
    propertiesPanel_->setSummary(summary, cmykDisplay_.get());
    const auto inventory = pdffix::inkInventoryFromPage(page_);
    pdffix::InkSelectionInspection inks;
    if (pdffix::inspectInkComponents(objects_, current, selection, inventory, true, &inks))
        propertiesPanel_->setInkInspection(inks, inventory, cmykDisplay_.get(),
                                           activeProfile_.limits.maxTacPercent);
}

// ---------------------------------------------------------------------------
// Color replace
// ---------------------------------------------------------------------------

namespace {
bool isSpotColor(const pdffix::ObjColor& c) {
    return c.kind == pdffix::ColorSpaceKind::Separation || c.kind == pdffix::ColorSpaceKind::DeviceN;
}
}  // namespace

pdffix::FixupSelection MainWindow::currentFixupSelection(bool* valid) {
    pdffix::FixupSelection selection;
    const auto checks = fixupsPanel_->fixupChecks();
    selection.hairlines = checks.hairlines;
    selection.blackText = checks.blackText;
    selection.dielines = checks.dielines;
    selection.spotMapping = checks.spotMapping;
    selection.bleed = checks.bleed;
    const int mode = fixupsPanel_->bleedModeIndex();
    selection.bleedMode = mode == 1 ? pdffix::BleedMode::ExtendEdges
                          : mode == 2 ? pdffix::BleedMode::ScaleArtwork
                                      : pdffix::BleedMode::Mirror;
    bool good = true;
    const QStringList rows = fixupsPanel_->spotMappingText().split('\n');
    for (const QString& row : rows) {
        if (row.trimmed().isEmpty()) continue;
        const int equals = row.indexOf('=');
        if (equals < 1 || row.indexOf('=', equals + 1) >= 0) { good = false; break; }
        const QString source = row.left(equals).trimmed();
        const QString destination = row.mid(equals + 1).trimmed();
        if (source.isEmpty() || destination.isEmpty() || source == destination ||
            selection.spotNames.count(source.toStdString())) {
            good = false;
            break;
        }
        selection.spotNames[source.toUtf8().toStdString()] = destination.toUtf8().toStdString();
    }
    if (valid) *valid = good;
    return selection;
}

void MainWindow::updateFixupReport(const pdffix::FixupReport& report) {
    fixupsPanel_->setReportText(QString::fromStdString(pdffix::formatFixupReport(report)));
}

void MainWindow::updateBleedAmountLabel() {
    const double mm = activeProfile_.limits.minBleedPt * 25.4 / 72.0;
    fixupsPanel_->setBleedAmountText(
        tr("Amount: %1 mm (the active profile's minimum bleed).").arg(mm, 0, 'f', 1));
}

void MainWindow::previewBleedInViewer() {
    if (currentPath_.isEmpty() || busy_ || replaceBusy_ || docBusy_) {
        QMessageBox::information(this, tr("Bleed preview"),
                                 tr("Open a PDF and wait for current operations to finish."));
        return;
    }
    const pdffix::PreflightProfile profile = activeProfile_;
    const pdffix::BleedMode mode = currentFixupSelection().bleedMode;
    auto* tempDir = new QTemporaryDir;
    if (!tempDir->isValid()) {
        QMessageBox::warning(this, tr("Bleed preview"), tr("Cannot create a temporary file."));
        delete tempDir;
        return;
    }
    const QString tempPath = tempDir->filePath(QStringLiteral("bleed-preview.pdf"));
    pdffix::FixupCount report;
    std::string error;
    setCursor(Qt::WaitCursor);
    const bool ok = pdffix::applyBleed(currentPath_.toUtf8().toStdString(),
                                       tempPath.toUtf8().toStdString(), profile, mode,
                                       &report, &error);
    unsetCursor();
    if (!ok) {
        QMessageBox::warning(this, tr("Bleed preview failed"), QString::fromStdString(error));
        delete tempDir;
        return;
    }

    // The dialog owns the temporary directory: closing it deletes the PDF.
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle(tr("Bleed preview — %1").arg(
        QString::fromStdString(pdffix::bleedModeName(mode))));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::destroyed, this, [tempDir]() { delete tempDir; });
    auto* layout = new QVBoxLayout(dialog);

    pdffix::PdfSeparationEngine* engine = new pdffix::PdfSeparationEngine();
    const std::string loaded = tempPath.toUtf8().toStdString();
    QString header = tr("Temporary preview of %1 — the file is deleted when this window "
                        "closes. %2")
                         .arg(QFileInfo(currentPath_).fileName(),
                              QString::fromStdString(pdffix::bleedVerificationNote(mode)));
    if (!engine->loadDocument(loaded, &error)) {
        delete engine;
        QMessageBox::warning(this, tr("Bleed preview failed"),
                             tr("The temporary preview could not be re-opened: %1")
                                 .arg(QString::fromStdString(error)));
        delete dialog;
        delete tempDir;
        return;
    }
    const int pages = engine->pageCount();
    pdffix::BleedPlan plan;
    std::string planError;
    const bool planned = pdffix::planBleed(currentPath_.toUtf8().toStdString(), profile, mode,
                                           &plan, &planError);
    QStringList pageLabels;
    for (int i = 0; i < pages; ++i) {
        QString entry = tr("Page %1").arg(i + 1);
        if (planned && i < static_cast<int>(plan.pages.size())) {
            const auto& decision = plan.pages[static_cast<size_t>(i)];
            entry += decision.fix ? tr(" — bleed added")
                                  : tr(" — skipped: %1")
                                        .arg(QString::fromStdString(decision.reason));
        }
        pageLabels << entry;
    }
    auto* pageCombo = new QComboBox(dialog);
    pageCombo->addItems(pageLabels);
    auto* imageLabel = new QLabel(dialog);
    imageLabel->setAlignment(Qt::AlignCenter);
    imageLabel->setMinimumSize(680, 520);
    auto* headerLabel = new QLabel(header, dialog);
    headerLabel->setWordWrap(true);
    layout->addWidget(headerLabel);
    layout->addWidget(pageCombo);
    layout->addWidget(imageLabel, 1);

    const auto cmykDisplay = cmykDisplay_;
    const auto render = [engine, imageLabel, dialog, cmykDisplay](int page) {
        pdffix::PageSeparation separation;
        std::string renderError;
        if (!engine->extractPage(page, 900, &separation, &renderError)) {
            imageLabel->setText(tr("Render failed: %1")
                                    .arg(QString::fromStdString(renderError)));
            return;
        }
        QImage image(separation.widthPx, separation.heightPx, QImage::Format_RGBA8888);
        const auto styles = pdffix::makePlateStyles(
            separation, std::vector<pdffix::PlateState>(separation.planes.size()));
        pdffix::CompositeOptions displayOptions;
        displayOptions.cmykTransform = cmykDisplay.get();
        if (!pdffix::compositeRgba(separation, styles, displayOptions,
                                   image.bits(),
                                   static_cast<size_t>(image.bytesPerLine()))) {
            imageLabel->setText(tr("Composite failed."));
            return;
        }
        // TrimBox and BleedBox overlays, in the same spirit as the Phase 2 view.
        pdffix::PageGeometry geometry;
        if (engine->pageGeometry(page, &geometry, &renderError) && geometry.available) {
            QPainter painter(&image);
            const double px = static_cast<double>(separation.widthPx) / separation.pageWidthPt;
            painter.setPen(QPen(librexpress::ui::overlay_colors::kBleedPreviewTrim, 2));
            painter.drawRect(QRectF(geometry.trim[0] * px, geometry.trim[1] * px,
                                    (geometry.trim[2] - geometry.trim[0]) * px,
                                    (geometry.trim[3] - geometry.trim[1]) * px));
            QPen bleedPen(librexpress::ui::overlay_colors::kBleedPreviewBleed, 2, Qt::DashLine);
            painter.setPen(bleedPen);
            painter.drawRect(QRectF(geometry.bleed[0] * px, geometry.bleed[1] * px,
                                    (geometry.bleed[2] - geometry.bleed[0]) * px,
                                    (geometry.bleed[3] - geometry.bleed[1]) * px));
            painter.end();
        }
        imageLabel->setPixmap(QPixmap::fromImage(image).scaled(
            imageLabel->width(), imageLabel->height(), Qt::KeepAspectRatio,
            Qt::SmoothTransformation));
    };
    connect(pageCombo, &QComboBox::currentIndexChanged, this,
            [render](int index) { render(index); });
    connect(dialog, &QDialog::finished, this, [engine](void) { delete engine; });
    dialog->resize(760, 700);
    dialog->show();
    render(0);
}

void MainWindow::previewDocumentFixups() {
    if (currentPath_.isEmpty() || busy_ || replaceBusy_ || docBusy_ || fixupBusy_) {
        QMessageBox::information(this, tr("Fix-up preview"), tr("Open a PDF and wait for current operations to finish."));
        return;
    }
    bool valid = false;
    const auto selection = currentFixupSelection(&valid);
    if (!valid) {
        QMessageBox::warning(this, tr("Fix-up preview"), tr("Spot mappings must be exact 'source = destination' pairs with distinct, nonempty names."));
        return;
    }
    // M16: Run fix-up preview off the GUI thread.
    fixupBusy_ = true;
    const std::string inPath = currentPath_.toUtf8().toStdString();
    const pdffix::PreflightProfile profile = activeProfile_;
    setCursor(Qt::WaitCursor);
    showStatusMessage(tr("Running fix-up preview..."), 0);
    fixupWatcher_.setFuture(QtConcurrent::run([inPath, profile, selection]() {
        FixupTaskResult res;
        res.kind = FixupTaskResult::Kind::PreviewFixups;
        res.ok = pdffix::previewFixups(inPath, profile, selection, &res.report, &res.error);
        return res;
    }));
}

void MainWindow::saveDocumentFixups() {
    if (currentPath_.isEmpty() || busy_ || replaceBusy_ || docBusy_ || fixupBusy_) {
        QMessageBox::information(this, tr("Save fixed PDF"), tr("Open a PDF and wait for current operations to finish."));
        return;
    }
    bool valid = false;
    const auto selection = currentFixupSelection(&valid);
    if (!valid) {
        QMessageBox::warning(this, tr("Save fixed PDF"), tr("Spot mappings must be exact 'source = destination' pairs with distinct, nonempty names."));
        return;
    }
    const QFileInfo input(currentPath_);
    const QString suggestion = input.dir().filePath(input.completeBaseName() + QStringLiteral("-fixed.pdf"));
    const QString output = QFileDialog::getSaveFileName(this, tr("Save fixed PDF as a new file"),
                                                        suggestion, tr("PDF files (*.pdf)"),
                                                        nullptr, QFileDialog::DontConfirmOverwrite);
    if (output.isEmpty()) return;
    if (QFileInfo::exists(output) || QFileInfo(output).absoluteFilePath() == input.absoluteFilePath()) {
        QMessageBox::warning(this, tr("Save fixed PDF"), tr("Choose a new, unused filename. The original cannot be overwritten."));
        return;
    }
    // M16: Run fix-up save off the GUI thread.
    fixupBusy_ = true;
    const std::string inPath = currentPath_.toUtf8().toStdString();
    const std::string outPath = output.toUtf8().toStdString();
    const pdffix::PreflightProfile profile = activeProfile_;
    setCursor(Qt::WaitCursor);
    showStatusMessage(tr("Saving fixed PDF..."), 0);
    fixupWatcher_.setFuture(QtConcurrent::run([inPath, outPath, profile, selection, output]() {
        FixupTaskResult res;
        res.kind = FixupTaskResult::Kind::SaveFixups;
        res.outPath = output;
        res.ok = pdffix::applyFixups(inPath, outPath, profile, selection, &res.report, &res.error);
        return res;
    }));
}

void MainWindow::onFixupTaskFinished() {
    fixupBusy_ = false;
    unsetCursor();
    clearStatusMessage();
    if (cropProgress_) {
        cropProgress_->hide();
        cropProgress_->deleteLater();
        cropProgress_ = nullptr;
    }
    const FixupTaskResult res = fixupWatcher_.future().takeResult();
    if (res.kind == FixupTaskResult::Kind::PreviewFixups) {
        if (!res.ok) {
            QMessageBox::warning(this, tr("Fix-up preview failed"), QString::fromStdString(res.error));
            return;
        }
        updateFixupReport(res.report);
    } else if (res.kind == FixupTaskResult::Kind::SaveFixups) {
        if (!res.ok) {
            QMessageBox::warning(this, tr("Save fixed PDF failed"), QString::fromStdString(res.error));
            return;
        }
        updateFixupReport(res.report);
        QMessageBox::information(this, tr("Fixed PDF saved"),
                                 tr("Saved and verified %1.\nThe original PDF was not changed.").arg(res.outPath));
    } else if (res.kind == FixupTaskResult::Kind::WriteBoxes) {
        if (!res.ok) {
            QMessageBox::warning(this, tr("Page boxes not saved"), QString::fromStdString(res.error));
            return;
        }
        showStatusMessage(tr("Verified edited boxes in %1").arg(QDir::toNativeSeparators(res.outPath)), 8000);
        if (QMessageBox::question(this, tr("Boxes saved"), tr("Open the new PDF now?")) == QMessageBox::Yes)
            openPath(res.outPath);
    }
}

QString MainWindow::spotsLeftNote(const pdffix::ReplaceStats& stats) {
    QStringList inks;
    for (const auto& ink : stats.spotsLeft) inks << QString::fromStdString(ink);
    return inks.isEmpty() ? QString() : tr("Still a spot in the result: %1.").arg(inks.join(QStringLiteral("; ")));
}

void MainWindow::refreshRuleList() {
    ++replacementRuleRevision_;
    QStringList lines;
    for (const pdffix::ReplaceRule& rule : rules_) {
        lines << QString::fromStdString(pdffix::describeRule(rule));
    }
    for (const auto& [source, target] : inkMerges_.sourceToTarget)
        lines << QString::fromStdString(pdffix::describeInkMerge(source, target));
    fixupsPanel_->setRuleLines(lines);
    schedulePreview();
}

void MainWindow::addRule(const pdffix::ReplaceRule& rule) {
    const auto spot = [](const pdffix::ReplaceRule& r) {
        return r.mode == pdffix::ReplaceRule::Mode::SetSpotTint;
    };
    const auto modern = [&](const pdffix::ReplaceRule& r) { return r.deviceCmykOnly || spot(r); };
    if (!rules_.empty() && modern(rules_.front()) != modern(rule)) {
        showStatusMessage(tr("Save or remove the existing rules before switching between matching colours and legacy conversion."), 7000);
        return;
    }
    if (modern(rule) && std::any_of(rules_.begin(), rules_.end(), [&](const pdffix::ReplaceRule& earlier) {
            const bool scopeOverlaps =
                earlier.channelScope == rule.channelScope ||
                earlier.channelScope == pdffix::ReplaceRule::ChannelScope::FillAndStroke ||
                rule.channelScope == pdffix::ReplaceRule::ChannelScope::FillAndStroke;
            return scopeOverlaps && earlier.mode == rule.mode && earlier.spotDefinition == rule.spotDefinition &&
                   earlier.tolerance >= rule.tolerance && pdffix::sameColor(earlier.source, rule.source, 0.f);
        })) {
        showStatusMessage(tr("An earlier pending rule already covers this source and tolerance."), 6000);
        return;
    }
    if (pdffix::isSpotToCmykRule(rule) && pdffix::firstMatchingRule(rules_, rule.source)) {
        showStatusMessage(tr("A pending rule already replaces this spot. Remove that rule first."), 6000);
        return;
    }
    if (spot(rule)) {
        const auto path = currentPath_.toUtf8().toStdString();
        const auto ops = pdffix::pexport::makeWinFileOps();
        if (showingPreview_ || !replacementSource_ ||
            !pdffix::replacementSourceMatches(*ops, path, *replacementSource_)) {
            showStatusMessage(tr("The spot tint sample is stale. Reopen the original PDF and sample again."), 7000);
            return;
        }
        std::string error;
        const auto qualification = pdffix::inspectSpotTintEligibility(path);
        if (!pdffix::spotTintRuleEligible(qualification, rule, &error) ||
            !pdffix::replacementSourceMatches(*ops, path, *replacementSource_)) {
            showStatusMessage(error.empty() ? tr("The original PDF changed.") : QString::fromStdString(error), 7000);
            return;
        }
    }
    rules_.push_back(rule);
    refreshRuleList();
    showStatusMessage(
        tr("Rule added (%1 pending). File > Save changes this PDF; Edit > Save with replacements as... "
           "writes a copy.")
            .arg(rules_.size()),
        6000);
}

void MainWindow::showReplacementEditor(const pdffix::ColorUsage* paletteSample) {
    if (showingPreview_ || objectScanBusy_ || replaceBusy_) {
        showStatusMessage(tr("Use a settled Before page to sample a colour."), 6000);
        return;
    }
    const auto captureContext = [this] {
        return pdffix::ReplacementDraftContext{
            currentPropertyContext(), replacementRuleRevision_, previewRevision_};
    };
    const auto opening = captureContext();
    const auto selectedAtOpen = selected_;
    const auto path = currentPath_.toUtf8().toStdString();
    const auto ops = pdffix::pexport::makeWinFileOps();
    if (!currentPath_.isEmpty() && (!replacementSource_ ||
        !pdffix::replacementSourceMatches(*ops, path, *replacementSource_))) {
        showStatusMessage(tr("The original PDF is unavailable or changed. Reopen it to sample a colour."), 6000);
        return;
    }
    using Dialog = librexpress::ui::InkColourReplacementDialog;
    const auto inventory = havePage_ ? pdffix::inkInventoryFromPage(page_) : pdffix::InkInspectionInventory{};
    pdffix::InkSelectionInspection inspection;
    std::vector<Dialog::Sample> samples;
    if (havePage_ && paletteSample && opening.paint == propertyContext_) {
        pdffix::PageObjects samplePage;
        samplePage.pageIndex = opening.paint.pageIndex;
        samplePage.truncated = objects_.truncated;
        pdffix::PropertySelection sampleSelection{opening.paint, {}};
        const auto append = [&](const std::vector<int>& ids, pdffix::ColorRole role) {
            for (int id : ids) {
                const auto& observed = objects_.objects.at(static_cast<size_t>(id));
                pdffix::PageObject paint;
                paint.id = static_cast<int>(samplePage.objects.size());
                paint.kind = observed.kind;
                paint.inPatternTile = observed.inPatternTile;
                paint.fill = role == pdffix::ColorRole::Fill ? observed.fill : observed.stroke;
                paint.fillOverprintKnown = role == pdffix::ColorRole::Fill ? observed.fillOverprintKnown : observed.strokeOverprintKnown;
                paint.fillOverprint = role == pdffix::ColorRole::Fill ? observed.fillOverprint : observed.strokeOverprint;
                paint.opmKnown = observed.opmKnown;
                paint.opm = observed.opm;
                sampleSelection.ids.push_back(paint.id);
                samplePage.objects.push_back(std::move(paint));
            }
        };
        append(paletteSample->fillIds, pdffix::ColorRole::Fill);
        append(paletteSample->strokeIds, pdffix::ColorRole::Stroke);
        if (pdffix::inspectInkComponents(samplePage, opening.paint, sampleSelection, inventory, true, &inspection))
            samples.push_back({tr("Colours on page"), std::move(inspection.fill)});
    } else if (havePage_ && pdffix::inspectInkComponents(objects_, opening.paint,
                   {propertyContext_, selected_}, inventory, true, &inspection, true)) {
        const auto add = [&samples](const QString& label, pdffix::InkChannelInspection& paint) {
            const bool absent = paint.applicableCount == 0 && !paint.mixedSpaces &&
                                paint.explanation.compare(0, 15, "Not applicable:") == 0;
            if (!absent) samples.push_back({label, std::move(paint)});
        };
        add(tr("Selected fill"), inspection.fill);
        add(tr("Selected stroke"), inspection.stroke);
    }
    const auto sampleRestriction = !samples.empty()
        ? QString::fromStdString(objects_.cmykAdmission.colourRestriction) : QString();
    const auto overprintRestriction = !samples.empty()
        ? QString::fromStdString(objects_.cmykAdmission.overprintRestriction) : QString();
    pdffix::SpotTintEligibility spot;
    std::optional<pdffix::SpotInkReport> spotInks;
    if (std::any_of(samples.begin(), samples.end(), [](const Dialog::Sample& sample) {
            return sample.paint.space == pdffix::ObservedSpaceClass::Separation;
        })) {
        spot = pdffix::inspectSpotTintEligibility(path);
        if (actionRegistry_->action(librexpress::ui::actions::kEditAllowSpotToCmyk)->isChecked()) {
            pdffix::SpotInkReport report;
            std::string error;
            if (pdffix::inspectSpotInks(path, &report, &error)) spotInks = std::move(report);
            else showStatusMessage(QString::fromStdString(error), 7000);
        }
    }
    Dialog dialog(std::move(samples), inventory, cmykDisplay_, activeProfile_.limits.maxTacPercent,
                  toleranceFraction(), this, sampleRestriction, std::move(spot), overprintRestriction, std::move(spotInks));
    if (dialog.exec() != QDialog::Accepted || !dialog.rule()) return;
    if (!(opening == captureContext()) || selectedAtOpen != selected_ || !replacementSource_ ||
        !pdffix::replacementSourceMatches(*ops, path, *replacementSource_)) {
        showStatusMessage(tr("The sample context changed. Reopen Replace Matching Colour."), 6000);
        return;
    }
    const auto& rule = *dialog.rule();
    if (pdffix::isSpotToCmykRule(rule) && pdffix::isDielineSpot(rule.source.colorants[0], activeProfile_)) {
        const auto name = QString::fromStdString(rule.source.colorants[0]);
        if (QMessageBox::warning(this, tr("Replace a technical ink?"),
                                 tr("%1 is a die-line in the current preflight profile. With CMYK values it prints as "
                                    "part of the artwork, and the cutter can no longer find it.\n\nReplace it anyway?")
                                     .arg(name),
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    }
    addRule(rule);
}

void MainWindow::addConvertRuleFor(const pdffix::ObjColor& source) {
    if (!source.present || !isSpotColor(source)) return;
    if (showingPreview_) {
        showStatusMessage(tr("Switch to Before to pick colours: the After view already "
                                    "shows the changed colours."), 6000);
        return;
    }
    pdffix::ReplaceRule rule;
    rule.mode = pdffix::ReplaceRule::Mode::ConvertToCmyk;
    rule.source = source;
    rule.anyTint = true;  // every tint of this spot
    addRule(rule);
}

void MainWindow::replaceReferenceColor() {
    showReplacementEditor();
}

void MainWindow::convertAllSpotsToCmyk() {
    pdffix::ReplaceRule rule;
    rule.mode = pdffix::ReplaceRule::Mode::ConvertToCmyk;
    rule.anySpot = true;
    addRule(rule);
}

void MainWindow::showColorsContextMenuAt(int colorIndex, const QPoint& globalPos) {
    if (colorIndex < 0 || static_cast<size_t>(colorIndex) >= colorTable_.size()) return;
    const auto usage = colorTable_[static_cast<size_t>(colorIndex)];
    const auto& color = usage.color;
    const auto context = propertyContext_;

    QMenu menu(this);
    QAction* replace = menu.addAction(tr("Replace Matching Colour…"));
    QAction* convert = nullptr;
    if (isSpotColor(color)) {
        convert = menu.addAction(tr("Convert this spot to CMYK (its alternate)"));
    }
    QAction* convertAll = menu.addAction(tr("Convert all spot colors to CMYK"));

    QAction* chosen = menu.exec(globalPos);
    if (!chosen || !(context == propertyContext_)) return;
    if (chosen == replace) {
        showReplacementEditor(&usage);
    } else if (convert && chosen == convert) {
        addConvertRuleFor(color);
    } else if (chosen == convertAll) {
        convertAllSpotsToCmyk();
    }
}

void MainWindow::removeSelectedRule() {
    const int row = fixupsPanel_->currentRuleRow();
    const int merge = row - static_cast<int>(rules_.size());  // the list shows the merges after the rules
    if (row < 0 || merge >= static_cast<int>(inkMerges_.sourceToTarget.size())) return;
    if (merge < 0) rules_.erase(rules_.begin() + row);
    else inkMerges_.sourceToTarget.erase(std::next(inkMerges_.sourceToTarget.begin(), merge));
    refreshRuleList();
}

void MainWindow::clearRules() {
    rules_.clear();
    inkMerges_ = {};
    refreshRuleList();
}

void MainWindow::saveWithReplacements() {
    if (replaceBusy_ || busy_) {
        showStatusMessage(tr("Please wait for the current operation to finish."), 3000);
        return;
    }
    if (currentPath_.isEmpty() || !replacementSource_) {
        showStatusMessage(tr("Open a PDF first."), 3000);
        return;
    }
    if (!hasPendingColourChanges()) {
        showStatusMessage(
            tr("No replacements yet. Use Edit > Replace Matching Colour."),
            6000);
        return;
    }

    const QFileInfo source(currentPath_);
    const auto sourceStamp = *replacementSource_;
    const auto ruleRevision = replacementRuleRevision_;
    const int pages = pageCount_;
    const QString suggested =
        source.absolutePath() + QStringLiteral("/") + source.completeBaseName() +
        QStringLiteral("_recolored.pdf");
    const QString outPath = QFileDialog::getSaveFileName(this, tr("Save recoloured PDF to a new file"),
        suggested, tr("PDF files (*.pdf)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (outPath.isEmpty()) return;

    const auto ops = pdffix::pexport::makeWinFileOps();
    const auto in = source.absoluteFilePath().toUtf8().toStdString();
    if (source.absoluteFilePath() != currentPath_ || ruleRevision != replacementRuleRevision_ ||
        !replacementSource_ || !pdffix::replacementSourceMatches(*ops, in, sourceStamp)) {
        QMessageBox::warning(this, tr("Replacement context changed"), tr("Reopen the source PDF before saving."));
        return;
    }

    replaceBusy_ = true;
    replaceCancel_ = pdffix::CancellationSource{};
    auto* progress = new QProgressDialog(tr("Writing and verifying the replacement PDF…"), tr("Cancel"), 0, 0, this);
    replaceProgress_ = progress;
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(300);
    connect(progress, &QProgressDialog::canceled, this, [this] { replaceCancel_.requestCancel(); });
    showStatusMessage(tr("Writing %1...").arg(QFileInfo(outPath).fileName()));

    const std::string out = QFileInfo(outPath).absoluteFilePath().toUtf8().toStdString();
    const std::vector<pdffix::ReplaceRule> rules = rules_;
    const auto cancel = replaceCancel_.token();
    replaceWatcher_.setFuture(QtConcurrent::run([in, out, rules, outPath, sourceStamp, pages, ops, cancel,
                                                 merges = inkMerges_]() {
        ReplaceResult result;
        result.outPath = outPath;
        if (!merges.sourceToTarget.empty()) {
            for (const auto& [ink, target] : merges.sourceToTarget)
                result.merges << QString::fromStdString(pdffix::describeInkMerge(ink, target));
            result.replaced = !rules.empty();
            const QTemporaryDir between;  // the rules first, as in the After view
            const auto recoloured = between.filePath(QStringLiteral("colours.pdf")).toUtf8().toStdString();
            result.ok = (!result.replaced ||
                         pdffix::saveVerifiedReplacement(in, recoloured, sourceStamp, pages, rules, cancel, ops,
                                                         &result.stats, &result.error)) &&
                        applyPendingMerges(merges, result.replaced ? recoloured : in, out,
                                           result.replaced ? nullptr : &sourceStamp, cancel, &result.merges,
                                           &result.error);
            return result;
        }
        result.ok = pdffix::saveVerifiedReplacement(in, out, sourceStamp, pages, rules, cancel,
                                                    ops, &result.stats, &result.error);
        return result;
    }));
}

void MainWindow::convertTextToOutlines() {
    if (replaceBusy_ || busy_) {
        showStatusMessage(tr("Please wait for the current operation to finish."), 3000);
        return;
    }
    if (currentPath_.isEmpty()) {
        showStatusMessage(tr("Open a PDF first."), 3000);
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Convert text to outlines"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(
        tr("Text becomes filled shapes: it looks the same but can no longer be searched, copied or edited, "
           "and no fonts are needed."),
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
    QRadioButton* updateThisFile = addSaveTargetChoice(&dialog, layout);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;

    pdffix::TextOutlineOptions options;
    options.pageIndex = allPages->isChecked() ? -1 : pageIndex_;
    options.includeNonEmbedded = nonEmbedded->isChecked();
    options.verify = verify->isChecked();

    if (updateThisFile->isChecked()) {
        InPlaceJob job;
        job.changes << (allPages->isChecked() ? tr("Text to outlines on all pages")
                                              : tr("Text to outlines on page %1").arg(pageIndex_ + 1));
        job.write = [options](const std::string& input, const QString& folder, const pdffix::CancellationToken& cancel) {
            InPlaceResult result;
            result.staged = QDir(folder).filePath(QStringLiteral("outlined.pdf"));
            pdffix::TextOutlineStats stats;
            result.ok = pdffix::outlineTextInFile(input, result.staged.toUtf8().toStdString(), options, cancel, nullptr,
                                                  nullptr, &stats, nullptr, &result.error);
            const QString details = outlineDetails(stats);
            result.nothingChanged = stats.pagesConverted == 0;
            result.notes = QString::fromStdString(pdffix::describeOutlineResult(stats));
            if (!details.isEmpty()) result.notes += QStringLiteral("\n\n") + details.left(1500);
            if (stats.verifyFailures > 0)
                result.question = tr("Some pages look different after the conversion:\n\n%1\nSave them in this PDF anyway?")
                                      .arg(details.left(1500));
            return result;
        };
        startInPlaceSave(std::move(job));
        return;
    }

    const QFileInfo source(currentPath_);
    const QString suggested = source.absolutePath() + QStringLiteral("/") + source.completeBaseName() +
                              QStringLiteral("_outlined.pdf");
    const QString outPath =
        QFileDialog::getSaveFileName(this, tr("Save PDF with outlined text"), suggested, tr("PDF files (*.pdf)"),
                                     nullptr, QFileDialog::DontConfirmOverwrite);
    if (outPath.isEmpty()) return;
    if (QFileInfo::exists(outPath) ||
        QFileInfo(outPath).absoluteFilePath().compare(source.absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(this, tr("Choose another file"),
                             tr("The original file is never overwritten. Pick a different name."));
        return;
    }

    replaceBusy_ = true;
    setCursor(Qt::BusyCursor);
    showStatusMessage(tr("Converting text to outlines..."));

    const std::string in = currentPath_.toUtf8().toStdString();
    const std::string out = outPath.toUtf8().toStdString();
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
    clearStatusMessage();

    const OutlineResult result = outlineWatcher_.future().result();
    if (!result.ok) {
        QMessageBox::warning(this, tr("Convert text to outlines failed"), QString::fromStdString(result.error));
        return;
    }

    const QString details = outlineDetails(result.stats);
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
    if (replaceProgress_) {
        replaceProgress_->hide();
        replaceProgress_->deleteLater();
        replaceProgress_ = nullptr;
    }
    clearStatusMessage();

    const ReplaceResult result = replaceWatcher_.future().result();
    if (!result.ok) {
        QMessageBox::warning(this, tr("Color replace failed"), QString::fromStdString(result.error));
        return;
    }

    QString summary = tr("Saved and verified %1\n\n%2 colour settings replaced; %3 pages processed.")
                          .arg(QDir::toNativeSeparators(result.outPath))
                          .arg(result.stats.colorsReplaced)
                          .arg(result.stats.pagesProcessed);
    if (!result.merges.isEmpty()) {
        if (!result.replaced) summary = tr("Saved and verified %1").arg(QDir::toNativeSeparators(result.outPath));
        summary += QStringLiteral("\n\n") + result.merges.join('\n');
    }
    if (result.replaced && result.stats.colorsReplaced == 0) {
        summary += tr("\n\nNo eligible colour setting matched. The PDF was reserialized.");
    }
    if (result.stats.conversionFailures > 0) {
        summary += tr("\n%1 match(es) could not be converted and were left as they were.")
                       .arg(result.stats.conversionFailures);
    }
    if (result.stats.unreadableColors > 0) {
        summary += tr("\n%1 color(s) could not be read and were left as they were.")
                       .arg(result.stats.unreadableColors);
    }
    if (const QString left = spotsLeftNote(result.stats); !left.isEmpty()) summary += QStringLiteral("\n") + left;
    if (!result.error.empty()) summary += QStringLiteral("\n") + QString::fromStdString(result.error);
    summary += tr("\n\nOpen the new file now?");

    if (QMessageBox::question(this, tr("Color replace finished"), summary) == QMessageBox::Yes) {
        openPath(result.outPath);
    }
}

// ---------------------------------------------------------------------------
// Live preview of pending edits (Before / After)
// ---------------------------------------------------------------------------

bool MainWindow::hasPendingChanges() const {
    if (!fixupsPanel_ || fixupsSaved_) return hasPendingColourChanges();
    const auto checks = fixupsPanel_->fixupChecks();
    return hasPendingColourChanges() || checks.hairlines || checks.blackText || checks.dielines ||
           checks.spotMapping || checks.bleed;
}

pdffix::PdfSeparationEngine* MainWindow::activeEngine() {
    return (showingPreview_ && previewLoaded_) ? &previewEngine_ : &engine_;
}

void MainWindow::updateViewTitle() {
    if (currentPath_.isEmpty()) return;
    QString title = QStringLiteral("%1 - LibreXpress").arg(QFileInfo(currentPath_).fileName());
    if (showingPreview_) title += tr("  [PREVIEW - unsaved changes]");
    setWindowTitle(title);
}

void MainWindow::removePreviewFile(const QString& path) {
    if (!path.isEmpty() && path == barcodePage_.path) clearBarcodes();  // it may be reading the file
    if (!path.isEmpty() && !QFile::remove(path) && QFileInfo::exists(path)) {
        qWarning("Could not remove temporary replacement preview: %s", qPrintable(path));
    }
}

void MainWindow::closePreviewEngineSafely() {
    if (busy_) {
        pendingPreviewClose_ = true;
        previewSwapTimer_.start();
        return;
    }
    pendingPreviewClose_ = false;
    cancelPreviewInkMeasurement();
    previewEngine_.closeDocument();
}

void MainWindow::resetPreviewState() {
    previewTimer_.stop();
    previewCancel_.requestCancel();
    previewSwapTimer_.stop();
    if (imageInventoryController_) {
        if (activeDocumentVersion() == pdffix::DocumentVersion::Preview) {
            imageInventoryController_->cancelAndWait();
        }
        imageInventoryController_->invalidatePreviewCache();
    }
    ++previewGeneration_;  // a job still running for the previous file is discarded
    ++previewRevision_;
    previewDirty_ = false;
    previewWantSwitch_ = false;
    previewStale_ = false;
    haveSwap_ = false;
    showingPreview_ = false;
    previewLoaded_ = false;
    closePreviewEngineSafely();
    removePreviewFile(previewPath_);
    previewPath_.clear();
    if (pendingSwap_.generation) {
        for (const QString& f : pendingSwap_.stageFiles) removePreviewFile(f);
        pendingSwap_ = PreviewResult{};
    }
    if (beforeAction_) {
        beforeAction_->setChecked(true);
        afterAction_->setEnabled(false);
        if (statusInfoBar_) statusInfoBar_->setPreviewBanner(QString());
    }
    updateViewTitle();
}

void MainWindow::setPreviewView(bool after) {
    if (after && !(previewLoaded_ && previewEngine_.pageCount() == pageCount_)) after = false;
    const bool changed = after != showingPreview_;
    showingPreview_ = after;
    (after ? afterAction_ : beforeAction_)->setChecked(true);
    if (statusInfoBar_) {
        statusInfoBar_->setPreviewBanner(
            after ? previewBannerText() : QString());
        statusInfoBar_->setPreviewState(after, liveAction_ && liveAction_->isChecked());
    }
    updateViewTitle();
    if (changed) {
        syncBarcodes();
        if (propertiesPanel_) propertiesPanel_->clear();
        activeImageLocator_ = pdffix::PlacementLocator{};
        pendingImageLocator_ = pdffix::PlacementLocator{};
        pendingImageZoom_ = false;
        pendingCanvasSyncObjectId_ = -1;
        if (view_) view_->clearImageHighlights();
        pendingResetView_ = false;
        renderCurrentPage();
        startImageScan();
    }
}

void MainWindow::schedulePreview() {
    if (currentPath_.isEmpty()) return;
    ++previewGeneration_;  // invalidate running jobs and delayed swaps at the moment pending edits change
    previewCancel_.requestCancel();
    previewSwapTimer_.stop();
    if (haveSwap_) {
        for (const auto& file : pendingSwap_.stageFiles) removePreviewFile(file);
        pendingSwap_ = PreviewResult{};
        haveSwap_ = false;
    }
    const bool pending = hasPendingChanges();
    afterAction_->setEnabled(pending);
    if (fixupsPanel_) fixupsPanel_->setPendingPreviewIndicator(pending);
    if (!pending) {
        // Nothing to show: drop the preview and go back to the original.
        previewTimer_.stop();
        if (imageInventoryController_) {
            if (activeDocumentVersion() == pdffix::DocumentVersion::Preview) {
                imageInventoryController_->cancelAndWait();
            }
            imageInventoryController_->invalidatePreviewCache();
        }
        ++previewRevision_;
        previewDirty_ = false;
        previewWantSwitch_ = false;
        previewStale_ = false;
        if (showingPreview_) setPreviewView(false);
        previewLoaded_ = false;
        closePreviewEngineSafely();
        removePreviewFile(previewPath_);
        previewPath_.clear();
        return;
    }
    previewStale_ = true;
    // Rebuild automatically when live preview is on, or when the After view is showing.
    if (liveAction_->isChecked() || showingPreview_ || previewWantSwitch_) {
        if (showingPreview_ && statusInfoBar_) {
            statusInfoBar_->setPreviewBanner(tr("Updating preview..."));
        }
        previewTimer_.start();
    }
}

void MainWindow::startPreview(bool switchToAfter) {
    if (currentPath_.isEmpty() || inPlaceSaving_) return;
    previewTimer_.stop();
    if (switchToAfter) previewWantSwitch_ = true;
    if (previewRunning_) {
        previewDirty_ |= runningPreviewGeneration_ != previewGeneration_;
        return;
    }
    if (haveSwap_) {
        finishPreviewSwap();
        return;
    }
    if (!hasPendingChanges()) return;
    const std::string input = currentPath_.toUtf8().toStdString();
    const auto ops = pdffix::pexport::makeWinFileOps();
    if (!replacementSource_ || !pdffix::replacementSourceMatches(*ops, input, *replacementSource_)) {
        previewWantSwitch_ = false;
        previewStale_ = true;
        if (showingPreview_ && engine_.pageCount() > 0) setPreviewView(false);
        showStatusMessage(tr("Preview unavailable: the original PDF changed or could not be opened."), 8000);
        return;
    }
    const auto sourceStamp = *replacementSource_;
    bool validSpots = true;
    const pdffix::FixupSelection selection = pendingFixupSelection(&validSpots);
    const bool anyFixup = selection.hairlines || selection.blackText || selection.dielines ||
                          selection.spotMapping || selection.bleed;
    if (anyFixup && !validSpots) {
        showStatusMessage(tr("Preview paused: spot mappings must be exact "
                                    "'source = destination' pairs."), 6000);
        previewWantSwitch_ = false;
        return;
    }
    if (!previewDir_ || !previewDir_->isValid()) previewDir_ = std::make_unique<QTemporaryDir>();
    if (!previewDir_->isValid()) {
        showStatusMessage(tr("Cannot create a temporary folder for the preview."), 6000);
        previewWantSwitch_ = false;
        return;
    }

    previewRunning_ = true;
    previewDirty_ = false;
    if (showingPreview_ || previewWantSwitch_) {
        if (statusInfoBar_) statusInfoBar_->setPreviewBanner(tr("Updating preview..."));
    }
    const auto generation = previewGeneration_;
    runningPreviewGeneration_ = generation;
    previewCancel_ = pdffix::CancellationSource{};
    const auto cancel = previewCancel_.token();
    const QString dir = previewDir_->path();
    const int counter = ++previewCounter_;
    const std::vector<pdffix::ReplaceRule> rules = rules_;
    const pdffix::PreflightProfile profile = activeProfile_;

    previewWatcher_.setFuture(QtConcurrent::run(
        [input, rules, merges = inkMerges_, profile, selection, anyFixup, dir, counter, generation, sourceStamp, ops,
         cancel]() {
            PreviewResult result;
            result.generation = generation;
            std::string current = input;
            std::string error;
            int step = 0;
            const auto nextPath = [&]() {
                const QString path = QDir(dir).filePath(
                    QStringLiteral("preview-%1-%2.pdf").arg(counter).arg(++step));
                result.stageFiles << path;
                return path;
            };
            QStringList parts;
            if (!rules.empty()) {
                const QString out = nextPath();
                pdffix::ReplaceStats stats;
                if (!pdffix::replaceColorsInFile(current, out.toUtf8().toStdString(), rules,
                                                 -1, &stats, &error, cancel)) {
                    result.error = "Colour replacement: " + error;
                    return result;
                }
                current = out.toUtf8().toStdString();
                parts << QObject::tr("%1 colour setting(s) replaced").arg(stats.colorsReplaced);
                if (stats.unreadableColors || stats.conversionFailures)
                    parts << QObject::tr("%1 colour setting(s) unreadable or unconvertible")
                        .arg(stats.unreadableColors + stats.conversionFailures);
                if (const QString left = spotsLeftNote(stats); !left.isEmpty()) parts << left;
            }
            if (!merges.sourceToTarget.empty() && !cancel.isCancellationRequested()) {
                const QString out = nextPath();
                if (!applyPendingMerges(merges, current, out.toUtf8().toStdString(),
                                        current == input ? &sourceStamp : nullptr, cancel, &parts, &error)) {
                    result.error = "Merge inks: " + error;
                    return result;
                }
                current = out.toUtf8().toStdString();
                parts << QObject::tr("%1 ink(s) merged").arg(merges.sourceToTarget.size());
            }
            if (cancel.isCancellationRequested()) return result;
            if (anyFixup) {
                const QString out = nextPath();
                pdffix::FixupReport report;
                if (!pdffix::applyFixups(current, out.toUtf8().toStdString(), profile, selection,
                                         &report, &error)) {
                    result.error = "Fix-ups: " + error;
                    return result;
                }
                current = out.toUtf8().toStdString();
                parts << QObject::tr("fix-ups applied");
            }
            if (!pdffix::replacementSourceMatches(*ops, input, sourceStamp)) {
                result.error = "The original PDF changed during preview generation.";
                return result;
            }
            result.ok = true;
            result.path = QString::fromStdString(current);
            result.summary = parts.join(QStringLiteral(", "));
            return result;
        }));
}

void MainWindow::onPreviewFinished() {
    previewRunning_ = false;
    PreviewResult result = previewWatcher_.future().takeResult();

    const auto discard = [this](const PreviewResult& r) {
        for (const QString& f : r.stageFiles) removePreviewFile(f);
    };
    if (result.generation != previewGeneration_) {  // another file was opened meanwhile
        discard(result);
        if (previewDirty_) startPreview(false);
        return;
    }
    if (previewDirty_) {  // the edits changed while this job ran; rebuild with the latest
        discard(result);
        startPreview(false);
        return;
    }
    if (!result.ok) {
        discard(result);
        const bool wanted = previewWantSwitch_ || showingPreview_ || liveAction_->isChecked();
        previewWantSwitch_ = false;
        if (showingPreview_) setPreviewView(false);
        if (statusInfoBar_) statusInfoBar_->setPreviewBanner(QString());
        if (wanted) {
            showStatusMessage(tr("Preview unavailable: %1")
                                         .arg(QString::fromStdString(result.error)), 10000);
        }
        return;
    }
    pendingSwap_ = std::move(result);
    haveSwap_ = true;
    finishPreviewSwap();
}

void MainWindow::finishPreviewSwap() {
    if (pendingPreviewClose_ && !busy_) closePreviewEngineSafely();
    if (!haveSwap_) return;
    if (busy_) {  // a render may be using the preview engine; try again shortly
        previewSwapTimer_.start();
        return;
    }
    PreviewResult result = std::move(pendingSwap_);
    pendingSwap_ = PreviewResult{};
    haveSwap_ = false;
    if (result.generation != previewGeneration_) {
        for (const QString& f : result.stageFiles) removePreviewFile(f);
        return;
    }
    const auto ops = pdffix::pexport::makeWinFileOps();
    if (!replacementSource_ || !pdffix::replacementSourceMatches(*ops, currentPath_.toUtf8().toStdString(),
                                                                  *replacementSource_)) {
        for (const QString& f : result.stageFiles) removePreviewFile(f);
        previewWantSwitch_ = false;
        previewStale_ = true;
        if (showingPreview_) setPreviewView(false);
        showStatusMessage(tr("Preview unavailable: the original PDF changed."), 8000);
        return;
    }

    if (imageInventoryController_) {
        if (imageInventoryController_->sourceVersion() == pdffix::DocumentVersion::Preview) {
            imageInventoryController_->cancelAndWait();
        }
        imageInventoryController_->invalidatePreviewCache();
    }
    ++previewRevision_;

    std::string error;
    const bool wasShowing = showingPreview_;
    previewLoaded_ = false;
    cancelPreviewInkMeasurement();
    if (!previewEngine_.loadDocument(result.path.toUtf8().toStdString(), &error)) {
        for (const QString& f : result.stageFiles) removePreviewFile(f);
        previewEngine_.closeDocument();
        removePreviewFile(previewPath_);
        previewPath_.clear();
        previewWantSwitch_ = false;
        if (wasShowing) setPreviewView(false);
        if (statusInfoBar_) statusInfoBar_->setPreviewBanner(QString());
        showStatusMessage(tr("Preview unavailable: %1").arg(QString::fromStdString(error)),
                                 10000);
        return;
    }
    // The new document is open; the superseded temporary files can go.
    const QString old = previewPath_;
    previewPath_ = result.path;
    previewLoaded_ = true;
    previewStale_ = false;
    for (const QString& f : result.stageFiles) {
        if (f != previewPath_) removePreviewFile(f);
    }
    if (old != previewPath_) removePreviewFile(old);

    const bool switchNow = previewWantSwitch_;
    previewWantSwitch_ = false;
    if (previewEngine_.pageCount() != pageCount_) {
        previewLoaded_ = false;
        previewStale_ = true;
        previewEngine_.closeDocument();
        removePreviewFile(previewPath_);
        previewPath_.clear();
        if (wasShowing) setPreviewView(false);
        showStatusMessage(tr("Preview unavailable: the edits change the page count."), 8000);
        return;
    }
    if (wasShowing || switchNow) {
        if (wasShowing) {
            // Same view, new content: force a re-render from the fresh document and rescan preview inventory.
            inventoryGeneration_.bump();
            if (propertiesPanel_) propertiesPanel_->clear();
            activeImageLocator_ = pdffix::PlacementLocator{};
            pendingImageLocator_ = pdffix::PlacementLocator{};
            pendingImageZoom_ = false;
            pendingCanvasSyncObjectId_ = -1;
            if (view_) view_->clearImageHighlights();
            pendingResetView_ = false;
            if (statusInfoBar_) {
                statusInfoBar_->setPreviewBanner(
                    previewBannerText());
                statusInfoBar_->setPreviewState(true, liveAction_ && liveAction_->isChecked());
            }
            updateViewTitle();
            renderCurrentPage();
            startImageScan();
        } else {
            setPreviewView(true);
        }
        showStatusMessage(tr("Preview: %1.").arg(result.summary), 5000);
    }
}


// ---------------------------------------------------------------------------
// CMYK display profile
// ---------------------------------------------------------------------------

void MainWindow::loadCmykDisplayProfile(const QString& path, bool report) {
    std::string error;
    setCursor(Qt::WaitCursor);
    auto transform = pdffix::CmykDisplayTransform::fromIccFile(path.toUtf8().toStdString(), &error);
    unsetCursor();
    if (!transform) {
        if (report) {
            QMessageBox::warning(this, tr("CMYK display profile"),
                                 tr("%1 cannot be used as a CMYK profile:\n%2")
                                     .arg(QDir::toNativeSeparators(path), QString::fromStdString(error)));
        }
        return;
    }
    cmykDisplay_ = std::move(transform);
    cmykProfilePath_ = path;
    updateObjectProperties();
}

void MainWindow::updateCmykLabel() {
    if (!statusInfoBar_) return;
    if (cmykDisplay_) {
        statusInfoBar_->setCmykDisplayProfile(QString::fromStdString(cmykDisplay_->name()),
                                              cmykProfilePath_, false);
    } else {
        statusInfoBar_->setCmykDisplayProfile(QString(), QString(), true);
    }
}

void MainWindow::chooseCmykProfile() {
    const QString start = cmykProfilePath_.isEmpty() ? QString() : QFileInfo(cmykProfilePath_).absolutePath();
    const QString path = QFileDialog::getOpenFileName(
        this, tr("CMYK display profile"), start, tr("ICC profiles (*.icc *.icm);;All files (*)"));
    if (path.isEmpty()) return;
    loadCmykDisplayProfile(path, true);
    if (!cmykDisplay_ || cmykProfilePath_ != path) return;
    QSettings settings;
    settings.setValue("display/cmykProfile", path);
    settings.setValue("display/cmykSimple", false);
    QSignalBlocker blocker(simpleCmykAction_);
    simpleCmykAction_->setChecked(false);
    updateCmykLabel();
    updateObjectProperties();
    recomposite();
    shareCmykDisplay();
}

void MainWindow::useSimpleCmykDisplay(bool simple) {
    QSettings settings;
    settings.setValue("display/cmykSimple", simple);
    if (simple) {
        cmykDisplay_.reset();
    } else {
        QString path = settings.value("display/cmykProfile", cmykProfilePath_).toString();
        if (path.isEmpty() || !QFileInfo::exists(path)) {
            QSignalBlocker blocker(simpleCmykAction_);
            simpleCmykAction_->setChecked(true);
            chooseCmykProfile();
            return;
        }
        loadCmykDisplayProfile(path, true);
        if (!cmykDisplay_) {
            QSignalBlocker blocker(simpleCmykAction_);
            simpleCmykAction_->setChecked(true);
        }
    }
    updateCmykLabel();
    updateObjectProperties();
    recomposite();
    shareCmykDisplay();
}

void MainWindow::syncThemeMenuChecks() {
    const auto mode = librexpress::ui::ThemeManager::instance().themeMode();
    if (themeLightAction_) {
        QSignalBlocker b(themeLightAction_);
        themeLightAction_->setChecked(mode == librexpress::ui::ThemeMode::Light);
    }
    if (themeDarkAction_) {
        QSignalBlocker b(themeDarkAction_);
        themeDarkAction_->setChecked(mode == librexpress::ui::ThemeMode::Dark);
    }
    if (themeSystemAction_) {
        QSignalBlocker b(themeSystemAction_);
        themeSystemAction_->setChecked(mode == librexpress::ui::ThemeMode::System);
    }
}

void MainWindow::syncCanvasMenuChecks() {
    using librexpress::ui::CanvasBackgroundMode;
    const auto mode = librexpress::ui::ThemeManager::instance().canvasMode();
    auto sync = [&](QAction* action, CanvasBackgroundMode target) {
        if (!action) return;
        QSignalBlocker b(action);
        action->setChecked(mode == target);
    };
    sync(canvasNeutralAction_, CanvasBackgroundMode::NeutralGray);
    sync(canvasDarkAction_, CanvasBackgroundMode::DarkGray);
    sync(canvasLightAction_, CanvasBackgroundMode::LightGray);
    sync(canvasWhiteAction_, CanvasBackgroundMode::White);
    sync(canvasCustomAction_, CanvasBackgroundMode::Custom);
    sync(canvasThemeAction_, CanvasBackgroundMode::FollowTheme);
}

void MainWindow::setToolbarDisplayMode(librexpress::ui::ToolbarDisplayMode mode, bool persist) {
    toolbarMode_ = mode;
    if (persist) {
        QSettings().setValue(QString::fromLatin1(librexpress::ui::ToolbarGroup::kToolbarModeKey),
                             librexpress::ui::ToolbarGroup::toolbarModeToString(mode));
    }
    for (librexpress::ui::ToolbarGroup* group : toolbarGroups_) {
        if (group) group->setDisplayMode(mode);
    }
    syncToolbarModeMenuChecks();
}

void MainWindow::syncToolbarModeMenuChecks() {
    using librexpress::ui::ToolbarDisplayMode;
    auto sync = [&](QAction* action, ToolbarDisplayMode target) {
        if (!action) return;
        QSignalBlocker b(action);
        action->setChecked(toolbarMode_ == target);
    };
    sync(toolbarIconsOnlyAction_, ToolbarDisplayMode::IconsOnly);
    sync(toolbarIconsAndTextAction_, ToolbarDisplayMode::IconsAndText);
    sync(toolbarCompactAction_, ToolbarDisplayMode::Compact);
}

void MainWindow::ensureWorkspaceAccessible() {
    if (workspaceManager_) workspaceManager_->ensureDocksAccessible();
}

void MainWindow::syncWorkspaceMenuChecks() {
    using librexpress::ui::WorkspaceManager;
    using librexpress::ui::WorkspacePreset;
    if (!workspaceManager_) return;
    WorkspacePreset active = workspaceManager_->activePreset();
    if (workspaceManager_->inFocusMode()) active = WorkspacePreset::Focus;
    auto sync = [&](QAction* action, WorkspacePreset preset) {
        if (!action) return;
        QSignalBlocker b(action);
        action->setChecked(active == preset);
    };
    sync(workspaceDefaultAction_, WorkspacePreset::Default);
    sync(workspaceInspectAction_, WorkspacePreset::Inspect);
    sync(workspaceFixupsAction_, WorkspacePreset::Fixups);
    sync(workspaceFocusAction_, WorkspacePreset::Focus);
    if (workspaceRestorePrevAction_) {
        workspaceRestorePrevAction_->setEnabled(workspaceManager_->inFocusMode());
    }
}

void MainWindow::syncPanelActions() {
    auto sync = [&](QAction* action, QDockWidget* dock) {
        if (!action || !dock) return;
        QSignalBlocker b(action);
        // isHidden() (not !isVisible()): during construction the window is not yet shown,
        // so isVisible() is false even for docks that will be visible.
        action->setChecked(!dock->isHidden());
    };
    sync(panelSeparationsAction_,
         workspaceManager_ ? workspaceManager_->dock(QStringLiteral("dockSeparations")) : nullptr);
    sync(panelObjectsAction_,
         workspaceManager_ ? workspaceManager_->dock(QStringLiteral("dockObjects")) : nullptr);
    sync(panelPreflightAction_,
         workspaceManager_ ? workspaceManager_->dock(QStringLiteral("dockPreflight")) : nullptr);
    sync(panelFixupsAction_,
         workspaceManager_ ? workspaceManager_->dock(QStringLiteral("dockFixups")) : nullptr);
    sync(panelImagesAction_,
         workspaceManager_ ? workspaceManager_->dock(QStringLiteral("dockImages")) : nullptr);
    sync(panelPropertiesAction_,
         workspaceManager_ ? workspaceManager_->dock(QStringLiteral("dockProperties")) : nullptr);
    sync(panelCompareAction_,
         workspaceManager_ ? workspaceManager_->dock(QStringLiteral("dockCompare")) : nullptr);
    sync(panelBarcodesAction_,
         workspaceManager_ ? workspaceManager_->dock(QStringLiteral("dockBarcodes")) : nullptr);
}

void MainWindow::chooseCustomCanvasColor() {
    auto& mgr = librexpress::ui::ThemeManager::instance();
    const QColor chosen =
        QColorDialog::getColor(mgr.customCanvasColor(), this, tr("Canvas background color"));
    if (chosen.isValid()) {
        mgr.setCustomCanvasColor(chosen);
    } else {
        syncCanvasMenuChecks();
    }
}

void MainWindow::restyleSeverityItems() {
    auto recolorItem = [](QTreeWidgetItem* item) {
        const QVariant v = item->data(0, kSeverityRole);
        if (!v.isValid()) return;
        item->setForeground(0, severityColor(static_cast<pdffix::Severity>(v.toInt())));
    };
    if (docTree_) {
        for (int i = 0; i < docTree_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* pageNode = docTree_->topLevelItem(i);
            for (int j = 0; j < pageNode->childCount(); ++j) {
                recolorItem(pageNode->child(j));
            }
        }
    }
}
