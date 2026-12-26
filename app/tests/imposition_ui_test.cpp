// UI tests for File > Imposition... (docs/prepress/IMPOSITION_SPEC.md). An argument saves pictures of the window there.
#include "MainWindow.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/ImpositionDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>

#include <cmath>
#include <cstdio>
#include <functional>

namespace {
using librexpress::ui::ImpositionDialog;
int failures = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    ++failures;
    std::fprintf(stderr, "FAIL imposition_ui_test line %d: %s\n", line, what);
}
#define CHECK(x) check(bool(x), #x, __LINE__)

bool waitFor(const std::function<bool()>& done, int ms = 20000) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
    return done();
}
template <class T>
T* widget(QWidget& root, const char* name) {
    auto* found = root.findChild<T*>(QString::fromLatin1(name));
    if (!found) std::fprintf(stderr, "missing widget %s\n", name), std::exit(1);
    return found;
}
/** Pages of 100 x 140 mm with 3 mm bleed, each in another colour. */
void writeBook(const QString& path, int pages) {
    QByteArray out = "%PDF-1.7\n";
    QByteArray kids;
    for (int i = 0; i < pages; ++i) {
        const QByteArray content = QByteArray::number(.1 + .11 * i) + " " + QByteArray::number(.9 - .11 * i) +
                                   " .2 0 k 0 0 300.47 413.86 re f 0 0 0 0 k 40 300 220 60 re f 0 0 0 1 k BT /F 30 Tf 50 320 Td (Page " +
                                   QByteArray::number(i + 1) + ") Tj ET";
        const int first = 3 + 2 * i;
        kids += QByteArray::number(first) + " 0 R ";
        out += QByteArray::number(first) + " 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 300.47 413.86] /TrimBox [8.5 8.5 291.97 405.36] /Contents " +
               QByteArray::number(first + 1) + " 0 R /Resources << /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >> >> >> endobj\n" +
               QByteArray::number(first + 1) + " 0 obj << /Length " + QByteArray::number(content.size()) + " >> stream\n" + content + "\nendstream endobj\n";
    }
    out += "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n2 0 obj << /Type /Pages /Kids [" + kids + "] /Count " + QByteArray::number(pages) +
           " >> endobj\ntrailer << /Root 1 0 R >>\n%%EOF\n";
    QFile file(path);
    CHECK(file.open(QIODevice::WriteOnly) && file.write(out) == out.size());
}
}  // namespace

