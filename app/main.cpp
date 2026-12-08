#include <QApplication>
#include <QCommandLineParser>
#include <QSettings>

#include "MainWindow.h"
#include "SettingsMigration.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("LibreXpress");
    QApplication::setOrganizationName("LibreXpress");

    // Settings used to live under pdffix/pdffix_desktop; import them once.
    {
        QSettings legacy("pdffix", "pdffix_desktop");
        QSettings current;
        librexpress::migrateLegacySettings(legacy, current);
    }

    QCommandLineParser parser;
    parser.setApplicationDescription("LibreXpress - PDF separation inspector and prepress fix-up tool");
    parser.addHelpOption();
    parser.addPositionalArgument("file", "PDF file to open.");
    parser.process(app);

    MainWindow window;
    window.resize(1500, 880);
    window.show();

    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty()) {
        window.openPath(args.first());
    }
    return app.exec();
}
