// Offscreen smoke test: builds the whole window, opens a PDF and exercises the controls.
// It is the safety net for the UI modernization: every phase must keep it green.
#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QLineEdit>
#include <QSettings>
#include <QTabWidget>
#include <QTreeWidget>

#include <cstdio>
#include <cstdlib>

#include "MainWindow.h"

namespace {

int g_failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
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

// Interactive widgets must be nameable by assistive technology: visible text, an accessible
// name or a tooltip. Reported always; enforced once kEnforceAccessibility is switched on.
constexpr bool kEnforceAccessibility = false;

int countUnlabelled(QWidget* root) {
    int unlabelled = 0;
    const auto check = [&](QWidget* w, const QString& text) {
        if (!w->isVisible()) return;
        if (!w->accessibleName().isEmpty() || !text.isEmpty() || !w->toolTip().isEmpty()) return;
        std::printf("  unlabelled: %s '%s'\n", w->metaObject()->className(),
                    qPrintable(w->objectName()));
        ++unlabelled;
    };
    for (auto* b : root->findChildren<QAbstractButton*>()) check(b, b->text());
    for (auto* c : root->findChildren<QComboBox*>()) check(c, c->currentText().isEmpty() ? QString() : QStringLiteral("x"));
    for (auto* s : root->findChildren<QAbstractSpinBox*>()) check(s, QString());
    return unlabelled;
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    // The offscreen plugin has no system font database on Windows; without this every
    // glyph in the screenshots is a placeholder box.
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressUiTest");
    QApplication::setApplicationName("LibreXpressUiTest");
    QSettings().clear();

    const QString grabDir = qEnvironmentVariable("LX_UI_GRAB_DIR");
    const auto grab = [&](QWidget* w, const QString& name) {
        if (!grabDir.isEmpty()) w->grab().save(QDir(grabDir).filePath(name + QStringLiteral(".png")));
    };

    {
        MainWindow window;
        window.resize(1500, 900);
        window.show();

        auto* tabs = window.findChild<QTabWidget*>(QStringLiteral("toolTabs"));
        CHECK(tabs != nullptr);
        CHECK(tabs && tabs->count() >= 4);

        // The empty window is usable and screenshot-able.
        grab(&window, QStringLiteral("empty"));

        window.openPath(QStringLiteral(PDFFIX_TESTDATA_DIR "/cmyk_spot_test.pdf"));
        auto* inks = window.findChild<QTreeWidget*>(QStringLiteral("separationsTree"));
        CHECK(inks != nullptr);
        const bool loaded = inks && waitFor([&] { return inks->topLevelItemCount() == 6; }, 30000);
        CHECK(loaded);
        QApplication::processEvents();

        for (int i = 0; tabs && i < tabs->count(); ++i) {
            tabs->setCurrentIndex(i);
            QApplication::processEvents();
            grab(&window, QStringLiteral("tab%1").arg(i));
        }

        // Toggle every plain check box twice (overlays, preflight options, fix-ups).
        for (auto* box : window.findChildren<QCheckBox*>()) {
            if (!box->isEnabled()) continue;
            box->click();
            QApplication::processEvents();
            box->click();
            QApplication::processEvents();
        }

        // Before / After preview: pending edits enable After, After shows the preview.
        auto* before = window.findChild<QAction*>(QStringLiteral("actionBefore"));
        auto* after = window.findChild<QAction*>(QStringLiteral("actionAfter"));
        auto* live = window.findChild<QAction*>(QStringLiteral("actionLive"));
        auto* hairlines = window.findChild<QCheckBox*>(QStringLiteral("fixHairlines"));
        CHECK(before && after && live && hairlines);
        if (before && after && live && hairlines) {
            // Start from a known state: no fix-up ticked.
            if (hairlines->isChecked()) hairlines->setChecked(false);
            QApplication::processEvents();
            CHECK(!after->isEnabled());
            CHECK(before->isChecked());

            hairlines->setChecked(true);
            QApplication::processEvents();
            CHECK(after->isEnabled());
            after->trigger();
            const bool previewShown =
                waitFor([&] { return window.windowTitle().contains(QStringLiteral("PREVIEW")); }, 60000);
            CHECK(previewShown);
            grab(&window, QStringLiteral("after"));

            before->trigger();
            waitFor([] { return false; }, 300);
            CHECK(!window.windowTitle().contains(QStringLiteral("PREVIEW")));

            hairlines->setChecked(false);
            QApplication::processEvents();
            CHECK(!after->isEnabled());
        }
        grab(&window, QStringLiteral("final"));

        const int unlabelled = countUnlabelled(&window);
        std::printf("ui_smoke_test: %d unlabelled interactive widget(s)\n", unlabelled);
        if (kEnforceAccessibility) CHECK(unlabelled == 0);

        // Let background jobs (preview, renders) drain before the window is destroyed.
        waitFor([] { return false; }, 500);
    }

    QSettings().clear();
    if (g_failures == 0) std::printf("ui_smoke_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
