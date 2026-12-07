#include <QApplication>
#include <QCommandLineParser>

#include "MainWindow.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("pdffix");
    QApplication::setOrganizationName("pdffix");

    QCommandLineParser parser;
    parser.setApplicationDescription("PDF separation inspector");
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
