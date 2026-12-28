#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QIcon>
#include <QPixmap>
#include <QPointer>
#include <QScreen>
#include <QSettings>
#include <QSplashScreen>
#include <QTimer>

#include <algorithm>
#include <memory>

#include "MainWindow.h"
#include "SettingsMigration.h"
#include "SplashScreen.h"
#include "ui/actions/ShortcutManager.h"
#include "ui/dialogs/SettingsDialog.h"
#include "ui/theme/ThemeManager.h"

namespace {
// The splash stays up at least this long so it does not just flash on a fast start.
constexpr int kMinSplashMs = 1000;
}  // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("LibreXpress");
    QApplication::setOrganizationName("LibreXpress");
    // Embedded multi-size icon: window chrome, taskbar, dialogs and floating docks.
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/librexpress/LibreXpress.ico")));

    // Settings used to live under pdffix/pdffix_desktop; import them once.
    {
        QSettings legacy("pdffix", "pdffix_desktop");
        QSettings current;
        librexpress::migrateLegacySettings(legacy, current);
    }

    QCommandLineParser parser;
    parser.setApplicationDescription("LibreXpress - PDF separation inspector and prepress fix-up tool");
    parser.addHelpOption();
    QCommandLineOption noSplash("no-splash", "Do not show the splash screen.");
    parser.addOption(noSplash);
    parser.addPositionalArgument("files", "PDF files to open, each in its own window.", "[files...]");
    parser.process(app);

    // Show the splash before the theme is applied and the main window is built (the slow part
    // of starting up). Each step it reports is one that is about to run.
    QElapsedTimer splashClock;
    std::unique_ptr<QSplashScreen> splash;
    QImage splashBackground;
    if (!parser.isSet(noSplash) &&
        QSettings().value(librexpress::ui::SettingsDialog::kShowSplashKey, true).toBool()) {
        const QScreen* screen = app.primaryScreen();
        splashBackground = librexpress::buildSplashBackground(
            QStringLiteral(LIBREXPRESS_VERSION), screen ? screen->devicePixelRatio() : 1.0,
            librexpress::splashScaleFor(screen ? screen->availableSize() : QSize()));
        if (!splashBackground.isNull()) {
            splash = std::make_unique<QSplashScreen>(QPixmap::fromImage(splashBackground));
            splash->show();
            splashClock.start();
        }
    }
    const MainWindow::StartupProgress progress = [&](const QString& step, int percent) {
        if (!splash) return;
        splash->setPixmap(QPixmap::fromImage(
            librexpress::drawSplashProgress(splashBackground, step, percent)));
        splash->repaint();
        app.processEvents(QEventLoop::ExcludeUserInputEvents);  // paint it now
    };

    progress(QStringLiteral("Applying theme…"), 5);
    librexpress::ui::ThemeManager::instance().initialize(&app);
    progress(QStringLiteral("Loading keyboard shortcuts…"), 15);
    {
        QSettings settings;
        librexpress::ui::ShortcutManager::instance().loadSettings(settings);
    }

    const QPointer<MainWindow> window = MainWindow::createWindow(nullptr, progress);
    window->resize(1500, 880);
    window->show();

    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty()) {
        progress(QStringLiteral("Opening documents…"), 90);
        window->openFiles(args);
    }
    progress(QStringLiteral("Workspace ready"), 100);

    if (splash) {
        splash->raise();
        // Close the splash once the minimum time has passed; the window is already visible.
        const int remaining = std::max(0, kMinSplashMs - int(splashClock.elapsed()));
        QSplashScreen* raw = splash.get();
        QTimer::singleShot(remaining, raw, [raw, window] {
            if (window) raw->finish(window);
            else raw->close();
        });
    }
    const int result = app.exec();
    MainWindow::deleteAllWindows();
    return result;
}
