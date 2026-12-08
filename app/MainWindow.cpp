#include "MainWindow.h"

#include "AboutDialog.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/icons/IconProvider.h"
#include "ui/theme/OverlayColors.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/SegmentedControl.h"
#include "ui/widgets/ToolbarGroup.h"

#include "Bleed.h"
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

QColor swatchColor(const pdffix::RgbF& rgb) {
    return QColor::fromRgbF(rgb.r, rgb.g, rgb.b);
}

constexpr int kSeverityRole = Qt::UserRole + 2;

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

}  // namespace

MainWindow::MainWindow() {
    setWindowTitle("LibreXpress");
    setAcceptDrops(true);
    buildUi();
    QSettings settings;
    restoreGeometry(settings.value("window/geometry").toByteArray());
    restoreState(settings.value("window/stateV2").toByteArray());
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
}

MainWindow::~MainWindow() {
    // A render in flight uses engine_; wait for it before the members go away.
    watcher_.waitForFinished();
    previewTimer_.stop();
    previewWatcher_.waitForFinished();
    replaceWatcher_.waitForFinished();
    outlineWatcher_.waitForFinished();
    detailWatcher_.waitForFinished();
    QSettings settings;
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("window/stateV2", saveState());
    settings.setValue("preflight/profileName", QString::fromStdString(activeProfile_.name));
    settings.setValue("preflight/profilePath", activeProfilePath_);
}