int main(int argc, char** argv) {
    QTemporaryDir dir;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.filePath("settings"));
    QApplication::setOrganizationName("LibreXpressTest");
    QApplication::setApplicationName("Imposition");
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    const QString pictures = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    const auto picture = [&](QWidget& w, const char* name) {
        if (!pictures.isEmpty()) CHECK(w.grab().save(QDir(pictures).filePath(QString::fromLatin1(name))));
    };

    const QString book = dir.filePath("book.pdf");
    writeBook(book, 7);
    const std::string input = book.toStdString();
    std::vector<pdffix::ImpositionPage> pages;
    std::string error;
    CHECK(pdffix::readImpositionPages(input, &pages, &error) && pages.size() == 7);

    // The menu, and the window without a document.
    MainWindow window;
    window.resize(1100, 800);
    window.show();
    auto* action = window.actionRegistry()->action(librexpress::ui::actions::kFileImposition);
    CHECK(action && action->text().remove('&') == "Imposition...");
    bool inMenu = false;
    for (auto* top : window.menuBar()->actions()) inMenu |= top->text().remove('&') == "File" && top->menu()->actions().contains(action);
    CHECK(inMenu);
    action->trigger();
    CHECK(!QApplication::activeModalWidget());

    pdffix::ImpositionOptions asked;
    QString output;
    bool fail = false;
    const auto writer = [&](const QString& path, const pdffix::ImpositionOptions& o, const pdffix::CancellationToken& cancel,
                            const std::function<void(double)>& progress, std::string* why) {
        if (fail) {
            *why = "Page 2 would not print like the original.";
            return false;
        }
        return pdffix::writeImposition(input, path.toStdString(), o, nullptr, cancel, progress, nullptr, why);
    };
    const auto chooser = [&](const pdffix::ImpositionOptions& o) {
        asked = o;
        return output;
    };
    int drawn = 0;
    const auto thumbnail = [&](int page) {
        ++drawn;
        QImage image(200, 280, QImage::Format_RGB32);
        image.fill(QColor::fromHsv(page * 50, 90, 240));
        return image;
    };
    {
        ImpositionDialog dialog({pages, thumbnail}, writer, chooser);
        dialog.show();
        auto* create = widget<QPushButton>(dialog, "imCreate");
        auto* failure = widget<QLabel>(dialog, "imFailure");
        auto* list = widget<QLineEdit>(dialog, "imPages");
        auto* sheet = widget<QLabel>(dialog, "imSheetLabel");
        auto* summary = widget<QLabel>(dialog, "imSummary");
        // It starts with SRA3 landscape, two pages on a sheet, and no invented gripper.
        CHECK(create->isEnabled() && failure->isHidden() && sheet->text() == "Sheet 1 of 4");
        CHECK(widget<QDoubleSpinBox>(dialog, "imGripper")->value() == 0 && widget<QComboBox>(dialog, "imPreset")->currentText().startsWith("SRA3 landscape"));
        CHECK(summary->text().contains("Pages: 7. Sheets: 4. Cell: 100.0 x 140.0 mm."));
        CHECK(waitFor([&] { return drawn == 2; }));  // only the pages of this sheet
        // Turning sheets.
        CHECK(!widget<QPushButton>(dialog, "imPrevious")->isEnabled());
        for (int i = 0; i < 3; ++i) widget<QPushButton>(dialog, "imNext")->click();
        CHECK(sheet->text() == "Sheet 4 of 4" && !widget<QPushButton>(dialog, "imNext")->isEnabled());
        // A wrong page list says why, and the old plan is gone.
        list->setText("1,9");
        CHECK(!create->isEnabled() && failure->isVisible() && failure->text().contains("Page 9 does not exist") && sheet->text().isEmpty());
        list->setText("2,1,3-6");
        widget<QSpinBox>(dialog, "imColumns")->setValue(3);
        widget<QSpinBox>(dialog, "imRows")->setValue(2);
        widget<QComboBox>(dialog, "imAlternate")->setCurrentIndex(1);
        widget<QDoubleSpinBox>(dialog, "imGutterAcross")->setValue(6);
        widget<QDoubleSpinBox>(dialog, "imGutterDown")->setValue(6);
        widget<QDoubleSpinBox>(dialog, "imGripper")->setValue(10);
        CHECK(create->isEnabled() && sheet->text() == "Sheet 1 of 1");
        // Every page of this sheet gets its own picture, also if it was being drawn while the sheets were turned.
        auto* preview = dialog.findChild<librexpress::ui::ImpositionPreview*>();
        CHECK(waitFor([&] {
            for (int page = 0; page < 6; ++page)
                if (preview->thumbnail(page).isNull()) return false;
            return true;
        }));
        for (int page = 0; page < 6; ++page) CHECK(preview->thumbnail(page).pixelColor(5, 5) == QColor(QColor::fromHsv(page * 50, 90, 240).rgb()));
        picture(dialog, "imposition.png");
        // Preset and typed size follow each other.
        auto* preset = widget<QComboBox>(dialog, "imPreset");
        preset->setCurrentIndex(0);
        CHECK(widget<QDoubleSpinBox>(dialog, "imSheetWidth")->value() == 320 && widget<QDoubleSpinBox>(dialog, "imSheetHeight")->value() == 450);
        CHECK(!create->isEnabled() && failure->text().contains("do not fit"));
        widget<QDoubleSpinBox>(dialog, "imSheetWidth")->setValue(333);
        CHECK(preset->currentText() == "Other size");
        preset->setCurrentIndex(1);
        CHECK(create->isEnabled());
        widget<QDoubleSpinBox>(dialog, "imMarkOffset")->setValue(2);
        CHECK(!create->isEnabled() && failure->text().contains("on the bleed"));
        widget<QDoubleSpinBox>(dialog, "imMarkOffset")->setValue(3);
        // Own cells.
        CHECK(!widget<QDoubleSpinBox>(dialog, "imCellWidth")->isEnabled());
        widget<QCheckBox>(dialog, "imOwnCell")->setChecked(true);
        widget<QDoubleSpinBox>(dialog, "imCellWidth")->setValue(80);
        widget<QDoubleSpinBox>(dialog, "imCellHeight")->setValue(112);
        CHECK(!create->isEnabled() && failure->text().contains("larger than its cell"));
        widget<QComboBox>(dialog, "imScaling")->setCurrentIndex(1);
        CHECK(create->isEnabled() && widget<QLabel>(dialog, "imNotes")->text().contains("80.0%"));
        // No name: nothing happens. A failure is shown and the window stays.
        create->click();
        CHECK(dialog.isVisible() && create->isEnabled());
        fail = true;
        output = dir.filePath("sheets.pdf");
        create->click();
        CHECK(waitFor([&] { return failure->isVisible(); }) && failure->text().contains("Page 2 would not print") && dialog.isVisible());
        auto* box = dialog.findChild<QMessageBox*>();
        CHECK(box && box->isVisible() && box->text().contains("No file was saved") && box->text().contains("Page 2 would not print"));
        if (box) box->close();
        fail = false;
        create->click();
        CHECK(!widget<QDoubleSpinBox>(dialog, "imBleed")->isEnabled());
        CHECK(waitFor([&] { return !dialog.isVisible(); }, 60000) && dialog.result() == QDialog::Accepted && dialog.output() == output);
        CHECK(QFileInfo::exists(output));
        CHECK(asked.pages == (std::vector<int>{1, 0, 2, 3, 4, 5}) && asked.columns == 3 && asked.rows == 2 &&
              asked.alternate == pdffix::ImpositionOptions::Alternate::Rows && asked.scaling == pdffix::ImpositionOptions::Scaling::ShrinkToFit);
        CHECK(pdffix::checkImposition(input, output.toStdString(), asked, {}, {}, &error));
    }
    {
        // The sheet is remembered, the job is not.
        ImpositionDialog dialog({pages, {}}, writer, chooser);
        CHECK(widget<QDoubleSpinBox>(dialog, "imGripper")->value() == 10 && widget<QSpinBox>(dialog, "imColumns")->value() == 3);
        CHECK(widget<QLineEdit>(dialog, "imPages")->text().isEmpty() && widget<QComboBox>(dialog, "imScaling")->currentIndex() == 0 &&
              !widget<QCheckBox>(dialog, "imOwnCell")->isChecked());
        // Cancel while it is writing leaves no file.
        output = dir.filePath("cancelled.pdf");
        dialog.show();
        widget<QPushButton>(dialog, "imCreate")->click();
        dialog.reject();
        CHECK(waitFor([&] { return !dialog.isVisible(); }, 60000) && dialog.result() == QDialog::Rejected && !QFileInfo::exists(output));
    }

    {
        // A booklet: both sides are chosen with it, and every side of the paper can be looked at.
        ImpositionDialog dialog({pages, thumbnail}, writer, chooser);
        dialog.show();
        auto* order = widget<QComboBox>(dialog, "imOrder");
        auto* sides = widget<QComboBox>(dialog, "imSides");
        auto* sheet = widget<QLabel>(dialog, "imSheetLabel");
        auto* printing = widget<QLabel>(dialog, "imPrinting");
        auto* create = widget<QPushButton>(dialog, "imCreate");
        CHECK(order->currentIndex() == 0 && sides->currentIndex() == 0 && printing->isHidden());
        widget<QSpinBox>(dialog, "imColumns")->setValue(2);
        widget<QSpinBox>(dialog, "imRows")->setValue(1);
        widget<QComboBox>(dialog, "imRotation")->setCurrentIndex(1);
        order->setCurrentIndex(1);
        CHECK(sides->currentIndex() == 1 && create->isEnabled() && !widget<QComboBox>(dialog, "imRotation")->isEnabled());
        CHECK(sheet->text() == "Sheet 1 of 2, front" && widget<QLabel>(dialog, "imSummary")->text().contains("Pages: 7. Sheets: 2. Cell: 100.0 x 140.0"));
        CHECK(printing->text().contains("short edge") && widget<QLabel>(dialog, "imNotes")->text().contains("1 blank page"));
        widget<QPushButton>(dialog, "imNext")->click();
        CHECK(sheet->text() == "Sheet 1 of 2, back");
        auto* preview = dialog.findChild<librexpress::ui::ImpositionPreview*>();
        CHECK(waitFor([&] { return !preview->thumbnail(1).isNull() && !preview->thumbnail(6).isNull(); }));
        picture(dialog, "booklet.png");
        sides->setCurrentIndex(2);
        CHECK(printing->text().contains("long edge"));
        sides->setCurrentIndex(3);
        CHECK(!create->isEnabled() && widget<QLabel>(dialog, "imFailure")->text().contains("4, 8 or 12") && printing->isHidden());
        sides->setCurrentIndex(4);
        widget<QSpinBox>(dialog, "imRows")->setValue(2);
        CHECK(!create->isEnabled());  // the gripper is needed at both edges
        widget<QDoubleSpinBox>(dialog, "imGripper")->setValue(5);
        CHECK(sheet->text() == "Sheet 1 of 2" && printing->text().contains("top to bottom"));
        widget<QSpinBox>(dialog, "imRows")->setValue(1);
        sides->setCurrentIndex(0);
        CHECK(!create->isEnabled() && widget<QLabel>(dialog, "imFailure")->text().contains("both sides"));
        sides->setCurrentIndex(1);
        output = dir.filePath("booklet.pdf");
        create->click();
        auto* failure = widget<QLabel>(dialog, "imFailure");
        CHECK(waitFor([&] { return !dialog.isVisible() || failure->isVisible(); }, 60000) && dialog.result() == QDialog::Accepted);
        if (failure->isVisible()) std::fprintf(stderr, "%s\n", qPrintable(failure->text()));
        CHECK(asked.order == pdffix::ImpositionOptions::Order::Booklet && asked.sides == pdffix::ImpositionOptions::Sides::Turn && asked.rotation == 0);
        CHECK(pdffix::checkImposition(input, output.toStdString(), asked, {}, {}, &error));
        // The next job starts on one side again.
        ImpositionDialog next({pages, {}}, writer, chooser);
        CHECK(widget<QComboBox>(next, "imOrder")->currentIndex() == 0 && widget<QComboBox>(next, "imSides")->currentIndex() == 0);
    }

    // From the menu, with an open document.
    window.openPath(book);
    CHECK(waitFor([&] { return !window.engineBusyForTest() && window.windowTitle().startsWith("book.pdf"); }));
    bool seen = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto* dialog = qobject_cast<ImpositionDialog*>(QApplication::activeModalWidget())) {
            seen = widget<QLabel>(*dialog, "imSheetLabel")->text() == "Sheet 1 of 4";  // 2 x 1, as in the last job
            dialog->reject();
        }
    });
    action->trigger();
    CHECK(seen);

    std::printf(failures ? "%d checks failed\n" : "All imposition UI checks passed\n", failures);
    return failures ? 1 : 0;
}
