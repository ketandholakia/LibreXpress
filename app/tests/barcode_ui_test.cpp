// The Barcodes panel: checking a page, marking an area, frames on the page, and results that disappear when the page
// changes. Acceptance tests BC-10, BC-11, BC-14, BC-16 and BC-19 of docs/prepress/BARCODE_CHECK_SPEC.md.
#include "export_tiff_test_support.h"

#include "BarcodeCheck.h"
#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/panels/BarcodePanel.h"
#include "ui/theme/OverlayColors.h"
#include "ui/theme/ThemeManager.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>

#include <array>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct BarcodeTestAccess {
    static bool running(const MainWindow& window) { return window.checkingBarcodes_; }
    static bool previewShown(const MainWindow& window) { return window.showingPreview_ && window.page_.pageIndex == window.pageIndex_; }
};
struct InPlaceSaveTestAccess {
    static void recolour(MainWindow& window, std::vector<float> from, const std::array<float, 4>& to) {
        pdffix::ReplaceRule rule;
        rule.deviceCmykOnly = true;
        rule.source.present = true;
        rule.source.kind = pdffix::ColorSpaceKind::Cmyk;
        rule.source.comps = std::move(from);
        std::copy(to.begin(), to.end(), rule.cmyk);
        window.addRule(rule);
    }
};

namespace {
using namespace librexpress::ui;
constexpr double kX = 0.33 * 72 / 25.4;

template <class T> T* widget(QWidget& parent, const char* name) {
    auto* result = parent.findChild<T*>(QString::fromLatin1(name));
    if (!result) std::fprintf(stderr, "no widget %s\n", name);
    CHECK(result);
    return result;
}
template <class F> bool waitFor(F done) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 30000 && !done()) QApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}
void capture(QWidget& window, const char* name) {
    const auto directory = qEnvironmentVariable("LX_BARCODE_GRAB_DIR");
    if (directory.isEmpty()) return;
    QApplication::processEvents();
    CHECK(window.grab().save(QDir(directory).filePath(QString::fromLatin1(name) + QStringLiteral(".png"))));
}
QByteArray read(const QString& path) {
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    return file.readAll();
}
std::string ean(const std::string& number, double x, double y) {
    std::string out;
    const auto pattern = pdffix::barcodePattern(pdffix::FoundBarcode::Kind::Ean13, number);
    for (size_t i = 0; i < pattern.size(); ++i)
        if (pattern[i] == '1') out += std::to_string(x + i * kX) + " " + std::to_string(y) + " " + std::to_string(kX * 1.0001) + " 64.8 re\n";
    return out + "f\n";
}
}  // namespace

