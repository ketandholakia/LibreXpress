// File > Print...: size, position, turning, shrinking, page choice and refusals, checked in the printed PDF.
#include "MainWindow.h"
#include "PageGeometry.h"
#include "PlateCompositor.h"
#include "PrintJob.h"
#include "ui/actions/ActionRegistry.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QPageRanges>
#include <QPrinter>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cstdio>
#include <optional>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

namespace {

constexpr double kA4Width = 595.276, kA4Height = 841.89;

/** Pages of the given sizes; the top-left quarter of each is solid black. */
void writePdf(const QString& path, const std::vector<QSize>& pages) {
    QByteArray out = "%PDF-1.4\n";
    std::vector<qsizetype> offsets;
    const auto object = [&](const QByteArray& body) {
        offsets.push_back(out.size());
        out += QByteArray::number(int(offsets.size())) + " 0 obj\n" + body + "\nendobj\n";
    };
    QByteArray kids;
    for (size_t i = 0; i < pages.size(); ++i) kids += QByteArray::number(int(3 + 2 * i)) + " 0 R ";
    object("<</Type/Catalog/Pages 2 0 R>>");
    object("<</Type/Pages/Count " + QByteArray::number(int(pages.size())) + "/Kids[" + kids + "]>>");
    for (size_t i = 0; i < pages.size(); ++i) {
        const int w = pages[i].width(), h = pages[i].height();
        object(QString("<</Type/Page/Parent 2 0 R/MediaBox[0 0 %1 %2]/Resources<<>>/Contents %3 0 R>>")
                   .arg(w).arg(h).arg(4 + 2 * i).toLatin1());
        const QByteArray content = QString("0 0 0 1 k 0 %1 %2 %1 re f").arg(h / 2).arg(w / 2).toLatin1();
        object("<</Length " + QByteArray::number(content.size()) + ">>stream\n" + content + "\nendstream");
    }
    const qsizetype xref = out.size();
    out += "xref\n0 " + QByteArray::number(int(offsets.size() + 1)) + "\n0000000000 65535 f \n";
    for (const qsizetype offset : offsets) out += QByteArray::number(offset).rightJustified(10, '0') + " 00000 n \n";
    out += "trailer<</Root 1 0 R/Size " + QByteArray::number(int(offsets.size() + 1)) + ">>\nstartxref\n" +
           QByteArray::number(xref) + "\n%%EOF\n";
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) file.write(out);
}

std::unique_ptr<QPrinter> a4Printer(const QString& output) {
    auto printer = std::make_unique<QPrinter>(QPrinter::HighResolution);
    printer->setOutputFormat(QPrinter::PdfFormat);
    printer->setOutputFileName(output);
    printer->setPageSize(QPageSize(QPageSize::A4));
    printer->setPageMargins(QMarginsF(10, 10, 10, 10), QPageLayout::Millimeter);
    printer->setResolution(600);
    return printer;
}

template <typename Done> bool waitFor(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 60000) QApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

struct Run {
    std::optional<PrintJob::Outcome> outcome;
    QString error;
    int asked = 0;
};

Run print(const QString& input, std::vector<int> pages, const QString& output, PrintJob::TooLarge answer) {
    Run run;
    PrintJob::Source source;
    source.path = input;
    source.pages = std::move(pages);
    source.askTooLarge = [&](int count) { run.asked = count; return answer; };
    PrintJob job(std::move(source), a4Printer(output));
    QObject::connect(&job, &PrintJob::finished, [&](PrintJob::Outcome outcome, const QString& error, const QStringList&) {
        run.outcome = outcome;
        run.error = error;
    });
    job.start();
    waitFor([&] { return run.outcome.has_value(); });
    std::printf("print: outcome %d, asked %d %s\n", run.outcome ? int(*run.outcome) : -1, run.asked, qPrintable(run.error));
    return run;
}

/** The bounding box, in points, of what was printed on a page; also requires it to be filled solid. */
QRectF inkBox(const QString& path, int page, int* pageCount = nullptr) {
    pdffix::PdfSeparationEngine engine;
    pdffix::PageSeparation plates;
    std::string error;
    if (!engine.loadDocument(path.toUtf8().toStdString(), &error) || !engine.extractPage(page, 1191, &plates, &error)) {
        std::fprintf(stderr, "cannot read the print: %s\n", error.c_str());
        return {};
    }
    if (pageCount) *pageCount = engine.pageCount();
    QImage image(plates.widthPx, plates.heightPx, QImage::Format_RGBA8888);
    pdffix::compositeRgba(plates, pdffix::makePlateStyles(plates, {}), {}, image.bits(), size_t(image.bytesPerLine()));
    QRect box;
    qint64 dark = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (qGray(image.pixel(x, y)) < 128) { box |= QRect(x, y, 1, 1); ++dark; }
    if (dark < qint64(box.width()) * box.height() * 99 / 100) {
        std::fprintf(stderr, "the printed rectangle has gaps\n");
        return {};
    }
    const double pt = plates.pageWidthPt / plates.widthPx;
    return QRectF(box.x() * pt, box.y() * pt, box.width() * pt, box.height() * pt);
}

bool near(const QRectF& got, const QRectF& wanted) {
    const bool ok = std::abs(got.left() - wanted.left()) < 1 && std::abs(got.top() - wanted.top()) < 1 &&
                    std::abs(got.right() - wanted.right()) < 1 && std::abs(got.bottom() - wanted.bottom()) < 1;
    if (!ok) std::fprintf(stderr, "got %.1f %.1f %.1f x %.1f, wanted %.1f %.1f %.1f x %.1f\n", got.x(), got.y(),
                          got.width(), got.height(), wanted.x(), wanted.y(), wanted.width(), wanted.height());
    return ok;
}

}  // namespace

