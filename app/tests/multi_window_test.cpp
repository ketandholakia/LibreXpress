// One window per PDF: which window a file opens in, the Window menu, what a new window takes over
// from the current one, and closing one window without disturbing the others.

#include "export_tiff_test_support.h"
#include "ImageInventoryController.h"
#include "MainWindow.h"
#include "ui/actions/ActionRegistry.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QSemaphore>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent/QtConcurrent>

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

#define CHECK(x)                                                                          \
    do {                                                                                  \
        if (!(x)) {                                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);             \
            std::exit(1);                                                                 \
        }                                                                                 \
    } while (0)

namespace acts = librexpress::ui::actions;

struct MultiWindowTestAccess {
    static QString path(const MainWindow* w) { return w->currentPath_; }
    static bool shown(const MainWindow* w) { return w->havePage_ && !w->busy_; }
    static pdffix::PreflightProfile& profile(MainWindow* w) { return w->activeProfile_; }
    static void addRule(MainWindow* w) { w->rules_.push_back({}); }
    static size_t ruleCount(const MainWindow* w) { return w->rules_.size(); }
    static float cyanCoverage(const MainWindow* w) {
        for (const auto& plane : w->page_.planes)
            if (plane.kind == pdffix::kInkCyan) return plane.coveragePercent / 100.0f;
        return -1.0f;
    }
    static QStringList windowMenu(MainWindow* w) {
        w->rebuildWindowMenu();
        QStringList texts;
        for (const QAction* a : w->windowMenu_->actions())
            texts << (a->isChecked() ? QStringLiteral("*") : QString()) + a->text();
        return texts;
    }
    static void triggerWindow(MainWindow* w, int i) {
        w->rebuildWindowMenu();
        w->windowMenu_->actions().at(i)->trigger();
    }
    static void drop(MainWindow* w, const QStringList& paths) {
        QMimeData mime;
        QList<QUrl> urls;
        for (const QString& p : paths) urls << QUrl::fromLocalFile(p);
        mime.setUrls(urls);
        QDropEvent event(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        w->dropEvent(&event);
    }
    /** A save that runs until `gate` is released. */
    static void startSlowSave(MainWindow* w, QSemaphore* gate) {
        w->fixupBusy_ = true;
        w->fixupWatcher_.setFuture(QtConcurrent::run([gate] {
            gate->acquire();
            return MainWindow::FixupTaskResult{};
        }));
    }
};
using A = MultiWindowTestAccess;

static bool waitFor(const std::function<bool()>& done, int timeoutMs = 20000) {
    QElapsedTimer t;
    t.start();
    while (!done()) {
        if (t.elapsed() > timeoutMs) return false;
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    return true;
}

static void writeFile(const QString& path, const std::string& data) {
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly));
    CHECK(f.write(data.data(), qint64(data.size())) == qint64(data.size()));
}

static std::string solidCyan(const char* amount, int pages = 1) {
    tt::MiniPdf pdf;
    for (int i = 0; i < pages; ++i) pdf.page(std::string(amount) + " 0 0 0 k 0 0 200 200 re f\n");
    return pdf.build();
}

/** Answers the next message box and returns its text through `text`. */
static void answerNext(QMessageBox::StandardButton button, QString* text) {
    auto* timer = new QTimer(qApp);
    QObject::connect(timer, &QTimer::timeout, timer, [=] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box) return;
        timer->deleteLater();
        *text = box->text();
        box->button(button)->click();
    });
    timer->start(10);
}

static bool allShown() {
    for (const MainWindow* w : MainWindow::openWindows())
        if (!A::path(w).isEmpty() && !A::shown(w)) return false;
    return true;
}

/**
 * Several PDFs at once from a maximized window with a saved panel layout, also before that window has
 * settled, which is what `LibreXpress.exe a.pdf b.pdf c.pdf` does. Qt only crashed here on a real
 * display, so CTest runs this part ("multi_window_test several") without the offscreen platform.
 */
