// Phase 5 automated verification for workspace layout management:
// - Stable unique dock objectNames and one authoritative panel instance per dock
// - Dock visibility actions, tab stacking, floating and docking transitions
// - Workspace presets (Default / Inspect / Fix-ups / Focus) and Focus-mode snapshot restore
// - stateV3 save / restore / reset, stateV2 preservation, corrupt and missing state recovery
// - Document state preservation across workspace switching
// - Panel visibility actions and workspace menu action wiring with unique shortcuts
// Optional Phase 5 visual evidence capture when LX_PHASE5_GRAB_DIR is set.
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QListWidget>
#include <QMainWindow>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QToolBar>
#include <QTreeWidget>

#include <cmath>
#include <cstdio>

#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/KeyboardShortcutsDialog.h"
#include "ui/panels/FixupsPanel.h"
#include "ui/panels/ObjectsPanel.h"
#include "ui/panels/PreflightPanel.h"
#include "ui/panels/SeparationsPanel.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/StatusInfoBar.h"
#include "ui/workspace/WorkspaceManager.h"

namespace {

using namespace librexpress::ui;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

#define CHECK_MSG(cond, msg)                                                           \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #cond, msg); \
            ++g_failures;                                                              \
        }                                                                              \
    } while (0)

template <typename Predicate>
bool waitFor(Predicate done, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        if (done()) return true;
    }
    return done();
}

void settle(int ms = 150) {
    waitFor([] { return false; }, ms);
}

