// Preflight panel > Check PDF/X-4...: the button opens a result window that never claims conformance.
#include "MainWindow.h"

#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTreeWidget>

#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(int argc, char** argv) {
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("LibreXpressTest"));
    app.setApplicationName(QStringLiteral("pdfx_ui_test"));
    QSettings().clear();

    MainWindow window;
    window.show();
    auto* button = window.findChild<QPushButton*>(QStringLiteral("pdfxCheckButton"));
    CHECK(button);
    CHECK(!button->isEnabled());

    window.openPath(QStringLiteral(PDFFIX_TESTDATA_DIR "/clean.pdf"));
    QElapsedTimer clock;
    clock.start();
    while (!button->isEnabled() && clock.elapsed() < 30000) app.processEvents(QEventLoop::AllEvents, 50);
    CHECK(button->isEnabled());

    button->click();
    QDialog* dialog = nullptr;
    while (!dialog && clock.elapsed() < 60000) {
        app.processEvents(QEventLoop::AllEvents, 50);
        dialog = window.findChild<QDialog*>(QStringLiteral("pdfxResultDialog"));
    }
    CHECK(dialog);
    const QString summary = dialog->findChild<QLabel*>(QStringLiteral("pdfxSummary"))->text();
    CHECK(summary.contains(QStringLiteral("not a certification")));
    auto* tree = dialog->findChild<QTreeWidget*>(QStringLiteral("pdfxTree"));
    CHECK(tree && tree->topLevelItemCount() == 28);
    std::puts("PDF/X-4 window test passed.");
    return 0;
}
