#include <QApplication>
#include <QColor>
#include <QCommandLineParser>
#include <QElapsedTimer>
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

    librexpress::ui::ThemeManager::instance().initialize(&app);
    {
        QSettings settings;
        librexpress::ui::ShortcutManager::instance().loadSettings(settings);
    }

    QCommandLineParser parser;
    parser.setApplicationDescription("LibreXpress - PDF separation inspector and prepress fix-up tool");
    parser.addHelpOption();
    QCommandLineOption noSplash("no-splash", "Do not show the splash screen.");
    parser.addOption(noSplash);
    parser.addPositionalArgument("files", "PDF files to open, each in its own window.", "[files...]");
    parser.process(app);

    // Show the splash before the main window is built (that is the slow part of starting up).
    QElapsedTimer splashClock;
    std::unique_ptr<QSplashScreen> splash;
    if (!parser.isSet(noSplash)) {
        const qreal dpr = app.primaryScreen() ? app.primaryScreen()->devicePixelRatio() : 1.0;
        const QImage image = librexpress::buildSplashImage(dpr);
        if (!image.isNull()) {
            splash = std::make_unique<QSplashScreen>(QPixmap::fromImage(image));
            splash->showMessage(QStringLiteral("Starting LibreXpress…"),
                                Qt::AlignBottom | Qt::AlignHCenter, QColor(90, 90, 90));
            splash->show();
            splashClock.start();
            app.processEvents();  // paint it now, before the window is constructed
        }
    }

    const QPointer<MainWindow> window = MainWindow::createWindow();
    window->resize(1500, 880);
    window->show();

    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty()) {
        window->openFiles(args);
    }

    if (splash) {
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