int main(int argc, char** argv) {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.filePath("settings"));
    QApplication::setOrganizationName("LibreXpressTest");
    QApplication::setApplicationName("Barcodes");
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    ThemeManager::instance().initialize(&app);
    QLocale::setDefault(QLocale::c());

    // Page 1: a good code and a red one. Page 2: turned; a code with 3 modules of quiet zone. Page 3: no code.
    const auto path = dir.filePath("label.pdf");
    const std::string resources = "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>", box = "/MediaBox [0 0 400 200]";
    {
        tt::MiniPdf pdf;
        pdf.page("0 0 0 1 k " + ean("5901234123457", 40, 100) + "0 1 1 0 k " + ean("4006381333931", 220, 20), resources, box);
        pdf.page("0 0 0 1 k " + ean("5901234123457", 100, 60) + "0 40 " + std::to_string(100 - 3 * kX) + " 120 re f", resources, box, "/Rotate 90");
        pdf.page("0 0 0 1 k BT /F 20 Tf 40 100 Td (No code here) Tj ET", resources, box);
        QFile out(path);
        const auto bytes = QByteArray::fromStdString(pdf.build());
        CHECK(out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size());
    }
    const auto before = read(path);

    MainWindow window;
    window.resize(1240, 860);
    window.show();
    const auto ready = [&](int page) {
        return waitFor([&] { return !window.engineBusyForTest() && window.currentPageIndexForTest() == page && window.objectsForTest().pageIndex == page &&
                                    !window.objectsForTest().objects.empty(); });
    };
    auto* panel = window.findChild<BarcodePanel*>();
    auto* view = window.findChild<PageView*>();
    CHECK(panel && view);
    auto* dock = widget<QDockWidget>(window, "dockBarcodes");
    auto* check = widget<QPushButton>(window, "barcodeCheck");
    auto* mark = widget<QPushButton>(window, "barcodeMark");
    auto* codes = widget<QListWidget>(window, "barcodeList");
    auto* details = widget<QListWidget>(window, "barcodeDetails");
    auto* expected = widget<QLineEdit>(window, "barcodeExpected");
    const auto finished = [&] { return waitFor([&] { return !BarcodeTestAccess::running(window); }); };
    const auto has = [&](const QString& start) {
        for (int i = 0; i < details->count(); ++i)
            if (details->item(i)->text().startsWith(start)) return true;
        return false;
    };
    const auto goTo = [&](int page) {
        widget<QSpinBox>(window, "pageSpin")->setValue(page + 1);
        return ready(page);
    };
    // A drag over an area given in points on the page as it is shown.
    const auto drag = [&](double x0, double y0, double x1, double y1, double pageWidth) {
        const QRectF page = view->pageWidgetRect();
        const double scale = page.width() / pageWidth;
        const QPointF from = page.topLeft() + QPointF(x0, y0) * scale, to = page.topLeft() + QPointF(x1, y1) * scale;
        const auto send = [&](QEvent::Type type, const QPointF& at, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent event(type, at, view->mapToGlobal(at), button, buttons, Qt::NoModifier);
            QApplication::sendEvent(view, &event);
        };
        send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
        capture(window, "marking");
        send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    };
    // The frame of the chosen code is where the code is: in points on the page as it is shown.
    const auto frameAt = [&](double x0, double y0, double x1, double y1, double pageWidth) {
        const double scale = view->pageWidgetRect().width() / view->zoom() / pageWidth;
        for (const auto& overlay : view->overlays())
            if (overlay.color == overlay_colors::kBarcode && overlay.style == Qt::SolidLine) {
                const QRectF r = overlay.rect;
                const double off = std::max({std::abs(r.left() / scale - x0 + 1.5), std::abs(r.top() / scale - y0 + 1.5),
                                             std::abs(r.right() / scale - x1 - 1.5), std::abs(r.bottom() / scale - y1 - 1.5)});
                if (off > 0.4) std::fprintf(stderr, "frame is off by %.2f pt\n", off);
                return off <= 0.4;
            }
        return false;
    };

    // Hidden at first; without a PDF there is only a message.
    CHECK(dock->isHidden());
    auto* toggle = window.actionRegistry()->action(QLatin1String(actions::kPanelsBarcodes));
    CHECK(toggle);
    toggle->trigger();
    CHECK(!dock->isHidden() && !codes->isVisibleTo(panel) && !details->isVisibleTo(panel));
    CHECK(widget<QLabel>(window, "barcodeLimits")->isVisibleTo(panel));
    check->click();
    mark->click();
    CHECK(!BarcodeTestAccess::running(window) && !mark->isChecked() && !view->markingArea());

    window.openPath(path);
    CHECK(ready(0));
    check->click();
    CHECK(BarcodeTestAccess::running(window) && !check->isEnabled() && widget<QPushButton>(window, "barcodeCancel")->isVisibleTo(panel));
    CHECK(finished() && check->isEnabled());
    CHECK(panel->summary() == "2 barcodes were found on page 1 (saved file). Count them on the label.");
    CHECK(codes->count() == 2 && codes->item(0)->text() == "EAN-13  5901234123457\nNo errors or warnings");
    CHECK(codes->item(1)->text() == "EAN-13  4006381333931\n1 error, 1 warning");
    CHECK(codes->currentRow() == 0 && has("Size: 100.0% (module 0.330 mm)") && has("Bar width reduction: 0.0") && has("Inks: Black"));
    const double width = 95 * kX, wholePage = view->zoom();
    CHECK(frameAt(40, 100 - 64.8, 40 + width, 100, 400) && view->overlays().size() == 2);
    capture(window, "page");
    codes->setCurrentRow(1);
    CHECK(has("Error: A scanner with red light would probably not see this code.") && has("Warning: The bars print in more than one ink (Magenta, Yellow)"));
    CHECK(frameAt(220, 180 - 64.8, 220 + width, 180, 400) && view->zoom() > wholePage * 1.2);  // it goes there
    capture(window, "red");

    // The number and the web direction are judged at once, without another check.
    codes->setCurrentRow(0);
    expected->setText("4006381333931");
    CHECK(!BarcodeTestAccess::running(window) && codes->currentRow() == 0 && has("Error: The number is not the expected one"));
    CHECK(!codes->item(1)->text().contains("2 errors"));
    expected->clear();
    widget<QComboBox>(window, "barcodeWeb")->setCurrentIndex(1);
    CHECK(has("Warning: The bars lie across the web") && !QSettings().value("barcodes/webRunsDown").toBool());
    widget<QComboBox>(window, "barcodeWeb")->setCurrentIndex(0);
    CHECK(!has("Warning:"));

    // A turned page: nothing is found, and that is no success. Marking the area finds the code.
    CHECK(goTo(1));
    CHECK(codes->count() == 0 && view->overlays().isEmpty() && !panel->summary().contains("found"));
    check->click();
    CHECK(finished() && codes->count() == 0);
    CHECK(panel->summary() == "No barcode was found on page 2 (saved file). If there is one, mark its area and check again.");
    CHECK(!widget<QLabel>(window, "barcodeSummary")->text().contains("No errors"));
    view->fitToWindow();
    mark->click();
    CHECK(mark->isChecked() && view->markingArea());
    const auto* status = widget<QLabel>(window, "statusReadout");
    CHECK(status->text().startsWith("Drag a frame"));
    // Seen turned clockwise by 90 degrees: x = the old y from the bottom, y = the old x.
    drag(55, 95, 130, 100 + width + 5, 200);
    CHECK(!mark->isChecked() && !view->markingArea() && BarcodeTestAccess::running(window) && finished());
    CHECK(!status->text().contains("Drag a frame"));
    CHECK(panel->summary() == "1 barcode was found in the marked area of page 2 (saved file).");
    CHECK(codes->count() == 1 && has("Error: The quiet zone on the left is too narrow: 3.0 modules") && has("Warning: The bars lie across the web"));
    CHECK(has("Turned by: 90.0 degrees") && frameAt(60, 100, 124.8, 100 + width, 200));
    capture(window, "marked");

    // An area without a code is an error. A click and Esc mark nothing.
    CHECK(goTo(2));
    view->fitToWindow();
    mark->click();
    drag(100, 60, 100, 60, 400);
    CHECK(view->markingArea() && !BarcodeTestAccess::running(window));
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(view, &escape);
    CHECK(!view->markingArea() && !mark->isChecked() && !BarcodeTestAccess::running(window));
    CHECK(!status->text().contains("Drag a frame"));
    mark->click();
    drag(30, 70, 200, 130, 400);
    CHECK(finished() && codes->count() == 0);
    CHECK(panel->summary() == "Error: no barcode could be read in this area. A scanner would probably fail too.");
    capture(window, "nothing");

    // Cancelling, and changing the page during a check.
    CHECK(goTo(0));
    check->click();
    widget<QPushButton>(window, "barcodeCancel")->click();
    CHECK(finished() && panel->summary().startsWith("The check was cancelled. The list is not complete."));
    check->click();
    CHECK(goTo(2));
    CHECK(!BarcodeTestAccess::running(window) && codes->count() == 0 && check->isEnabled() && panel->summary().startsWith("Find the barcodes"));

    // With pending changes on screen, those are checked: the red code is now black.
    CHECK(goTo(0));
    InPlaceSaveTestAccess::recolour(window, {0.f, 1.f, 1.f, 0.f}, {0.f, 0.f, 0.f, 1.f});
    auto* after = window.actionRegistry()->action(QLatin1String(actions::kViewAfter));
    CHECK(after);
    CHECK(waitFor([&] { return after->isEnabled() && !window.engineBusyForTest(); }));
    after->trigger();
    CHECK(waitFor([&] { return BarcodeTestAccess::previewShown(window); }) && ready(0));
    check->click();
    CHECK(finished() && panel->summary() == "2 barcodes were found on page 1 (with the unsaved changes). Count them on the label.");
    CHECK(codes->count() == 2 && codes->item(1)->text() == "EAN-13  4006381333931\nNo errors or warnings");
    window.setPreviewViewForTest(false);
    CHECK(ready(0) && codes->count() == 0 && view->overlays().isEmpty());

    // Nothing was written, and closing the window during a check lets go of the file.
    CHECK(read(path) == before);
    MainWindow* second = MainWindow::createWindow(&window);
    second->show();
    const auto other = dir.filePath("other.pdf");
    CHECK(QFile::copy(path, other));
    second->openPath(other);
    CHECK(waitFor([&] { return !second->engineBusyForTest() && !second->objectsForTest().objects.empty(); }));
    widget<QPushButton>(*second, "barcodeCheck")->click();
    CHECK(BarcodeTestAccess::running(*second));
    QPointer<MainWindow> gone = second;
    second->close();
    CHECK(waitFor([&] { return !gone; }));
    CHECK(waitFor([&] { return MainWindow::openWindows().size() == 1; }));
    CHECK(waitFor([&] { return !QFile::exists(other) || QFile::rename(other, other + ".moved"); }));
    std::puts("ok");
    return 0;
}