static int testSeveralAtOnce(const QTemporaryDir& dir) {
    QStringList paths;
    for (int i = 0; i < 4; ++i) {
        paths << dir.filePath(QStringLiteral("several%1.pdf").arg(i));
        writeFile(paths.last(), solidCyan("0.5"));
    }
    QPointer<MainWindow> window = MainWindow::createWindow();
    window->showMaximized();
    CHECK(!waitFor([] { return false; }, 500));
    window->close();  // saves the layout
    CHECK(waitFor([&] { return window.isNull(); }));

    for (const bool settled : {false, true}) {
        window = MainWindow::createWindow();
        window->show();
        CHECK(window->isMaximized());
        if (settled) CHECK(!waitFor([] { return false; }, 500));
        window->openFiles(paths);
        CHECK(MainWindow::openWindows().size() == paths.size());
        CHECK(waitFor(allShown));
        for (const MainWindow* w : MainWindow::openWindows()) CHECK(w->isVisible());
        MainWindow::deleteAllWindows();
    }
    std::printf("multi_window_test several: all passed\n");
    return 0;
}

int main(int argc, char** argv) {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    if (app.arguments().contains(QStringLiteral("several"))) return testSeveralAtOnce(dir);

    CHECK(QDir(dir.path()).mkdir(QStringLiteral("other")));
    const QString a = dir.filePath(QStringLiteral("a.pdf"));
    const QString b = dir.filePath(QStringLiteral("b & c.pdf"));
    const QString c = dir.filePath(QStringLiteral("c.pdf"));
    const QString a2 = dir.filePath(QStringLiteral("other/a.pdf"));
    const QString broken = dir.filePath(QStringLiteral("broken.pdf"));
    writeFile(a, solidCyan("0.2"));
    writeFile(b, solidCyan("0.6"));
    writeFile(c, solidCyan("1"));
    writeFile(a2, solidCyan("0.8"));
    writeFile(broken, "not a pdf");

    // The first file uses the empty window.
    QPointer<MainWindow> first = MainWindow::createWindow();
    first->show();
    first->openFiles({a});
    CHECK(MainWindow::openWindows().size() == 1);
    CHECK(waitFor(allShown));

    // A new window takes over the profile with its unsaved edits, and the View/Print choice.
    A::profile(first).limits.maxTacPercent = 237.0f;
    first->setRenderUsageForTest(pdffix::RenderUsage::Print);
    CHECK(waitFor(allShown));

    // The second file gets its own window and the first keeps its document.
    first->openFiles({b});
    CHECK(MainWindow::openWindows().size() == 2);
    QPointer<MainWindow> second = MainWindow::openWindows().at(1);
    CHECK(QFileInfo(A::path(first)) == QFileInfo(a) && QFileInfo(A::path(second)) == QFileInfo(b));
    CHECK(second->isVisible() && second->pos() != first->pos());
    CHECK(A::profile(second).limits.maxTacPercent == 237.0f);
    CHECK(second->renderUsageForTest() == pdffix::RenderUsage::Print);
    CHECK(waitFor(allShown));

    // Each window shows the ink of its own file.
    CHECK(std::abs(A::cyanCoverage(first) - 0.2f) < 0.02f);
    CHECK(std::abs(A::cyanCoverage(second) - 0.6f) < 0.02f);

    // Opening a file that is already open keeps its window, whatever the path looks like.
    A::addRule(first);
    second->openFiles({dir.filePath(QStringLiteral("other/../a.pdf"))});
    CHECK(MainWindow::openWindows().size() == 2 && A::ruleCount(first) == 1);

    // Several files at once, one repeated and one broken: one message, and no empty window left over.
    QString message;
    answerNext(QMessageBox::Ok, &message);
    A::drop(second, {c, a2, c, broken});
    CHECK(message.contains(QStringLiteral("broken.pdf")) && !message.contains(QStringLiteral("a.pdf")));
    CHECK(MainWindow::openWindows().size() == 4);
    CHECK(waitFor(allShown));
    for (const MainWindow* w : MainWindow::openWindows()) CHECK(!A::path(w).isEmpty());
    CHECK(std::abs(A::cyanCoverage(MainWindow::openWindows().at(2)) - 1.0f) < 0.02f);
    CHECK(std::abs(A::cyanCoverage(MainWindow::openWindows().at(3)) - 0.8f) < 0.02f);
    CHECK(std::abs(A::cyanCoverage(first) - 0.2f) < 0.02f);

    // The Window menu lists them all, marks its own, and tells files of the same name apart.
    const QStringList menu = A::windowMenu(second);
    CHECK(menu.size() == 4);
    CHECK(menu[0].startsWith(QStringLiteral("&1 a.pdf - ")) && menu[3].startsWith(QStringLiteral("&4 a.pdf - ")));
    CHECK(menu[3].endsWith(QStringLiteral("other")));
    CHECK(menu[1] == QStringLiteral("*&2 b && c.pdf") && menu[2] == QStringLiteral("&3 c.pdf"));
    first->showMinimized();
    A::triggerWindow(second, 0);
    CHECK(!first->isMinimized() && first->isVisible());

    // A file that changed on disk is read again; unsaved replacements are only lost after a yes.
    writeFile(a, solidCyan("0.9", 2));
    answerNext(QMessageBox::No, &message);
    second->openFiles({a});
    CHECK(message.contains(QStringLiteral("changed on disk")) && A::ruleCount(first) == 1);
    answerNext(QMessageBox::Yes, &message);
    second->openFiles({a});
    CHECK(A::ruleCount(first) == 0);
    CHECK(waitFor(allShown));
    CHECK(std::abs(A::cyanCoverage(first) - 0.9f) < 0.02f);

    // Closing a window that is still saving returns at once; the save ends before it is deleted.
    QSemaphore gate;
    A::startSlowSave(second, &gate);
    QElapsedTimer closing;
    closing.start();
    second->actionRegistry()->action(QString::fromLatin1(acts::kFileClose))->trigger();
    CHECK(closing.elapsed() < 2000);
    CHECK(second && !second->isVisible());
    CHECK(MainWindow::openWindows().size() == 3 && !MainWindow::openWindows().contains(second));
    CHECK(A::windowMenu(first).size() == 3);
    CHECK(!waitFor([&] { return second.isNull(); }, 300));  // still saving
    // Its file is free to open again meanwhile, in a new window.
    first->openFiles({b});
    CHECK(MainWindow::openWindows().size() == 4);
    CHECK(waitFor(allShown));
    gate.release();
    CHECK(waitFor([&] { return second.isNull(); }));
    CHECK(std::abs(A::cyanCoverage(first) - 0.9f) < 0.02f);

    // Closing while a page renders does not disturb the others.
    QPointer<MainWindow> last = MainWindow::openWindows().last();
    last->openPath(c);
    last->close();
    CHECK(waitFor([&] { return last.isNull(); }));
    CHECK(MainWindow::openWindows().size() == 3);

    // Quit asks when another window has unsaved replacements, then closes everything.
    A::addRule(MainWindow::openWindows().at(1));
    QAction* quit = first->actionRegistry()->action(QString::fromLatin1(acts::kFileQuit));
    answerNext(QMessageBox::No, &message);
    quit->trigger();
    CHECK(message.contains(QStringLiteral("c.pdf")) && MainWindow::openWindows().size() == 3);
    answerNext(QMessageBox::Yes, &message);
    quit->trigger();
    CHECK(MainWindow::openWindows().isEmpty());
    MainWindow::deleteAllWindows();
    CHECK(first.isNull());

    std::printf("multi_window_test: all passed\n");
    return 0;
}
