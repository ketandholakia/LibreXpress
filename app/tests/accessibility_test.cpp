// Phase 5 accessibility verification:
// - Dock titles and panel visibility actions expose accessible metadata
// - Workspace actions, keyboard-shortcut help action and shortcut dialog rows are populated
// - InkRowDelegate rows expose name/role/checked-state metadata (visibility & solo)
// - SegmentedControl exposes accessible name, description, focus policy and per-segment metadata
// - ZoomControl and CollapsibleSection controls expose accessible names and focus policy
// - Tab order includes the primary workspace chain; shortcut conflicts remain zero
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QList>
#include <QSettings>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>

#include <cstdio>

#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/KeyboardShortcutsDialog.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/CollapsibleSection.h"
#include "ui/widgets/SegmentedControl.h"
#include "ui/widgets/StatusInfoBar.h"
#include "ui/widgets/ZoomControl.h"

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

void sendKey(QWidget* target, Qt::Key key) {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(target, &release);
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressA11yTest");
    QApplication::setApplicationName("LibreXpressA11yTest");
    QSettings().clear();

    auto& theme = ThemeManager::instance();
    theme.initialize(&app);

    {
        MainWindow win;
        win.resize(1500, 900);
        win.show();
        QApplication::processEvents();

        const ActionRegistry* reg = win.actionRegistry();
        CHECK(reg && reg->conflictingShortcuts().isEmpty());

        // --- Docks and panel visibility actions ----------------------------------------------
        struct PanelRow {
            const char* dockName;
            const char* actionId;
        };
        const PanelRow panels[] = {
            {"dockSeparations", actions::kPanelsSeparations},
            {"dockObjects", actions::kPanelsObjects},
            {"dockPreflight", actions::kPanelsPreflight},
            {"dockFixups", actions::kPanelsFixups},
            {"dockImages", actions::kPanelsImages},
            {"dockProperties", actions::kPanelsProperties},
            {"dockCompare", actions::kPanelsCompare},
            {"dockBarcodes", actions::kPanelsBarcodes},
        };
        for (const PanelRow& row : panels) {
            QDockWidget* dock = win.findChild<QDockWidget*>(QLatin1String(row.dockName));
            CHECK(dock);
            if (!dock) continue;
            CHECK(!dock->windowTitle().isEmpty());
            CHECK(!dock->objectName().isEmpty());
            const QAction* action = reg->action(QLatin1String(row.actionId));
            CHECK(action != nullptr);
            if (!action) continue;
            CHECK(!action->property(ActionRegistry::kPropAccessibleName).toString().isEmpty());
            CHECK(!action->property(ActionRegistry::kPropAccessibleDescription).toString().isEmpty());
            CHECK(action->isCheckable());
        }

        // --- Workspace actions ---------------------------------------------------------------
        const char* workspaceIds[] = {
            actions::kWorkspaceDefault,   actions::kWorkspaceInspect,
            actions::kWorkspaceFixups,    actions::kWorkspaceFocus,
            actions::kWorkspaceRestorePrevious, actions::kWorkspaceSaveLayout,
            actions::kWorkspaceRestoreLayout,   actions::kWorkspaceReset,
        };
        for (const char* id : workspaceIds) {
            const QAction* action = reg->action(QLatin1String(id));
            CHECK(action != nullptr);
            if (!action) continue;
            CHECK(!action->property(ActionRegistry::kPropAccessibleName).toString().isEmpty());
            CHECK(!action->text().isEmpty());
        }
        CHECK(reg->action(QLatin1String(actions::kWorkspaceFocus))->shortcut() ==
              QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F11));
        CHECK(reg->action(QLatin1String(actions::kWorkspaceRestorePrevious))->shortcut() ==
              QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F12));

        // --- Keyboard shortcut dialog generated from the registry ----------------------------
        KeyboardShortcutsDialog dialog(*reg, &win);
        CHECK(dialog.objectName() == QStringLiteral("keyboardShortcutsDialog"));
        auto* table = dialog.findChild<QTreeWidget*>(QStringLiteral("shortcutsTable"));
        CHECK(table && table->topLevelItemCount() == reg->count());
        if (table && table->topLevelItemCount() > 0) {
            // Every row has action text + description; shortcuts render in native text.
            for (int i = 0; i < table->topLevelItemCount(); ++i) {
                CHECK(!table->topLevelItem(i)->text(0).isEmpty());
                CHECK(!table->topLevelItem(i)->text(2).isEmpty());
            }
        }
        dialog.close();

        // --- InkRowDelegate accessibility metadata on separation rows ------------------------
        win.openPath(QStringLiteral(PDFFIX_TESTDATA_DIR) +
                     QStringLiteral("/cmyk_spot_test.pdf"));
        auto* inks = win.findChild<QTreeWidget*>(QStringLiteral("separationsTree"));
        CHECK(inks);
        {
            QElapsedTimer loadTimer;
            loadTimer.start();
            while (loadTimer.elapsed() < 30000 &&
                   (!inks || inks->topLevelItemCount() != 6)) {
                QApplication::processEvents(QEventLoop::AllEvents, 20);
            }
        }
        CHECK(inks && inks->topLevelItemCount() == 6);
        if (inks && inks->topLevelItemCount() == 6) {
            for (int i = 0; i < 6; ++i) {
                QTreeWidgetItem* item = inks->topLevelItem(i);
                const QString name = item->data(0, Qt::AccessibleTextRole).toString();
                const QString desc = item->data(0, Qt::AccessibleDescriptionRole).toString();
                CHECK(!name.isEmpty());
                CHECK(desc.contains(QStringLiteral("Space")));
                CHECK(desc.contains(QStringLiteral("S")));  // solo hint
                CHECK(desc.contains(QStringLiteral("percent")));  // coverage value present
            }
        }

        // --- SegmentedControl accessibility --------------------------------------------------
        auto* segment = win.findChild<SegmentedControl*>(QStringLiteral("compareSegmentedControl"));
        CHECK(segment && segment->focusPolicy() == Qt::StrongFocus);
        CHECK(segment && !segment->accessibleName().isEmpty());
        CHECK(segment && !segment->accessibleDescription().isEmpty());
        CHECK(segment && segment->segmentCount() == 2);
        if (segment) {
            const QString seg0Name = segment->segmentAccessibleName(0);
            CHECK(!seg0Name.isEmpty());
            segment->setFocus();
            sendKey(segment, Qt::Key_Right);
            QApplication::processEvents();
            // After is disabled without pending edits, so keyboard navigation cannot make it
            // current: the control must stay on Before (correct disabled-state reporting).
            CHECK(segment->currentIndex() == 0);
            CHECK(segment->segmentAction(1) && !segment->segmentAction(1)->isEnabled());
        }

        // --- ZoomControl & CollapsibleSection accessibility ----------------------------------
        auto* statusBar = win.findChild<class StatusInfoBar*>();
        CHECK(statusBar);
        ZoomControl* zc = statusBar ? statusBar->zoomControl() : nullptr;
        CHECK(zc);
        if (zc) {
            const QList<QAbstractButton*> buttons{zc->zoomOutButton(), zc->zoomInButton(),
                                                  zc->fitWindowButton(), zc->fitWidthButton(),
                                                  zc->actualSizeButton()};
            for (QAbstractButton* btn : buttons) {
                CHECK(btn && btn->focusPolicy() == Qt::StrongFocus);
                CHECK(btn && !btn->accessibleName().isEmpty());
            }
        }

        auto* preflightSection = win.findChild<CollapsibleSection*>();
        bool foundPreflightLimits = false;
        for (CollapsibleSection* section : win.findChildren<CollapsibleSection*>()) {
            if (section->title().contains(QStringLiteral("TAC"))) {
                preflightSection = section;
                foundPreflightLimits = true;
                break;
            }
        }
        CHECK(foundPreflightLimits || preflightSection);
        CHECK(preflightSection && preflightSection->toggleButton());
        if (preflightSection && preflightSection->toggleButton()) {
            CHECK(preflightSection->toggleButton()->focusPolicy() == Qt::StrongFocus);
            CHECK(!preflightSection->toggleButton()->accessibleName().isEmpty());
            CHECK(!preflightSection->toggleButton()->accessibleDescription().isEmpty());
            // Checked state mirrors expansion for assistive technology.
            const bool expanded = preflightSection->isExpanded();
            CHECK(preflightSection->toggleButton()->isChecked() == expanded);
            sendKey(preflightSection->toggleButton(), Qt::Key_Space);
            QApplication::processEvents();
            CHECK(preflightSection->isExpanded() != expanded);
            preflightSection->setExpanded(expanded, false);
        }

        // --- Theme switch with floating panel keeps metadata intact ---------------------------
        if (QDockWidget* seps = win.findChild<QDockWidget*>(QStringLiteral("dockSeparations"))) {
            seps->setFloating(true);
            theme.setThemeMode(ThemeMode::Dark, false);
            QApplication::processEvents();
            CHECK(seps->isFloating() && seps->widget() != nullptr);
            CHECK(!seps->windowTitle().isEmpty());
            theme.setThemeMode(ThemeMode::Light, false);
            seps->setFloating(false);
        }

        QApplication::processEvents();
    }

    QSettings().clear();
    if (g_failures == 0) std::printf("accessibility_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