int main(int argc, char** argv) {
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("LibreXpressTest"));
    app.setApplicationName(QStringLiteral("print_test"));
    QSettings().clear();

    QTemporaryDir folder;
    CHECK(folder.isValid());
    const auto file = [&](const char* name) { return folder.filePath(QString::fromLatin1(name)); };
    const QString input = file("in.pdf");
    // 1: a label. 2: fits A4 only when turned. 3: too large. 4: exactly A4, rounded up.
    writePdf(input, {{200, 100}, {800, 400}, {1200, 600}, {596, 842}});
    using TooLarge = PrintJob::TooLarge;
    using Outcome = PrintJob::Outcome;

    // Real size, centred, nothing asked.
    Run run = print(input, {0, 1, 3}, file("size.pdf"), TooLarge::Cancel);
    CHECK(run.outcome == Outcome::Printed && run.asked == 0);
    int count = 0;
    CHECK(near(inkBox(file("size.pdf"), 0, &count), QRectF((kA4Width - 200) / 2, (kA4Height - 100) / 2, 100, 50)));
    CHECK(count == 3);
    // Turned clockwise: the page's top-left quarter is now the top right.
    CHECK(near(inkBox(file("size.pdf"), 1), QRectF(kA4Width / 2, (kA4Height - 800) / 2, 200, 400)));
    CHECK(near(inkBox(file("size.pdf"), 2), QRectF(0, 0, 298, 421)));

    // Shrinking fits the area inside the 10 mm margins, and leaves pages that fit alone.
    run = print(input, {2, 0}, file("shrink.pdf"), TooLarge::Shrink);
    CHECK(run.outcome == Outcome::Printed && run.asked == 1);
    const QRectF shrunk = inkBox(file("shrink.pdf"), 0);
    CHECK(std::abs(shrunk.height() / shrunk.width() - 2) < 0.02 && shrunk.height() <= kA4Height / 2);
    CHECK(shrunk.height() > 380 && std::abs(shrunk.left() - kA4Width / 2) < 1);
    CHECK(near(inkBox(file("shrink.pdf"), 1), QRectF((kA4Width - 200) / 2, (kA4Height - 100) / 2, 100, 50)));

    // Actual size cuts off what is outside the paper.
    run = print(input, {2}, file("actual.pdf"), TooLarge::ActualSize);
    CHECK(run.outcome == Outcome::Printed);
    CHECK(near(inkBox(file("actual.pdf"), 0), QRectF(kA4Width / 2, 0, kA4Width / 2, kA4Height / 2)));

    // Cancelling and failing print nothing.
    run = print(input, {2}, file("cancelled.pdf"), TooLarge::Cancel);
    CHECK(run.outcome == Outcome::Cancelled && !QFile::exists(file("cancelled.pdf")));
    run = print(file("missing.pdf"), {0}, file("failed.pdf"), TooLarge::Cancel);
    CHECK(run.outcome == Outcome::Failed && !run.error.isEmpty() && !QFile::exists(file("failed.pdf")));

    // The pages chosen in the print dialog.
    QPrinter chosen;
    chosen.setOutputFormat(QPrinter::PdfFormat);
    CHECK(PrintJob::chosenPages(chosen, 3, 1) == (std::vector<int>{0, 1, 2}));
    chosen.setPrintRange(QPrinter::CurrentPage);
    CHECK(PrintJob::chosenPages(chosen, 3, 1) == std::vector<int>{1});
    chosen.setPrintRange(QPrinter::PageRange);
    chosen.setPageRanges(QPageRanges::fromString(QStringLiteral("1,3-9")));
    CHECK(PrintJob::chosenPages(chosen, 4, 1) == (std::vector<int>{0, 2, 3}));

    // The window: the action follows the document, and a running print keeps the window open.
    MainWindow window;
    window.show();
    QAction* action = window.actionRegistry()->action(QLatin1String(librexpress::ui::actions::kFilePrint));
    CHECK(action && !action->isEnabled() && action->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_P));
    window.openPath(input);
    CHECK(waitFor([&] { return action->isEnabled() && !window.engineBusyForTest(); }));
    auto printer = a4Printer(file("window.pdf"));
    printer->setPrintRange(QPrinter::PageRange);
    printer->setPageRanges(QPageRanges::fromString(QStringLiteral("1-2")));
    window.startPrinting(std::move(printer));
    CHECK(window.printingForTest());
    CHECK(!window.close());
    CHECK(waitFor([&] { return !window.printingForTest(); }));
    CHECK(near(inkBox(file("window.pdf"), 0, &count), QRectF((kA4Width - 200) / 2, (kA4Height - 100) / 2, 100, 50)));
    CHECK(count == 2);

    // Its Cancel button.
    window.startPrinting(a4Printer(file("stopped.pdf")));
    auto* progress = window.findChild<QProgressDialog*>(QStringLiteral("printProgress"));
    CHECK(window.printingForTest() && progress);
    progress->findChild<QPushButton*>()->click();
    CHECK(waitFor([&] { return !window.printingForTest(); }));
    CHECK(!QFile::exists(file("stopped.pdf")));
    CHECK(window.close());

    std::puts("Print test passed.");
    return 0;
}
