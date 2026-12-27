// User-defined keyboard shortcuts: the manager, two real windows and the dialog.
#include <QApplication>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <cstdio>

#include "MainWindow.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/actions/ShortcutManager.h"
#include "ui/dialogs/KeyboardShortcutsDialog.h"
#include "ui/theme/ThemeManager.h"

using librexpress::ui::KeyboardShortcutsDialog;
using librexpress::ui::ShortcutManager;
namespace actions = librexpress::ui::actions;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

/** Types a key into the editor the way a user does. */
void press(QWidget* target, Qt::Key key, Qt::KeyboardModifiers modifiers) {
    QKeyEvent down(QEvent::KeyPress, key, modifiers);
    QApplication::sendEvent(target, &down);
    QKeyEvent up(QEvent::KeyRelease, key, modifiers);
    QApplication::sendEvent(target, &up);
}

/** Answers the next message box; `accept` picks Reassign. */
void answerNextBox(bool accept, bool* seen) {
    QTimer::singleShot(100, qApp, [accept, seen] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box) return;
        *seen = true;
        if (accept) {
            box->findChild<QPushButton*>(QStringLiteral("reassignShortcutButton"))->click();
        } else {
            box->button(QMessageBox::Cancel)->click();
        }
    });
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressShortcutTest");
    QApplication::setApplicationName("LibreXpressShortcutTest");
    QTemporaryDir settingsDir;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
    librexpress::ui::ThemeManager::instance().initialize(&app);

    auto& shortcuts = ShortcutManager::instance();
    const QString open = QLatin1String(actions::kFileOpen);
    const QString save = QLatin1String(actions::kFileSave);
    const QString fit = QLatin1String(actions::kViewFit);
    const QString separations = QLatin1String(actions::kPanelsSeparations);
    const QKeySequence ctrlS(Qt::CTRL | Qt::Key_S);
    const QKeySequence ctrlK(Qt::CTRL | Qt::Key_K);
    const QKeySequence ctrlJ(Qt::CTRL | Qt::Key_J);

    // A change stored before the windows exist is applied when they register.
    {
        QSettings stored;
        stored.setValue("Shortcuts/view.fit", "Ctrl+J");
        stored.setValue("Shortcuts/no.such.command", "Ctrl+9");
        shortcuts.loadSettings(stored);
    }

    MainWindow first;
    MainWindow second;
    first.show();
    const auto* a = first.actionRegistry();
    const auto* b = second.actionRegistry();
    CHECK(a->action(fit)->shortcut() == ctrlJ);
    CHECK(b->action(fit)->shortcut() == ctrlJ);
    CHECK(shortcuts.defaultSequence(fit) == QKeySequence(Qt::CTRL | Qt::Key_0));
    // Panel keys are set after registration in MainWindow; they must be managed too.
    CHECK(shortcuts.defaultSequence(separations) == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_1));
    auto* fitButton = first.findChild<QToolButton*>(QStringLiteral("zoomFitButton"));
    CHECK(fitButton && fitButton->toolTip().contains(ctrlJ.toString(QKeySequence::NativeText)));

    // No two commands share a default.
    for (const QString& id : a->allIds()) {
        CHECK(shortcuts.findConflict(shortcuts.sequence(id), id).isEmpty());
    }

    // Conflicts: refused without force, moved with it, in every window.
    int changes = 0;
    QObject::connect(&shortcuts, &ShortcutManager::shortcutChanged, &app, [&changes] { ++changes; });
    CHECK(shortcuts.findConflict(ctrlS) == save);
    CHECK(shortcuts.findConflict(ctrlS, save).isEmpty());
    CHECK(shortcuts.findConflict(QKeySequence()).isEmpty());
    CHECK(!shortcuts.setShortcut(open, ctrlS));
    CHECK(changes == 0);
    CHECK(shortcuts.setShortcut(open, ctrlS, true));
    CHECK(changes == 2);
    CHECK(a->action(open)->shortcut() == ctrlS);
    CHECK(b->action(open)->shortcut() == ctrlS);
    CHECK(a->action(save)->shortcut().isEmpty());
    CHECK(a->action(open)->toolTip().contains(ctrlS.toString(QKeySequence::NativeText)));
    CHECK(a->action(open)->toolTip().count(QLatin1Char('(')) == 1);
    CHECK(!a->action(save)->toolTip().contains(QLatin1Char('(')));

    // Only changes are stored, and they survive a reload.
    {
        QSettings stored;
        shortcuts.saveSettings(stored);
        stored.beginGroup("Shortcuts");
        CHECK(stored.value("file.open").toString() == QStringLiteral("Ctrl+S"));
        CHECK(stored.contains("file.save") && stored.value("file.save").toString().isEmpty());
        CHECK(stored.value("no.such.command").toString() == QStringLiteral("Ctrl+9"));
        CHECK(!stored.contains("file.close"));
        stored.endGroup();
        shortcuts.resetAll();
        CHECK(a->action(save)->shortcut() == ctrlS);
        shortcuts.loadSettings(stored);
        CHECK(a->action(open)->shortcut() == ctrlS);
        CHECK(a->action(save)->shortcut().isEmpty());
    }

    // Resetting one command takes its default back.
    shortcuts.resetToDefault(save);
    CHECK(a->action(save)->shortcut() == ctrlS);
    CHECK(a->action(open)->shortcut().isEmpty());
    shortcuts.resetAll();
    CHECK(a->action(open)->shortcut() == QKeySequence(QKeySequence::Open));
    CHECK(a->action(fit)->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_0));

    // A window that closed is forgotten; the next change still works.
    {
        MainWindow third;
        CHECK(third.actionRegistry()->action(save)->shortcut() == ctrlS);
    }
    CHECK(shortcuts.setShortcut(save, ctrlK));
    CHECK(a->action(save)->shortcut() == ctrlK);
    shortcuts.resetAll();

    // The dialog.
    {
        KeyboardShortcutsDialog dialog(*a, &first);
        dialog.show();
        dialog.activateWindow();
        auto* table = dialog.findChild<QTreeWidget*>(QStringLiteral("shortcutsTable"));
        CHECK(table && table->topLevelItemCount() == a->count());
        auto* openEdit = dialog.findChild<QKeySequenceEdit*>(QStringLiteral("shortcutEdit_file.open"));
        auto* saveEdit = dialog.findChild<QKeySequenceEdit*>(QStringLiteral("shortcutEdit_file.save"));
        CHECK(openEdit && saveEdit);
        if (openEdit && saveEdit) {
            openEdit->setFocus();
            press(openEdit, Qt::Key_K, Qt::ControlModifier);
            QApplication::processEvents();
            CHECK(a->action(open)->shortcut() == ctrlK);
            CHECK(QSettings().value("Shortcuts/file.open").toString() == QStringLiteral("Ctrl+K"));

            // Keeping the old key: nothing moves and the editor shows the old value again.
            bool asked = false;
            answerNextBox(false, &asked);
            openEdit->setFocus();
            press(openEdit, Qt::Key_S, Qt::ControlModifier);
            QApplication::processEvents();
            CHECK(asked);
            CHECK(openEdit->keySequence() == ctrlK);
            CHECK(a->action(save)->shortcut() == ctrlS);

            asked = false;
            answerNextBox(true, &asked);
            openEdit->setFocus();
            press(openEdit, Qt::Key_S, Qt::ControlModifier);
            QApplication::processEvents();
            CHECK(asked);
            CHECK(a->action(open)->shortcut() == ctrlS);
            CHECK(saveEdit->keySequence().isEmpty());

            // The clear button removes the key.
            auto* line = openEdit->findChild<QLineEdit*>();
            auto* clear = line ? line->findChild<QToolButton*>() : nullptr;
            CHECK(clear);
            if (clear) clear->click();
            QApplication::processEvents();
            CHECK(a->action(open)->shortcut().isEmpty());
            CHECK(b->action(open)->shortcut().isEmpty());

            dialog.findChild<QPushButton*>(QStringLiteral("resetAllShortcutsButton"))->click();
            CHECK(a->action(save)->shortcut() == ctrlS);
            CHECK(saveEdit->keySequence() == ctrlS);
            CHECK(openEdit->keySequence() == QKeySequence(QKeySequence::Open));
            QSettings stored;
            stored.beginGroup("Shortcuts");
            CHECK(stored.childKeys().isEmpty());
        }
    }

    if (g_failures == 0) std::printf("shortcut_manager_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
