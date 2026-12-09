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
#include <QDockWidget>
#include <QElapsedTimer>
#include <QListWidget>
#include <QMainWindow>
#include <QSettings>
#include <QToolBar>
#include <QTreeWidget>

#include <cstdio>

#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/panels/FixupsPanel.h"
#include "ui/panels/ObjectsPanel.h"
#include "ui/panels/PreflightPanel.h"
#include "ui/panels/SeparationsPanel.h"
#include "ui/theme/ThemeManager.h"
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

        win.openPath(kData + QStringLiteral("/cmyk_spot_test.pdf"));
        CHECK(waitFor([&] { return inks->topLevelItemCount() == 6 && view->hasImage(); }, 30000));
        settle(200);

        // Capture document state to verify preservation across workspace switches.
        auto* magenta = [&]() -> QTreeWidgetItem* {
            for (int i = 0; i < inks->topLevelItemCount(); ++i) {
                if (inks->topLevelItem(i)->text(0) == QStringLiteral("Magenta")) {
                    return inks->topLevelItem(i);
                }
            }
            return nullptr;
        }();
        CHECK(magenta);
        if (magenta) magenta->setCheckState(1, Qt::Checked);  // solo Magenta
        settle(150);
        const QList<QDockWidget*> beforeDocks = wm->docks();

        // Inspect preset: Separations left; Objects+Preflight right, visible; Fix-ups hidden.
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

        // Document state preserved across both switches: solo Magenta intact, 6 inks, page loaded.
        CHECK(inks->topLevelItemCount() == 6 && view->hasImage());
        CHECK(magenta && magenta->checkState(1) == Qt::Checked);

        // Focus preset hides everything but never writes layout settings.
        QSettings settings;
        settings.setValue(QString::fromLatin1(WorkspaceManager::kStateV3Key),
                          QByteArray("pre-focus-marker"));
        const int generation = wm->activePreset() == WorkspacePreset::Fixups ? 0 : 0;
        Q_UNUSED(generation);
        wm->applyPreset(WorkspacePreset::Focus);
        settle(100);
        CHECK(!seps->isVisible() && !objects->isVisible() && !preflight->isVisible() &&
              !fixups->isVisible());
        CHECK(wm->inFocusMode());
        CHECK(settings.value(QString::fromLatin1(WorkspaceManager::kStateV3Key)).toByteArray() ==
              QByteArray("pre-focus-marker"));  // Focus never overwrites saved layout

        // Restore previous returns to Fixups arrangement with docks visible again.
        wm->restorePrevious();
        settle(120);
        CHECK(!wm->inFocusMode());
        CHECK(seps->isVisible() && fixups->isVisible());
        CHECK(wm->activePreset() == WorkspacePreset::Fixups);
        CHECK(inks->topLevelItemCount() == 6 && magenta && magenta->checkState(1) == Qt::Checked);
        Q_UNUSED(beforeDocks);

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

        if (!grabRoot.isEmpty()) {
            const QStringList presets = {QStringLiteral("default"), QStringLiteral("inspect"),
                                         QStringLiteral("fixups"), QStringLiteral("focus")};
            const QList<WorkspacePreset> values = {
                WorkspacePreset::Default, WorkspacePreset::Inspect, WorkspacePreset::Fixups,
                WorkspacePreset::Focus};
            for (int i = 0; i < presets.size(); ++i) {
                wm->applyPreset(values[i]);
                settle(140);
                QDir dir(QDir(grabRoot).filePath(QStringLiteral("phase5-light")));
                dir.mkpath(QStringLiteral("."));
                win.grab().save(QDir(dir).filePath(QStringLiteral("workspace_%1.png").arg(presets[i])));
            }
            wm->applyPreset(WorkspacePreset::Default);
        }

        settle(200);
    }

    // === 3. stateV2 preservation + persistence round trip ===================================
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
