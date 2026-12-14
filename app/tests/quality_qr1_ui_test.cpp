#include "export_tiff_test_support.h"
#include "MainWindow.h"
#include "ui/widgets/StatusInfoBar.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QProgressDialog>
#include <QSemaphore>
#include <QSettings>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>
#include <limits>
#include <thread>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct QualityQr1TestAccess {
    static void start(MainWindow& w) { w.startDocumentCheck(); }
    static bool running(const MainWindow& w) { return w.docBusy_; }
    static void cancel(MainWindow& w) { w.docCancel_.store(true); }
    static void hover(MainWindow& w, const QPointF& p) { w.onHoverPoint(p); }
    static QString hoverReadout(MainWindow& w) {
        w.onHoverPoint({w.page_.widthPx / 2.0, w.page_.heightPx / 2.0});
        return w.statusInfoBar_->readoutText();
    }
    static void loadPreview(MainWindow& w, const QString& path) {
        std::string error;
        CHECK(w.previewEngine_.loadDocument(path.toUtf8().toStdString(), &error));
        w.previewLoaded_ = true;
        ++w.previewRevision_;
    }
    static void invalidateSampling(MainWindow& w) {
        ++w.page_.samplingId;
        ++w.detailPage_.samplingId;
        CHECK(hoverReadout(w).contains("unavailable"));
        --w.detailPage_.samplingId;
        --w.page_.samplingId;
    }
    static bool sample(MainWindow& w, pdffix::InkSample* s) {
        return w.activeEngine()->sampleInk(w.page_, w.page_.widthPx / 2,
                                          w.page_.heightPx / 2, false, s);
    }
    static void holdWorker(MainWindow& w, QSemaphore& entered, std::atomic<bool>& usedEngine) {
        auto* engine = &w.engine_;
        auto* cancel = &w.docCancel_;
        w.docWatcher_.setFuture(QtConcurrent::run([engine, cancel, &entered, &usedEngine] {
            entered.release();
            while (!cancel->load()) std::this_thread::yield();
            pdffix::PageGeometry geometry;
            std::string error;
            usedEngine.store(engine->pageGeometry(0, &geometry, &error));
            return std::vector<pdffix::PageReport>{};
        }));
    }
};

template<class Done> void waitFor(Done done) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 30000)
        QApplication::processEvents(QEventLoop::AllEvents, 10);
    CHECK(done());
}

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QTemporaryDir temporary;
    CHECK(temporary.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temporary.path());
    QCoreApplication::setOrganizationName("QR1Test");
    QCoreApplication::setApplicationName("QR1Test");
    const auto path = temporary.filePath("many.pdf");
    tt::MiniPdf pdf;
    for (int i = 0; i < 32; ++i)
        pdf.page("1 0 0 0 k 0 0 200 200 re f 0 0 0 0 k BT /F 4 Tf 20 80 Td (reverse) Tj ET",
                 "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>");
    {
        std::ofstream file(path.toStdWString(), std::ios::binary);
        file << pdf.build();
        CHECK(file.good());
    }
    for (int iteration = 0; iteration < 12; ++iteration) {
        auto window = std::make_unique<MainWindow>();
        window->openPath(path);
        waitFor([&] { return !window->engineBusyForTest(); });
        pdffix::InkSample before, after;
        CHECK(QualityQr1TestAccess::sample(*window, &before));
        const auto beforeReadout = QualityQr1TestAccess::hoverReadout(*window);
        CHECK(beforeReadout.contains("C 100%") && beforeReadout.contains("K 0%") &&
              beforeReadout.contains("TAC 100%") && !beforeReadout.contains("unavailable"));
        QualityQr1TestAccess::invalidateSampling(*window);
        CHECK(QualityQr1TestAccess::hoverReadout(*window) == beforeReadout);
        if (iteration == 11) {
            // Production Before/After routing: an old base render must not be
            // sampled through the newly selected engine before its render arrives.
            QualityQr1TestAccess::loadPreview(*window, path);
            window->setPreviewViewForTest(true);
            CHECK(!QualityQr1TestAccess::sample(*window, &after));
            waitFor([&] { return !window->engineBusyForTest(); });
            CHECK(QualityQr1TestAccess::sample(*window, &after));
            CHECK(QualityQr1TestAccess::hoverReadout(*window) == beforeReadout);
            window->setPreviewViewForTest(false);
            CHECK(!QualityQr1TestAccess::sample(*window, &after));
            waitFor([&] { return !window->engineBusyForTest(); });
            CHECK(QualityQr1TestAccess::sample(*window, &after));
            CHECK(QualityQr1TestAccess::hoverReadout(*window) == beforeReadout);
        }
        // Nonfinite/out-of-int-range hover coordinates must never reach conversion.
        QualityQr1TestAccess::hover(*window, {std::numeric_limits<double>::quiet_NaN(), 0});
        QualityQr1TestAccess::hover(*window, {std::numeric_limits<double>::infinity(), 0});
        QualityQr1TestAccess::hover(*window, {1e100, 1e100});
        if (iteration < 4) {
            // Deterministic destructor test: the held worker cannot finish until
            // the destructor signals cancel, then still needs the engine alive.
            QSemaphore entered;
            std::atomic<bool> usedEngine{false};
            QualityQr1TestAccess::holdWorker(*window, entered, usedEngine);
            CHECK(entered.tryAcquire(1, 10000));
            window.reset();
            CHECK(usedEngine.load());
        } else {
            QualityQr1TestAccess::start(*window); // actual production all-pages path
            CHECK(QualityQr1TestAccess::running(*window));
            // Deleting the progress widget while the worker runs used to race
            // the worker's QPointer read. There is now no worker widget access.
            const auto dialogs = window->findChildren<QProgressDialog*>();
            CHECK(!dialogs.empty());
            delete dialogs.front();
            if (iteration % 3 == 0) {
                window.reset(); // close during actual preflight
            } else {
                if (iteration % 3 == 1) QualityQr1TestAccess::cancel(*window);
                waitFor([&] { return !QualityQr1TestAccess::running(*window); });
                CHECK(QualityQr1TestAccess::sample(*window, &after));
                CHECK(before.channelCount == after.channelCount && before.tac == after.tac);
                for (int c = 0; c < before.channelCount; ++c) CHECK(before.values[c] == after.values[c]);
                CHECK(QualityQr1TestAccess::hoverReadout(*window) == beforeReadout);
                // Reuse after cancelled/completed work must have fresh cancellation state.
                QualityQr1TestAccess::start(*window);
                QualityQr1TestAccess::cancel(*window);
                window.reset();
            }
        }
        QApplication::processEvents(); // flush stale queued completions after destruction
    }
    std::puts("QR-1 UI: 12 shutdown/cancel/progress-destruction cycles passed.");
}