QDockWidget* dockByName(MainWindow& win, const char* name) {
    return win.findChild<QDockWidget*>(QLatin1String(name));
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressLayoutTest");
    QApplication::setApplicationName("LibreXpressLayoutTest");
    QSettings().clear();

    auto& theme = ThemeManager::instance();
    theme.initialize(&app);
    theme.setThemeMode(ThemeMode::Light, true);

    const QString grabRoot = qEnvironmentVariable("LX_PHASE5_GRAB_DIR");
    const QString kData = QStringLiteral(PDFFIX_TESTDATA_DIR);

    // === 1. Docks: stable ids, unique panels, visibility actions =============================
    {
        MainWindow win;
        win.resize(1500, 900);
        win.show();
        settle(150);

        const ActionRegistry* reg = win.actionRegistry();
        CHECK(reg && reg->conflictingShortcuts().isEmpty());

        QDockWidget* seps = dockByName(win, "dockSeparations");
        QDockWidget* objects = dockByName(win, "dockObjects");
        QDockWidget* preflight = dockByName(win, "dockPreflight");
        QDockWidget* fixups = dockByName(win, "dockFixups");
        CHECK(seps && objects && preflight && fixups);
        if (!seps || !objects || !preflight || !fixups) return 1;
        CHECK(seps->widget() == win.findChild<SeparationsPanel*>());
        CHECK(objects->widget() == win.findChild<ObjectsPanel*>());
        CHECK(preflight->widget() == win.findChild<PreflightPanel*>());
        CHECK(fixups->widget() == win.findChild<FixupsPanel*>());
        // One authoritative instance: each panel widget has exactly one dock parent.
        CHECK(win.findChildren<QDockWidget*>(QStringLiteral("dockSeparations")).size() == 1);
        CHECK(win.findChildren<QDockWidget*>(QStringLiteral("dockObjects")).size() == 1);
        CHECK(win.findChildren<QDockWidget*>(QStringLiteral("dockPreflight")).size() == 1);
        CHECK(win.findChildren<QDockWidget*>(QStringLiteral("dockFixups")).size() == 1);

        // Visibility actions toggle docks and stay synchronized both ways.
        QAction* sepAction = reg->action(actions::kPanelsSeparations);
        QAction* objAction = reg->action(actions::kPanelsObjects);
        QAction* preflightAction = reg->action(actions::kPanelsPreflight);
        QAction* fixupsAction = reg->action(actions::kPanelsFixups);
        CHECK(sepAction && objAction && preflightAction && fixupsAction);
        if (!sepAction) return 1;
        std::fprintf(stderr, "diag: sepChecked=%d sepVisible=%d sepHidden=%d\n",
                     sepAction->isChecked() ? 1 : 0, seps->isVisible() ? 1 : 0,
                     seps->isHidden() ? 1 : 0);
        CHECK_MSG(sepAction->isChecked(),
                  qPrintable(QStringLiteral("sepAction checked; sepVisible=%1 hidden=%2 floating=%3")
                                 .arg(seps->isVisible())
                                 .arg(seps->isHidden())
                                 .arg(seps->isFloating())));
        CHECK(sepAction->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_1));
        sepAction->setChecked(false);
        settle(50);
        CHECK_MSG(seps->isHidden(), "dock should hide when action unchecked");
        seps->setVisible(true);
        seps->raise();  // tabified docks must also become the active tab to be visible
        settle(50);
        CHECK_MSG(sepAction->isChecked(), "action should re-check when dock shown");

        // Tab stacking: tabify Objects + Preflight onto Separations.
        win.tabifyDockWidget(seps, objects);
        win.tabifyDockWidget(seps, preflight);
        settle(50);
        CHECK(seps->isVisible() && objects->isVisible() && preflight->isVisible());

        // Floating and docking transitions keep widgets alive.
        seps->setFloating(true);
        settle(50);
        CHECK(seps->isFloating() && seps->widget() == win.findChild<SeparationsPanel*>());
        seps->setFloating(false);
        win.addDockWidget(Qt::RightDockWidgetArea, seps);
        settle(50);
        CHECK(win.dockWidgetArea(seps) == Qt::RightDockWidgetArea);

        const QString grabRoot = qEnvironmentVariable("LX_PHASE5_GRAB_DIR");
        if (!grabRoot.isEmpty()) {
            QDir dir(QDir(grabRoot).filePath(QStringLiteral("phase5-light")));
            dir.mkpath(QStringLiteral("."));
            seps->setFloating(true);
            settle(120);
            seps->grab().save(QDir(dir).filePath(QStringLiteral("floating_panel.png")));
            seps->setFloating(false);
            win.addDockWidget(Qt::LeftDockWidgetArea, seps);
        }

        // Save layout, hide everything, restore.
        CHECK(win.workspaceManager() && win.workspaceManager()->saveCurrentLayout());
        seps->hide();
        objects->hide();
        settle(50);
        CHECK(win.workspaceManager()->restorePersisted());
        settle(50);
        CHECK(seps->isVisible() && objects->isVisible());
    }

    // === 2. Presets, Focus snapshot restore, document state preservation =====================
    {
        QSettings().clear();
        MainWindow win;
        win.resize(1500, 900);
        win.show();
        settle(150);

        auto* view = win.findChild<PageView*>(QStringLiteral("pageView"));
        auto* inks = win.findChild<QTreeWidget*>(QStringLiteral("separationsTree"));
        auto* seps = dockByName(win, "dockSeparations");
        auto* objects = dockByName(win, "dockObjects");
        auto* preflight = dockByName(win, "dockPreflight");
        auto* fixups = dockByName(win, "dockFixups");
        CHECK(view && inks && seps && objects && preflight && fixups);
        if (!view || !inks || !seps || !objects || !preflight || !fixups) return 1;
        WorkspaceManager* wm = win.workspaceManager();
        CHECK(wm);
        auto* preflightPanel = win.findChild<PreflightPanel*>();
        auto* fixupsPanel = win.findChild<FixupsPanel*>();
        auto* rasterCombo = win.findChild<QComboBox*>(QStringLiteral("rasterWidth"));
        auto* pageSpin = win.findChild<QSpinBox*>(QStringLiteral("pageSpin"));
        auto* convertSpots = win.findChild<QAction*>(QStringLiteral("actionConvertSpots"));
        auto* beforeAct = win.findChild<QAction*>(QStringLiteral("actionBefore"));
        auto* afterAct = win.findChild<QAction*>(QStringLiteral("actionAfter"));
        auto* liveAct = win.findChild<QAction*>(QStringLiteral("actionLive"));
        auto* profileCombo = win.findChild<QComboBox*>(QStringLiteral("profileCombo"));
        auto* statusBar = win.findChild<StatusInfoBar*>();
        CHECK(preflightPanel && fixupsPanel && rasterCombo && pageSpin && convertSpots &&
              beforeAct && afterAct && liveAct && profileCombo && statusBar);

        win.openPath(kData + QStringLiteral("/cmyk_spot_test.pdf"));
        CHECK(waitFor([&] { return inks->topLevelItemCount() == 6 && view->hasImage(); }, 30000));
        settle(200);

        // --- Capture a comprehensive document/UI state snapshot ---------------------------
        // Solo Magenta through the panel API (InkRowData state, no check-state columns).
        auto* sepsPanel = win.findChild<SeparationsPanel*>();
        CHECK(sepsPanel);
        if (!sepsPanel) return 1;
        int magentaRow = -1;
        const QVector<InkRowData> initialRows = sepsPanel->inks();
        for (int i = 0; i < initialRows.size(); ++i) {
            if (initialRows[i].name == QStringLiteral("Magenta")) magentaRow = i;
        }
        CHECK(magentaRow >= 0);
        sepsPanel->setRowSolo(magentaRow, true);
        settle(150);
        CHECK(sepsPanel->inks()[magentaRow].solo && sepsPanel->inks()[magentaRow].visible);

        // Overlays: enable MediaBox in addition to the default TrimBox.
        auto* sepsPanelForOverlays = win.findChild<SeparationsPanel*>();
        CHECK(sepsPanelForOverlays);
        if (sepsPanelForOverlays) sepsPanelForOverlays->overlaysSection()->setBoxChecked(0, true);
        settle(80);
        const int overlayCountBefore = view->overlays().size();

        // Selection: activate the first "Colors on page" row to select multiple objects.
        auto* objectsPanel = win.findChild<ObjectsPanel*>();
        CHECK(objectsPanel);
        if (objectsPanel && objectsPanel->colorCount() > 0) {
            emit objectsPanel->colorActivated(0);
            settle(80);
        }
        const qsizetype selectionBefore = win.selectedCountForTest();

        // Pending rule: one conversion rule, live preview on, Before active.
        convertSpots->trigger();
        settle(80);
        auto* rules = win.findChild<QListWidget*>(QStringLiteral("rulesList"));
        CHECK(rules && rules->count() == 1);
        CHECK(liveAct->isChecked() && beforeAct->isChecked());

        const int rasterBefore = rasterCombo->currentIndex();
        const double zoomBefore = view->zoom();
        const int pageBefore = pageSpin->value();
        const double tacBefore = preflightPanel->tacThresholdPercent();
        const int findingsBefore = preflightPanel->totalFindingCount();
        const QString proofBefore = statusBar->cmykProfileText();
        const QString profileBefore = profileCombo->currentText();
        const int preflightFindingsSnapshot = win.findingsCountForTest();
        Q_UNUSED(preflightFindingsSnapshot);

        // --- Preset switches must preserve every captured state value ---------------------
        wm->applyPreset(WorkspacePreset::Inspect);
        settle(120);
        CHECK(seps->isVisible() && objects->isVisible() && preflight->isVisible());
        CHECK(!fixups->isVisible());
        CHECK(win.dockWidgetArea(seps) == Qt::LeftDockWidgetArea);
        CHECK(win.dockWidgetArea(objects) == Qt::RightDockWidgetArea);
        CHECK(wm->activePreset() == WorkspacePreset::Inspect);

        // Fixups preset.
        wm->applyPreset(WorkspacePreset::Fixups);
        settle(120);
        CHECK(win.dockWidgetArea(fixups) == Qt::RightDockWidgetArea);
        CHECK(wm->activePreset() == WorkspacePreset::Fixups);

        // Full state-preservation verification across both switches.
        CHECK(inks->topLevelItemCount() == 6 && view->hasImage());
        {
            const QVector<InkRowData> rowsNow = sepsPanel->inks();
            CHECK(magentaRow < rowsNow.size());
            CHECK(rowsNow[magentaRow].solo && rowsNow[magentaRow].visible);   // Solo intact
            CHECK(rowsNow[magentaRow].coveragePercent ==
                  initialRows[magentaRow].coveragePercent);                   // coverage intact
        }
        CHECK(view->overlays().size() == overlayCountBefore);               // overlays intact
        CHECK(win.selectedCountForTest() == selectionBefore);               // selection intact
        CHECK(rasterCombo->currentIndex() == rasterBefore);                 // raster intact
        CHECK(std::fabs(view->zoom() - zoomBefore) < 1e-9);                 // zoom intact
        CHECK(pageSpin->value() == pageBefore);                             // page intact
        CHECK(std::fabs(preflightPanel->tacThresholdPercent() - tacBefore) < 1e-9);
        CHECK(preflightPanel->totalFindingCount() == findingsBefore);       // findings intact
        CHECK(statusBar->cmykProfileText() == proofBefore);                 // ICC proof intact
        CHECK(profileCombo->currentText() == profileBefore);                // preflight profile
        CHECK(rules->count() == 1);                                         // pending rule intact
        CHECK(liveAct->isChecked() && beforeAct->isChecked());              // preview state intact

        // Focus preset hides everything but never writes layout settings.
        QSettings settings;
        settings.setValue(QString::fromLatin1(WorkspaceManager::kStateV3Key),
                          QByteArray("pre-focus-marker"));
        wm->applyPreset(WorkspacePreset::Focus);
        settle(100);
        CHECK(!seps->isVisible() && !objects->isVisible() && !preflight->isVisible() &&
              !fixups->isVisible());
        CHECK(wm->inFocusMode());
        CHECK(settings.value(QString::fromLatin1(WorkspaceManager::kStateV3Key)).toByteArray() ==
              QByteArray("pre-focus-marker"));  // Focus never overwrites saved layout
        // Document state survives Focus mode too.
        CHECK(inks->topLevelItemCount() == 6 && view->hasImage() && rules->count() == 1);

        // Repeated Focus transitions stay reliable.
        for (int i = 0; i < 4; ++i) {
            wm->restorePrevious();
            settle(60);
            CHECK(!wm->inFocusMode());
            wm->applyPreset(WorkspacePreset::Focus);
            settle(60);
            CHECK(wm->inFocusMode());
        }

        // Restore previous returns to Fixups arrangement with docks visible again.
        wm->restorePrevious();
        settle(120);
        CHECK(!wm->inFocusMode());
        CHECK(seps->isVisible() && fixups->isVisible());
        CHECK(wm->activePreset() == WorkspacePreset::Fixups);
        CHECK(inks->topLevelItemCount() == 6);
        {
            const QVector<InkRowData> rowsNow = sepsPanel->inks();
            CHECK(magentaRow < rowsNow.size() && rowsNow[magentaRow].solo);
        }
        CHECK(rules->count() == 1);

        // Reset layout clears stateV3 and returns to Default.
        wm->resetLayout();
        settle(120);
        CHECK(!QSettings().contains(QString::fromLatin1(WorkspaceManager::kStateV3Key)));
        CHECK(wm->activePreset() == WorkspacePreset::Default);
        CHECK(seps->isVisible() && objects->isVisible() && preflight->isVisible() &&
              fixups->isVisible());
        CHECK(win.dockWidgetArea(seps) == Qt::LeftDockWidgetArea);

        // Corrupt stateV3 recovery: invalid data falls back to Default.
        settings.setValue(QString::fromLatin1(WorkspaceManager::kStateV3Key),
                          QByteArray("GARBAGE-NOT-A-STATE"));
        settings.setValue(QString::fromLatin1(WorkspaceManager::kSchemaVersionKey), 3);
        QString error;
        CHECK(!wm->restorePersisted(&error));
        CHECK(!error.isEmpty());
        settle(100);
        CHECK(seps->isVisible() && objects->isVisible());

        // Wrong schema version falls back to Default too.
        settings.setValue(QString::fromLatin1(WorkspaceManager::kStateV3Key),
                          win.saveState());
        settings.setValue(QString::fromLatin1(WorkspaceManager::kSchemaVersionKey), 2);
        CHECK(!wm->restorePersisted(&error));
        CHECK(seps->isVisible());

        // Clean up the pending rule before screenshots.
        for (auto* b : win.findChildren<QPushButton*>()) {
            if (b->text() == QStringLiteral("Clear")) {
                b->click();
                break;
            }
        }
        settle(100);

        // --- Light and Dark preset screenshots (completes Phase 5 dark evidence) ----------
        if (!grabRoot.isEmpty()) {
            const QStringList presets = {QStringLiteral("default"), QStringLiteral("inspect"),
                                         QStringLiteral("fixups"), QStringLiteral("focus")};
            const QList<WorkspacePreset> values = {
                WorkspacePreset::Default, WorkspacePreset::Inspect, WorkspacePreset::Fixups,
                WorkspacePreset::Focus};
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase5-dark") : QStringLiteral("phase5-light");
                theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
                for (int i = 0; i < presets.size(); ++i) {
                    wm->applyPreset(values[i]);
                    settle(140);
                    QDir dir(QDir(grabRoot).filePath(sub));
                    dir.mkpath(QStringLiteral("."));
                    win.grab().save(
                        QDir(dir).filePath(QStringLiteral("workspace_%1.png").arg(presets[i])));
                }
                // Floating Separations panel with the active theme.
                wm->applyPreset(WorkspacePreset::Default);
                settle(100);
                seps->setFloating(true);
                seps->resize(420, 620);
                settle(120);
                QDir dir(QDir(grabRoot).filePath(sub));
                dir.mkpath(QStringLiteral("."));
                seps->grab().save(QDir(dir).filePath(QStringLiteral("floating_panel.png")));
                seps->setFloating(false);
                win.addDockWidget(Qt::LeftDockWidgetArea, seps);
                settle(80);

                // Keyboard shortcut reference dialog with the active theme.
                KeyboardShortcutsDialog shortcutsDialog(*win.actionRegistry(), &win);
                shortcutsDialog.resize(640, 560);
                shortcutsDialog.show();
                settle(120);
                shortcutsDialog.grab().save(
                    QDir(dir).filePath(QStringLiteral("shortcuts_dialog.png")));
                shortcutsDialog.close();
                settle(60);
            }
            theme.setThemeMode(ThemeMode::Light, false);
            wm->applyPreset(WorkspacePreset::Default);
        }

        // === Stress: repeated theme/workspace/dock/preview transitions ====================
        {
            QAction* sepAction = win.actionRegistry()->action(actions::kPanelsSeparations);
            CHECK(sepAction);
            const QList<WorkspacePreset> cycle = {
                WorkspacePreset::Default, WorkspacePreset::Inspect, WorkspacePreset::Fixups,
                WorkspacePreset::Focus};
            for (int i = 0; i < 12; ++i) {
                theme.setThemeMode(i % 2 == 0 ? ThemeMode::Light : ThemeMode::Dark, false);
                wm->applyPreset(cycle[i % cycle.size()]);
                settle(30);
                if (i % 3 == 0) {
                    seps->setFloating(!seps->isFloating());
                    settle(30);
                }
                if (i % 4 == 0 && sepAction) {
                    sepAction->setChecked(!sepAction->isChecked());
                    settle(30);
                }
                QApplication::processEvents(QEventLoop::AllEvents, 10);
            }
            theme.setThemeMode(ThemeMode::Light, false);
            seps->setFloating(false);
            win.addDockWidget(Qt::LeftDockWidgetArea, seps);
            if (sepAction) sepAction->setChecked(true);
            wm->applyPreset(WorkspacePreset::Default);
            settle(80);
            // Sanity after stress: structure intact, document intact.
            CHECK(wm->docks().size() == 4 && inks->topLevelItemCount() == 6 && view->hasImage());
            CHECK(win.actionRegistry()->conflictingShortcuts().isEmpty());
        }

        settle(200);
    }

    // === 3. Focus-mode restart reliability ===================================================
    // Exiting while Focus is active must not trap the user: on restart the persisted all-hidden
    // layout restores, but ensureDocksAccessible() reopens the first tool dock.
    {
        QSettings().clear();
        {
            MainWindow win;
            win.resize(1500, 900);
            win.show();
            settle(120);
            auto* wm = win.workspaceManager();
            CHECK(wm);
            wm->applyPreset(WorkspacePreset::Focus);
            settle(80);
            CHECK(wm->inFocusMode());
            wm->saveCurrentLayout();  // simulates closing the app while Focus is active
        }
        {
            MainWindow win;
            win.resize(1500, 900);
            win.show();
            settle(150);
            auto* wm = win.workspaceManager();
            CHECK(wm && wm->docks().size() == 4);
            // Not trapped: at least one tool dock is visible again after restart.
            bool anyVisible = false;
            for (QDockWidget* d : wm->docks()) anyVisible = anyVisible || (d && d->isVisible());
            CHECK(anyVisible);
            // The saved layout can still be restored explicitly afterwards.
            CHECK(wm->restorePersisted());
            settle(80);
            bool anyVisibleAfterRestore = false;
            for (QDockWidget* d : wm->docks()) {
                anyVisibleAfterRestore = anyVisibleAfterRestore || (d && d->isVisible());
            }
            CHECK(anyVisibleAfterRestore);
        }
    }

    // === 4. stateV2 preservation + persistence round trip ===================================
    {
        QSettings().clear();
        QSettings settings;
        settings.setValue("window/stateV2", QByteArray("legacy-statev2-bytes"));
        settings.setValue("theme/canvasMode", "dark");
        settings.setValue("files/recent", QStringList{QStringLiteral("C:/x/y.pdf")});
        settings.sync();

        {
            MainWindow win;
            win.resize(1500, 900);
            win.show();
            settle(120);
            // First start with no stateV3: Default arrangement; legacy key preserved.
            CHECK(settings.value("window/stateV2").toByteArray() ==
                  QByteArray("legacy-statev2-bytes"));
            if (auto* wm = win.workspaceManager()) {
                wm->saveCurrentLayout();
            }
        }
        {
            MainWindow win;
            win.resize(1500, 900);
            win.show();
            settle(120);
            auto* wm = win.workspaceManager();
            CHECK(wm && wm->docks().size() == 4);
            bool anyVisible = false;
            for (QDockWidget* d : wm->docks()) anyVisible = anyVisible || (d && d->isVisible());
            CHECK(anyVisible);
        }
        // Unrelated settings keys untouched.
        CHECK(QSettings().value("theme/canvasMode").toString() == QStringLiteral("dark"));
        CHECK(QSettings().value("files/recent").toStringList().size() == 1);
        CHECK(QSettings().value("window/stateV2").toByteArray() ==
              QByteArray("legacy-statev2-bytes"));
    }

    QSettings().clear();
    if (g_failures == 0) std::printf("workspace_layout_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