void MainWindow::buildUi() {
    view_ = new PageView(this);
    view_->setObjectName(QStringLiteral("pageView"));
    view_->setCanvasBackground(librexpress::ui::ThemeManager::instance().resolvedCanvasColor());
    setCentralWidget(view_);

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

    actionRegistry_ = new ActionRegistry(this);
    auto reg = [&](ActionSpec spec) { return actionRegistry_->registerAction(spec); };

    QAction* openAction = reg({
        acts::kFileOpen, tr("&Open..."), tr("Open"), QStringLiteral("folder-open"),
        QKeySequence::Open, tr("Open a PDF document"), tr("Open PDF"),
        tr("Choose a PDF file to inspect and prepare for press"),
    });
    connect(openAction, &QAction::triggered, this, &MainWindow::chooseFile);

    QAction* quitAction = reg({
        acts::kFileQuit, tr("&Quit"), tr("Quit"), QStringLiteral("log-out"),
        QKeySequence::Quit, tr("Quit LibreXpress"), tr("Quit"),
        tr("Close the application window"),
    });
    connect(quitAction, &QAction::triggered, this, &QWidget::close);

    QAction* fitAction = reg({
        acts::kViewFit, tr("&Fit to window"), tr("Fit"), QStringLiteral("maximize-2"),
        QKeySequence(Qt::CTRL | Qt::Key_0), tr("Fit the entire page in the viewport"),
        tr("Fit to window"), tr("Scale the current page to fit inside the workspace"),
    });
    connect(fitAction, &QAction::triggered, view_, &PageView::fitToWindow);

    QAction* actualAction = reg({
        acts::kViewActual, tr("&Actual pixels"), tr("1:1"), QStringLiteral("scan-search"),
        QKeySequence(Qt::CTRL | Qt::Key_1), tr("Display the base raster at 100% actual pixels"),
        tr("Actual pixels"), tr("Reset zoom to 100% raster pixel scale"),
    });
    connect(actualAction, &QAction::triggered, view_, &PageView::actualSize);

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
        acts::kEditReplaceColor, tr("&Replace color..."), tr("Replace"), QStringLiteral("palette"),
        QKeySequence(Qt::CTRL | Qt::Key_R), tr("Create a color replacement rule for the selected object"),
        tr("Replace color"), tr("Replace the selected object's color across the page or document"),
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
    connect(beforeAction_, &QAction::triggered, this, [this]() { setPreviewView(false); });
    connect(afterAction_, &QAction::triggered, this, [this]() {
        if (previewLoaded_ && !previewStale_) setPreviewView(true);
        else startPreview(true);
    });
    connect(liveAction_, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue("view/livePreview", on);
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
    fileMenu->addSeparator();
    fileMenu->addAction(quitAction);

    QMenu* selectMenu = menuBar()->addMenu(tr("&Select"));
    selectMenu->addAction(sameFillAction);
    selectMenu->addAction(sameStrokeAction);
    selectMenu->addSeparator();
    selectMenu->addAction(clearAction);

    QMenu* editMenu = menuBar()->addMenu(tr("&Edit"));
    editMenu->addAction(replaceAction);
    editMenu->addAction(convertSpotsAction);
    editMenu->addAction(outlineAction);
    editMenu->addSeparator();
    editMenu->addAction(saveAction);

    QMenu* viewMenu = menuBar()->addMenu(tr("&View"));
    viewMenu->addAction(fitAction);
    viewMenu->addAction(actualAction);
    viewMenu->addSeparator();
    viewMenu->addAction(beforeAction_);
    viewMenu->addAction(afterAction_);
    viewMenu->addAction(liveAction_);
    viewMenu->addAction(toggleViewAction);
    viewMenu->addSeparator();
    viewMenu->addAction(cmykProfileAction);
    viewMenu->addAction(simpleCmykAction_);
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

    QMenu* helpMenu = menuBar()->addMenu(tr("&Help"));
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

    // --- tabbed left panel -----------------------------------------------
    leftTabs_ = new QTabWidget(this);
    leftTabs_->setObjectName(QStringLiteral("toolTabs"));
    QWidget* separationsPanel = new QWidget(leftTabs_);
    auto* separationsLayout = new QVBoxLayout(separationsPanel);
    channels_ = new QTreeWidget(separationsPanel);
    channels_->setObjectName(QStringLiteral("separationsTree"));
    channels_->setColumnCount(3);
    channels_->setHeaderLabels({tr("Ink"), tr("Solo"), tr("Coverage")});
    channels_->setRootIsDecorated(false);
    channels_->setUniformRowHeights(true);
    channels_->header()->setStretchLastSection(false);
    channels_->header()->setSectionResizeMode(kColInk, QHeaderView::Stretch);
    channels_->header()->setSectionResizeMode(kColSolo, QHeaderView::ResizeToContents);
    channels_->header()->setSectionResizeMode(kColCoverage, QHeaderView::ResizeToContents);
    connect(channels_, &QTreeWidget::itemChanged, this, &MainWindow::onChannelItemChanged);
    separationsLayout->addWidget(channels_, 1);
    auto* overlayGroup = new QWidget(separationsPanel);
    auto* overlayLayout = new QVBoxLayout(overlayGroup);
    overlayLayout->setContentsMargins(0, 0, 0, 0);
    overlayLayout->addWidget(new QLabel(tr("Page overlays"), overlayGroup));
    const QStringList boxNames = {tr("MediaBox"), tr("CropBox"), tr("BleedBox"),
                                  tr("TrimBox"), tr("ArtBox")};
    auto* boxRows = new QHBoxLayout();
    for (int i = 0; i < 5; ++i) {
        boxChecks_[i] = new QCheckBox(boxNames[i].left(1), overlayGroup);
        boxChecks_[i]->setObjectName(QStringLiteral("box%1").arg(QStringList{"Media", "Crop", "Bleed", "Trim", "Art"}[i]));
        boxChecks_[i]->setToolTip(boxNames[i] + tr(" (use Fit to window to see boxes outside CropBox)"));
        boxChecks_[i]->setChecked(i == 3);
        boxRows->addWidget(boxChecks_[i]);
        connect(boxChecks_[i], &QCheckBox::toggled, this, &MainWindow::refreshOverlays);
    }
    overlayLayout->addLayout(boxRows);
    safeCheck_ = new QCheckBox(tr("Safe margin"), overlayGroup);
    safeCheck_->setObjectName(QStringLiteral("safeMargin"));
    dielineCheck_ = new QCheckBox(tr("Highlight die-line spot"), overlayGroup);
    dielineCheck_->setObjectName(QStringLiteral("dielineHighlight"));
    wireframeCheck_ = new QCheckBox(tr("Wireframe (no fills or images)"), overlayGroup);
    wireframeCheck_->setObjectName(QStringLiteral("wireframe"));
    for (QCheckBox* check : {safeCheck_, dielineCheck_, wireframeCheck_}) {
        overlayLayout->addWidget(check);
        connect(check, &QCheckBox::toggled, this, &MainWindow::refreshOverlays);
    }
    auto* editBoxes = new QPushButton(tr("Edit page boxes..."), overlayGroup);
    overlayLayout->addWidget(editBoxes);
    connect(editBoxes, &QPushButton::clicked, this, &MainWindow::editPageBoxes);
    separationsLayout->addWidget(overlayGroup);
    leftTabs_->addTab(separationsPanel, tr("Separations"));

    // --- preflight dock (TAC) -------------------------------------------
    QWidget* tacPanel = new QWidget(this);
    QVBoxLayout* tacLayout = new QVBoxLayout(tacPanel);
    tacCheck_ = new QCheckBox(tr("Highlight total ink above limit"), tacPanel);
    tacCheck_->setObjectName(QStringLiteral("tacHighlight"));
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
    ppiSpin_->setValue(300);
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

    rgbCheck_ = new QCheckBox(tr("Flag RGB colors and images"), tacPanel);
    rgbCheck_->setChecked(true);
    tacLayout->addWidget(rgbCheck_);

    summaryLabel_ = new QLabel(tr("Open a PDF to run the checks."), tacPanel);
    summaryLabel_->setObjectName(QStringLiteral("preflightSummary"));
    summaryLabel_->setWordWrap(true);
    tacLayout->addWidget(summaryLabel_);

    findingsTree_ = new QTreeWidget(tacPanel);
    findingsTree_->setObjectName(QStringLiteral("findingsTree"));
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
    QPushButton* exportButton = new QPushButton(tr("Export report..."), tacPanel);
    tacLayout->addWidget(copyButton);
    tacLayout->addWidget(allPagesButton);
    tacLayout->addWidget(exportButton);
    connect(allPagesButton, &QPushButton::clicked, this, [this]() { startDocumentCheck(); });
    connect(&docWatcher_, &QFutureWatcher<std::vector<pdffix::PageReport>>::finished, this,
            [this]() { onDocumentCheckFinished(); });
    connect(copyButton, &QPushButton::clicked, this, [this]() { copyReport(); });
    connect(exportButton, &QPushButton::clicked, this, &MainWindow::exportReport);
    connect(findingsTree_, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem* item, int) { onFindingActivated(item); });
    auto relint = [this]() {
        if (syncingProfileControls_) return;
        docReports_.clear();
        activeProfile_.limits.maxTacPercent = static_cast<float>(tacSpin_->value());
        activeProfile_.limits.minLineWidthPt = static_cast<float>(lineSpin_->value());
        activeProfile_.limits.minColorImagePpi = static_cast<float>(ppiSpin_->value());
        activeProfile_.limits.minGrayImagePpi = static_cast<float>(ppiSpin_->value());
        activeProfile_.limits.minImagePpi = static_cast<float>(ppiSpin_->value());
        activeProfile_.limits.flagRgb = rgbCheck_->isChecked();
        activeProfile_.limits.minBleedPt = static_cast<float>(bleedSpin_->value() * 72.0 / 25.4);
        runPreflightChecks();
    };
    connect(lineSpin_, &QDoubleSpinBox::valueChanged, this, relint);
    connect(ppiSpin_, &QSpinBox::valueChanged, this, relint);
    connect(rgbCheck_, &QCheckBox::toggled, this, relint);
    connect(tacSpin_, &QDoubleSpinBox::valueChanged, this, relint);
    connect(bleedSpin_, &QDoubleSpinBox::valueChanged, this, relint);

    leftTabs_->addTab(tacPanel, tr("Preflight"));

    connect(tacCheck_, &QCheckBox::toggled, this, [this](bool) { recomposite(); });
    connect(tacSpin_, &QDoubleSpinBox::valueChanged, this, [this](double) {
        if (tacCheck_->isChecked()) recomposite();
    });

    // --- object dock (hover + selection details) ------------------------
    QWidget* objectPanel = new QWidget(this);
    QVBoxLayout* objectLayout = new QVBoxLayout(objectPanel);
    hoverInfo_ = new QLabel(objectPanel);
    hoverInfo_->setObjectName(QStringLiteral("hoverInfo"));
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

    // --- colors on the Objects tab ----------------------------------------
    colorsTree_ = new QTreeWidget(objectPanel);
    colorsTree_->setObjectName(QStringLiteral("colorsTree"));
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

    objectLayout->addWidget(new QLabel(tr("Colors on page"), objectPanel));
    objectLayout->addWidget(colorsTree_, 1);
    leftTabs_->insertTab(1, objectPanel, tr("Objects"));
    // --- document-wide fix-ups, followed by legacy colour replacements -------
    QWidget* rulesPanel = new QWidget(this);
    QVBoxLayout* rulesLayout = new QVBoxLayout(rulesPanel);
    auto* fixupScope = new QLabel(tr("Document-wide fix-ups — applies to all pages."), rulesPanel);
    fixupScope->setWordWrap(true);
    rulesLayout->addWidget(fixupScope);
    fixHairlines_ = new QCheckBox(tr("Thicken hairlines to the profile minimum"), rulesPanel);
    fixHairlines_->setObjectName(QStringLiteral("fixHairlines"));
    fixBlackText_ = new QCheckBox(tr("Overprint 100% K text"), rulesPanel);
    fixDielines_ = new QCheckBox(tr("Overprint technical die-line spots"), rulesPanel);
    fixSpots_ = new QCheckBox(tr("Apply explicit spot name mappings"), rulesPanel);
    for (auto* box : {fixHairlines_, fixBlackText_, fixDielines_, fixSpots_})
        rulesLayout->addWidget(box);
    spotMappingEdit_ = new QPlainTextEdit(rulesPanel);
    spotMappingEdit_->setPlaceholderText(tr("One mapping per line: source spot = destination spot"));
    spotMappingEdit_->setMaximumHeight(65);
    spotMappingEdit_->setToolTip(tr("Enter exact source and destination names. No automatic spot matching."));
    rulesLayout->addWidget(spotMappingEdit_);
    // --- automatic bleed ------------------------------------------------------
    fixBleed_ = new QCheckBox(tr("Add bleed (whole document)"), rulesPanel);
    fixBleed_->setToolTip(tr("Mirrors or extends the edge artwork into the bleed area. "
                             "The amount comes from the active profile's minimum bleed."));
    rulesLayout->addWidget(fixBleed_);
    auto* bleedModeRow = new QHBoxLayout();
    bleedModeRow->addWidget(new QLabel(tr("Mode:"), rulesPanel));
    bleedModeCombo_ = new QComboBox(rulesPanel);
    bleedModeCombo_->addItem(tr("Mirror edges"));
    bleedModeCombo_->addItem(tr("Extend edge colors"));
    bleedModeCombo_->addItem(tr("Scale artwork (changes the trim content)"));
    bleedModeRow->addWidget(bleedModeCombo_, 1);
    rulesLayout->addLayout(bleedModeRow);
    bleedAmountLabel_ = new QLabel(rulesPanel);
    bleedAmountLabel_->setWordWrap(true);
    rulesLayout->addWidget(bleedAmountLabel_);
    auto* fixupButtons = new QHBoxLayout();
    auto* previewFixupsButton = new QPushButton(tr("Preview all pages"), rulesPanel);
    auto* saveFixupsButton = new QPushButton(tr("Save fixed PDF as..."), rulesPanel);
    fixupButtons->addWidget(previewFixupsButton);
    fixupButtons->addWidget(saveFixupsButton);
    rulesLayout->addLayout(fixupButtons);
    auto* bleedPreviewButton =
        new QPushButton(tr("Preview bleed result in a viewer..."), rulesPanel);
    bleedPreviewButton->setToolTip(tr("Writes the bleed result to a temporary file, shows it "
                                      "with the TrimBox and BleedBox overlays, and deletes the "
                                      "temporary file when the window closes."));
    rulesLayout->addWidget(bleedPreviewButton);
    connect(bleedPreviewButton, &QPushButton::clicked, this, &MainWindow::previewBleedInViewer);
    fixupReportEdit_ = new QPlainTextEdit(rulesPanel);
    fixupReportEdit_->setReadOnly(true);
    fixupReportEdit_->setPlaceholderText(tr("Preview counts, skipped items and verification will appear here."));
    rulesLayout->addWidget(fixupReportEdit_, 1);
    auto* copyFixupsButton = new QPushButton(tr("Copy fix-up report"), rulesPanel);
    rulesLayout->addWidget(copyFixupsButton);
    connect(previewFixupsButton, &QPushButton::clicked, this, &MainWindow::previewDocumentFixups);
    connect(saveFixupsButton, &QPushButton::clicked, this, &MainWindow::saveDocumentFixups);
    connect(copyFixupsButton, &QPushButton::clicked, this, [this]() {
        QGuiApplication::clipboard()->setText(fixupReportEdit_->toPlainText());
    });
    auto invalidateFixupPreview = [this]() {
        if (!syncingProfileControls_) fixupReportEdit_->clear();
        schedulePreview();
    };
    for (auto* box : {fixHairlines_, fixBlackText_, fixDielines_, fixSpots_}) {
        connect(box, &QCheckBox::toggled, this, [this, box, invalidateFixupPreview](bool checked) {
            if (!syncingProfileControls_) {
                const char* key = box == fixHairlines_ ? "hairline" :
                                  box == fixBlackText_ ? "black-text-overprint" :
                                  box == fixDielines_ ? "dieline-overprint" : "spot-mapping";
                activeProfile_.fixups[key] = checked;
            }
            invalidateFixupPreview();
        });
    }
    connect(spotMappingEdit_, &QPlainTextEdit::textChanged, this, [this, invalidateFixupPreview]() {
        if (!syncingProfileControls_) {
            bool valid = false;
            const auto selection = currentFixupSelection(&valid);
            if (valid) activeProfile_.spotMappings = selection.spotNames;
        }
        invalidateFixupPreview();
    });
    connect(fixBleed_, &QCheckBox::toggled, this, [this, invalidateFixupPreview](bool checked) {
        if (!syncingProfileControls_) activeProfile_.fixups["bleed"] = checked;
        invalidateFixupPreview();
    });
    connect(bleedModeCombo_, &QComboBox::currentIndexChanged, this,
            [this, invalidateFixupPreview](int index) {
                if (syncingProfileControls_) return;
                const char* name = index == 1 ? "extend" : index == 2 ? "scale" : "mirror";
                activeProfile_.bleedMode = name;
                invalidateFixupPreview();
            });
    rulesLayout->addWidget(new QLabel(tr("Legacy colour-replacement rules (separate Save As):"), rulesPanel));
    rulesList_ = new QListWidget(rulesPanel);
    rulesList_->setObjectName(QStringLiteral("rulesList"));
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
    connect(allPagesCheck_, &QCheckBox::toggled, this, [this]() { schedulePreview(); });
    connect(removeRuleButton, &QPushButton::clicked, this, &MainWindow::removeSelectedRule);
    connect(clearRulesButton, &QPushButton::clicked, this, &MainWindow::clearRules);
    connect(saveButton, &QPushButton::clicked, this, &MainWindow::saveWithReplacements);

    leftTabs_->addTab(rulesPanel, tr("Fix-ups"));
    QDockWidget* leftDock = new QDockWidget(tr("Tools"), this);
    leftDock->setObjectName(QStringLiteral("toolsDockV2"));
    leftDock->setWidget(leftTabs_);
    leftDock->setMinimumWidth(330);
    addDockWidget(Qt::LeftDockWidgetArea, leftDock);

    // --- status bar ----------------------------------------------------
    readout_ = new QLabel(this);
    readout_->setTextFormat(Qt::PlainText);
    statusBar()->addWidget(readout_, 1);
    cmykLabel_ = new QLabel(this);
    cmykLabel_->setTextFormat(Qt::PlainText);
    statusBar()->addPermanentWidget(cmykLabel_);
    previewBanner_ = new QLabel(this);
    previewBanner_->setObjectName(QStringLiteral("previewBanner"));
    previewBanner_->setTextFormat(Qt::PlainText);
    previewBanner_->hide();
    statusBar()->addPermanentWidget(previewBanner_);
    infoLabel_ = new QLabel(this);
    statusBar()->addPermanentWidget(infoLabel_);
    zoomLabel_ = new QLabel(tr("100%"), this);
    zoomLabel_->setMinimumWidth(56);
    statusBar()->addPermanentWidget(zoomLabel_);
    setReadout(tr("No document"));

    connect(view_, &PageView::emptyDoubleClicked, this, &MainWindow::chooseFile);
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
    pageCountLabel_->setText(tr("/ %1").arg(pageCount_));

    updateViewTitle();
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
    pdffix::PdfSeparationEngine* engine = activeEngine();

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
    refreshOverlays();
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
        pdffix::RgbF shown = plane.rgb;
        if (cmykDisplay_ && i < 4 && plane.kind != pdffix::kInkSpot) {
            float ink[4] = {0.f, 0.f, 0.f, 0.f};
            ink[i] = 1.f;  // the solid ink as the profile prints it
            float rgb[3];
            cmykDisplay_->toRgb(ink[0], ink[1], ink[2], ink[3], rgb);
            shown = pdffix::RgbF{rgb[0], rgb[1], rgb[2]};
        }
        swatch.fill(swatchColor(shown));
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
    options.cmykTransform = cmykDisplay_.get();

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
    pdffix::PdfSeparationEngine* engine = activeEngine();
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
        sampled = activeEngine()->sampleInk(pageIndex_, rx, ry, true, &sample);
    }
    if (!sampled) {
        sampled = activeEngine()->sampleInk(pageIndex_, static_cast<int>(std::floor(pos.x())),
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
    return activeProfile_.limits;
}

void MainWindow::runPreflightChecks() {
    findingsTree_->clear();
    findings_.clear();
    if (!havePage_ || objects_.objects.empty()) {
        summaryLabel_->setText(havePage_ ? tr("No objects were found on this page.")
                                         : tr("Open a PDF to run the checks."));
        return;
    }
    findings_ = pdffix::runPreflight(objects_, activeProfile_, haveGeometry_ ? &geometry_ : nullptr,
                                     havePage_ ? &page_ : nullptr);
    int errors = 0, warnings = 0, infos = 0;
    for (size_t i = 0; i < findings_.size(); ++i) {
        const pdffix::PreflightFinding& f = findings_[i];
        QString prefix;
        switch (f.severity) {
            case pdffix::Severity::Error: ++errors; prefix = tr("Error"); break;
            case pdffix::Severity::Warning: ++warnings; prefix = tr("Warning"); break;
            default: ++infos; prefix = tr("Info"); break;
        }
        auto* item = new QTreeWidgetItem(findingsTree_);
        item->setText(0, prefix + QStringLiteral(": ") + QString::fromStdString(f.message));
        item->setForeground(0, severityColor(f.severity));
        item->setData(0, Qt::UserRole, static_cast<int>(i));
        item->setData(0, kSeverityRole, static_cast<int>(f.severity));
        item->setToolTip(0, f.objectIds.empty() ? tr("Page-level note")
                                                : tr("%1 object(s). Double-click to select.").arg(f.objectIds.size()));
    }
    summaryLabel_->setText(tr("Page %1: %2 error(s), %3 warning(s), %4 note(s).")
                               .arg(objects_.pageIndex + 1).arg(errors).arg(warnings).arg(infos));
}

void MainWindow::applyProfileToControls() {
    syncingProfileControls_ = true;
    const auto& limits = activeProfile_.limits;
    tacSpin_->setValue(limits.maxTacPercent);
    lineSpin_->setValue(limits.minLineWidthPt);
    ppiSpin_->setValue(static_cast<int>(std::lround(limits.minColorImagePpi)));
    rgbCheck_->setChecked(limits.flagRgb);
    bleedSpin_->setValue(limits.minBleedPt * 25.4 / 72.0);
    fixHairlines_->setChecked(activeProfile_.fixups["hairline"]);
    fixBlackText_->setChecked(activeProfile_.fixups["black-text-overprint"]);
    fixDielines_->setChecked(activeProfile_.fixups["dieline-overprint"]);
    fixSpots_->setChecked(activeProfile_.fixups["spot-mapping"]);
    fixBleed_->setChecked(activeProfile_.fixups["bleed"]);
    pdffix::BleedMode bleedMode = pdffix::BleedMode::Mirror;
    if (!pdffix::bleedModeFromName(activeProfile_.bleedMode, &bleedMode))
        bleedMode = pdffix::BleedMode::Mirror;
    bleedModeCombo_->setCurrentIndex(bleedMode == pdffix::BleedMode::ExtendEdges ? 1
                                    : bleedMode == pdffix::BleedMode::ScaleArtwork ? 2 : 0);
    updateBleedAmountLabel();
    QStringList mappings;
    for (const auto& [source, destination] : activeProfile_.spotMappings)
        mappings << QString::fromStdString(source) + QStringLiteral(" = ") +
                    QString::fromStdString(destination);
    spotMappingEdit_->setPlainText(mappings.join('\n'));
    fixupReportEdit_->clear();
    syncingProfileControls_ = false;
    docReports_.clear();
    runPreflightChecks();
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
            if (present[i] && boxChecks_[i]->isChecked())
                overlays.append({imageRect(boxes[i]), colors[i], labels[i], Qt::SolidLine});
        }
        if (safeCheck_->isChecked() && geometry_.hasTrim) {
            const float d = activeProfile_.limits.minSafeMarginPt;
            float safe[4] = {};
            if (pdffix::insetPageBox(geometry_.trim, d, safe))
                overlays.append({imageRect(safe), oc::kSafeMargin, tr("Safe margin"), Qt::DashLine});
        }
    }
    if (dielineCheck_->isChecked()) {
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
    view_->setOverlays(overlays);
    QList<PageView::Outline> outlines;
    if (wireframeCheck_->isChecked()) {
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
    view_->setWireframe(wireframeCheck_->isChecked(), outlines);
}

void MainWindow::editPageBoxes() {
    if (busy_ || !havePage_ || !haveGeometry_ || !geometry_.available) {
        statusBar()->showMessage(tr("Wait for the PDF page and its boxes to load."), 4000);
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Edit page boxes - page %1").arg(pageIndex_ + 1));
    auto* layout = new QVBoxLayout(&dialog);
    auto* instructions = new QLabel(
        tr("Millimetres from the rotated CropBox's top-left (X right, Y down). "
           "Only checked boxes are written. The original PDF is not changed."), &dialog);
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
    const QString output = QFileDialog::getSaveFileName(
        this, tr("Save edited page boxes as a new PDF"),
        QDir(QFileInfo(currentPath_).absolutePath()).filePath(
            QFileInfo(currentPath_).completeBaseName() + QStringLiteral("_boxes.pdf")),
        tr("PDF files (*.pdf)"));
    if (output.isEmpty()) return;
    if (QFileInfo::exists(output)) {
        QMessageBox::warning(this, tr("Output exists"), tr("Choose a new filename; existing files cannot be replaced."));
        return;
    }
    std::string error;
    if (!pdffix::writePageBoxes(currentPath_.toUtf8().toStdString(), output.toUtf8().toStdString(),
                               {change}, &error)) {
        QMessageBox::warning(this, tr("Page boxes not saved"), QString::fromStdString(error));
        return;
    }
    statusBar()->showMessage(tr("Verified edited boxes in %1").arg(QDir::toNativeSeparators(output)), 8000);
    if (QMessageBox::question(this, tr("Boxes saved"), tr("Open the new PDF now?")) == QMessageBox::Yes)
        openPath(output);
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
    const pdffix::PreflightProfile profile = activeProfile_;
    std::atomic<bool>* cancel = &docCancel_;
    QPointer<QProgressDialog> guard(progress);

    docWatcher_.setFuture(QtConcurrent::run([engine, profile, cancel, guard]() {
        return pdffix::preflightDocument(*engine, profile, cancel, [guard](int done, int) {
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

void MainWindow::exportReport() {
    if (!havePage_) {
        statusBar()->showMessage(tr("Open a PDF first."), 3000);
        return;
    }
    std::vector<pdffix::PageReport> pages;
    if (!docReports_.empty()) {
        QMessageBox scope(this);
        scope.setWindowTitle(tr("Export report"));
        scope.setText(tr("Export the most recent all-pages check, or only the current page?"));
        QPushButton* all = scope.addButton(tr("All pages"), QMessageBox::AcceptRole);
        QPushButton* current = scope.addButton(tr("Current page"), QMessageBox::ActionRole);
        scope.addButton(QMessageBox::Cancel);
        scope.exec();
        if (scope.clickedButton() == all) pages = docReports_;
        else if (scope.clickedButton() == current) {
            pdffix::PageReport page;
            page.pageIndex = pageIndex_; page.scanned = true; page.findings = findings_;
            pages.push_back(std::move(page));
        } else return;
    } else {
        pdffix::PageReport page;
        page.pageIndex = pageIndex_; page.scanned = true; page.findings = findings_;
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
        statusBar()->showMessage(tr("PDF summary exported to %1").arg(QDir::toNativeSeparators(path)), 5000);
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
    statusBar()->showMessage(tr("Report exported to %1").arg(QDir::toNativeSeparators(path)), 5000);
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

pdffix::FixupSelection MainWindow::currentFixupSelection(bool* valid) {
    pdffix::FixupSelection selection;
    selection.hairlines = fixHairlines_->isChecked();
    selection.blackText = fixBlackText_->isChecked();
    selection.dielines = fixDielines_->isChecked();
    selection.spotMapping = fixSpots_->isChecked();
    selection.bleed = fixBleed_->isChecked();
    const int mode = bleedModeCombo_->currentIndex();
    selection.bleedMode = mode == 1 ? pdffix::BleedMode::ExtendEdges
                          : mode == 2 ? pdffix::BleedMode::ScaleArtwork
                                      : pdffix::BleedMode::Mirror;
    bool good = true;
    const QStringList rows = spotMappingEdit_->toPlainText().split('\n');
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
    fixupReportEdit_->setPlainText(QString::fromStdString(pdffix::formatFixupReport(report)));
}

void MainWindow::updateBleedAmountLabel() {
    const double mm = activeProfile_.limits.minBleedPt * 25.4 / 72.0;
    bleedAmountLabel_->setText(tr("Amount: %1 mm (the active profile's minimum bleed).")
                                   .arg(mm, 0, 'f', 1));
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
    if (currentPath_.isEmpty() || busy_ || replaceBusy_ || docBusy_) {
        QMessageBox::information(this, tr("Fix-up preview"), tr("Open a PDF and wait for current operations to finish."));
        return;
    }
    bool valid = false;
    const auto selection = currentFixupSelection(&valid);
    if (!valid) {
        QMessageBox::warning(this, tr("Fix-up preview"), tr("Spot mappings must be exact 'source = destination' pairs with distinct, nonempty names."));
        return;
    }
    pdffix::FixupReport report;
    std::string error;
    setCursor(Qt::WaitCursor);
    const bool ok = pdffix::previewFixups(currentPath_.toUtf8().toStdString(), activeProfile_,
                                           selection, &report, &error);
    unsetCursor();
    if (!ok) {
        QMessageBox::warning(this, tr("Fix-up preview failed"), QString::fromStdString(error));
        return;
    }
    updateFixupReport(report);
}

void MainWindow::saveDocumentFixups() {
    if (currentPath_.isEmpty() || busy_ || replaceBusy_ || docBusy_) {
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
    pdffix::FixupReport report;
    std::string error;
    setCursor(Qt::WaitCursor);
    const bool ok = pdffix::applyFixups(currentPath_.toUtf8().toStdString(),
                                         output.toUtf8().toStdString(), activeProfile_,
                                         selection, &report, &error);
    unsetCursor();
    if (!ok) {
        QMessageBox::warning(this, tr("Save fixed PDF failed"), QString::fromStdString(error));
        return;
    }
    updateFixupReport(report);
    QMessageBox::information(this, tr("Fixed PDF saved"), tr("Saved and verified %1.\nThe original PDF was not changed.").arg(output));
}

void MainWindow::refreshRuleList() {
    rulesList_->clear();
    for (const pdffix::ReplaceRule& rule : rules_) {
        rulesList_->addItem(QString::fromStdString(pdffix::describeRule(rule)));
    }
    schedulePreview();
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
    if (showingPreview_) {
        statusBar()->showMessage(tr("Switch to Before to pick colours: the After view already "
                                    "shows the changed colours."), 6000);
        return;
    }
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
    if (showingPreview_) {
        statusBar()->showMessage(tr("Switch to Before to pick colours: the After view already "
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

// ---------------------------------------------------------------------------
// Live preview of pending edits (Before / After)
// ---------------------------------------------------------------------------

bool MainWindow::hasPendingChanges() const {
    return !rules_.empty() || fixHairlines_->isChecked() || fixBlackText_->isChecked() ||
           fixDielines_->isChecked() || fixSpots_->isChecked() || fixBleed_->isChecked();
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
    if (!path.isEmpty()) QFile::remove(path);
}

void MainWindow::resetPreviewState() {
    previewTimer_.stop();
    previewSwapTimer_.stop();
    ++previewGeneration_;  // a job still running for the previous file is discarded
    previewDirty_ = false;
    previewWantSwitch_ = false;
    previewStale_ = false;
    haveSwap_ = false;
    showingPreview_ = false;
    previewLoaded_ = false;
    previewEngine_.closeDocument();
    removePreviewFile(previewPath_);
    previewPath_.clear();
    if (pendingSwap_.generation) {
        for (const QString& f : pendingSwap_.stageFiles) removePreviewFile(f);
        pendingSwap_ = PreviewResult{};
    }
    if (beforeAction_) {
        beforeAction_->setChecked(true);
        afterAction_->setEnabled(false);
        previewBanner_->hide();
    }
    updateViewTitle();
}

void MainWindow::setPreviewView(bool after) {
    if (after && !(previewLoaded_ && previewEngine_.pageCount() == pageCount_)) after = false;
    const bool changed = after != showingPreview_;
    showingPreview_ = after;
    (after ? afterAction_ : beforeAction_)->setChecked(true);
    if (after) {
        previewBanner_->setText(tr("PREVIEW - changes not saved (Ctrl+B: original)"));
        previewBanner_->show();
    } else {
        previewBanner_->hide();
    }
    updateViewTitle();
    if (changed) {
        pendingResetView_ = false;
        renderCurrentPage();
    }
}

void MainWindow::schedulePreview() {
    if (currentPath_.isEmpty()) return;
    const bool pending = hasPendingChanges();
    afterAction_->setEnabled(pending);
    if (!pending) {
        // Nothing to show: drop the preview and go back to the original.
        previewTimer_.stop();
        ++previewGeneration_;
        previewDirty_ = false;
        previewStale_ = false;
        if (showingPreview_) setPreviewView(false);
        previewLoaded_ = false;
        previewEngine_.closeDocument();
        removePreviewFile(previewPath_);
        previewPath_.clear();
        return;
    }
    previewStale_ = true;
    // Rebuild automatically when live preview is on, or when the After view is showing.
    if (liveAction_->isChecked() || showingPreview_) {
        previewBanner_->setText(tr("Updating preview..."));
        if (showingPreview_) previewBanner_->show();
        previewTimer_.start();
    }
}

void MainWindow::startPreview(bool switchToAfter) {
    if (currentPath_.isEmpty()) return;
    previewTimer_.stop();
    if (switchToAfter) previewWantSwitch_ = true;
    if (previewRunning_) {
        previewDirty_ = true;
        return;
    }
    if (!hasPendingChanges()) return;
    bool validSpots = true;
    const pdffix::FixupSelection selection = currentFixupSelection(&validSpots);
    const bool anyFixup = selection.hairlines || selection.blackText || selection.dielines ||
                          selection.spotMapping || selection.bleed;
    if (anyFixup && !validSpots) {
        statusBar()->showMessage(tr("Preview paused: spot mappings must be exact "
                                    "'source = destination' pairs."), 6000);
        previewWantSwitch_ = false;
        return;
    }
    if (!previewDir_ || !previewDir_->isValid()) previewDir_ = std::make_unique<QTemporaryDir>();
    if (!previewDir_->isValid()) {
        statusBar()->showMessage(tr("Cannot create a temporary folder for the preview."), 6000);
        previewWantSwitch_ = false;
        return;
    }

    previewRunning_ = true;
    previewDirty_ = false;
    if (showingPreview_ || previewWantSwitch_) {
        previewBanner_->setText(tr("Updating preview..."));
        previewBanner_->show();
    }
    const int generation = previewGeneration_;
    const QString dir = previewDir_->path();
    const int counter = ++previewCounter_;
    const std::string input = currentPath_.toUtf8().toStdString();
    const std::vector<pdffix::ReplaceRule> rules = rules_;
    const int ruleScope = allPagesCheck_->isChecked() ? -1 : pageIndex_;
    const pdffix::PreflightProfile profile = activeProfile_;

    previewWatcher_.setFuture(QtConcurrent::run(
        [input, rules, ruleScope, profile, selection, anyFixup, dir, counter, generation]() {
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
                                                 ruleScope, &stats, &error)) {
                    result.error = "Colour replacement: " + error;
                    return result;
                }
                current = out.toUtf8().toStdString();
                parts << QObject::tr("%1 colour setting(s) replaced").arg(stats.colorsReplaced);
            }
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
        const bool wanted = previewWantSwitch_ || showingPreview_;
        previewWantSwitch_ = false;
        if (showingPreview_) setPreviewView(false);
        previewBanner_->hide();
        if (wanted) {
            statusBar()->showMessage(tr("Preview unavailable: %1")
                                         .arg(QString::fromStdString(result.error)), 10000);
        }
        return;
    }
    pendingSwap_ = std::move(result);
    haveSwap_ = true;
    finishPreviewSwap();
}

void MainWindow::finishPreviewSwap() {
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

    std::string error;
    const bool wasShowing = showingPreview_;
    previewLoaded_ = false;
    if (!previewEngine_.loadDocument(result.path.toUtf8().toStdString(), &error)) {
        for (const QString& f : result.stageFiles) removePreviewFile(f);
        previewEngine_.closeDocument();
        removePreviewFile(previewPath_);
        previewPath_.clear();
        previewWantSwitch_ = false;
        if (wasShowing) setPreviewView(false);
        previewBanner_->hide();
        statusBar()->showMessage(tr("Preview unavailable: %1").arg(QString::fromStdString(error)),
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
        if (wasShowing) setPreviewView(false);
        statusBar()->showMessage(tr("Preview unavailable: the edits change the page count."), 8000);
        return;
    }
    if (wasShowing || switchNow) {
        if (wasShowing) {
            // Same view, new content: force a re-render from the fresh document.
            pendingResetView_ = false;
            previewBanner_->setText(tr("PREVIEW - changes not saved (Ctrl+B: original)"));
            updateViewTitle();
            renderCurrentPage();
        } else {
            setPreviewView(true);
        }
        statusBar()->showMessage(tr("Preview: %1.").arg(result.summary), 5000);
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
}

void MainWindow::updateCmykLabel() {
    if (!cmykLabel_) return;
    cmykLabel_->setText(cmykDisplay_ ? tr("CMYK: %1   ").arg(QString::fromStdString(cmykDisplay_->name()))
                                     : tr("CMYK: simple   "));
    cmykLabel_->setToolTip(cmykDisplay_ ? QDir::toNativeSeparators(cmykProfilePath_)
                                        : tr("No CMYK profile: colours are approximate."));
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
    recomposite();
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
    recomposite();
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
    if (findingsTree_) {
        for (int i = 0; i < findingsTree_->topLevelItemCount(); ++i) {
            recolorItem(findingsTree_->topLevelItem(i));
        }
    }
    if (docTree_) {
        for (int i = 0; i < docTree_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* pageNode = docTree_->topLevelItem(i);
            for (int j = 0; j < pageNode->childCount(); ++j) {
                recolorItem(pageNode->child(j));
            }
        }
    }
}
