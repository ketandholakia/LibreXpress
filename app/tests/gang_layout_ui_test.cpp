// UI tests for File > Gang labels... (docs/prepress/GANG_LAYOUT_SPEC.md). An argument saves pictures of the window there.
#include "GangLayout.h"
#include "MainWindow.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/GangLayoutDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>

#include <cstdio>
#include <functional>

namespace {
using librexpress::ui::GangLayoutDialog;
int failures = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    ++failures;
    std::fprintf(stderr, "FAIL gang_layout_ui_test line %d: %s\n", line, what);
}
#define CHECK(x) check(bool(x), #x, __LINE__)

bool waitFor(const std::function<bool()>& done, int ms = 30000) {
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
/** One label of the given size in points, in one colour. */
void writeLabel(const QString& path, int width, int height, const QByteArray& colour) {
    const QByteArray content = colour + " k 0 0 " + QByteArray::number(width) + " " + QByteArray::number(height) + " re f";
    const QByteArray out = "%PDF-1.7\n3 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 " + QByteArray::number(width) + " " +
                           QByteArray::number(height) + "] /Contents 4 0 R /Resources << >> >> endobj\n4 0 obj << /Length " +
                           QByteArray::number(content.size()) + " >> stream\n" + content +
                           "\nendstream endobj\n1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
                           "2 0 obj << /Type /Pages /Kids [3 0 R] /Count 1 >> endobj\ntrailer << /Root 1 0 R >>\n%%EOF\n";
    QFile file(path);
    CHECK(file.open(QIODevice::WriteOnly) && file.write(out) == out.size());
}
}  // namespace

int main(int argc, char** argv) {
    QTemporaryDir dir;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.filePath("settings"));
    QApplication::setOrganizationName("LibreXpressTest");
    QApplication::setApplicationName("GangLabels");
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);

    const QString first = dir.filePath("first.pdf"), second = dir.filePath("second.pdf"), out = dir.filePath("gang.pdf");
    writeLabel(first, 200, 100, "0 .8 .9 0");
    writeLabel(second, 120, 80, ".9 .2 0 0");

    {  // the menu has the action
        MainWindow window;
        auto* action = window.findChild<QAction*>(QString::fromLatin1(librexpress::ui::actions::kFileGangLabels));
        bool inMenu = false;
        for (const auto* menu : window.menuBar()->findChildren<QMenu*>())
            for (const auto* entry : menu->actions())
                if (entry->text().contains("Gang labels")) inMenu = true;
        CHECK(inMenu);
        Q_UNUSED(action);
    }

    GangLayoutDialog::Source source;
    source.inputPath = first.toUtf8().toStdString();
    source.inspect = [](const std::string& path, int page, librexpress::ui::LabelFileInfo* info, std::string* error) {
        return librexpress::ui::inspectLabelFile(path, page, pdffix::CompositeOptions(), info, error);
    };
    source.findInks = [path = source.inputPath](const pdffix::GangOptions& options, const pdffix::CancellationToken& cancel,
                                                pdffix::LayoutInksReport* report, std::string* error) {
        pdffix::StepRepeatOptions labels;
        for (const auto& label : options.labels) labels.labels.push_back(label.source);
        labels.bleedPt = options.bleedPt;
        return pdffix::findMultiLabelInks(path, labels, cancel, report, error);
    };
    bool slow = false;
    pdffix::GangOptions written;
    const std::string input = source.inputPath;
    GangLayoutDialog dialog(
        std::move(source),
        [&](const QString& output, const pdffix::GangOptions& options, const pdffix::CancellationToken& cancel,
            const std::function<void(double)>& progress, std::string* error) {
            written = options;
            if (slow) {
                while (!cancel.isCancellationRequested()) QThread::msleep(10);
                *error = "Operation cancelled.";
                return false;
            }
            return pdffix::writeGangLayout(input, output.toUtf8().toStdString(), options, nullptr, cancel, progress, nullptr, error);
        },
        [&] { return out; });
    dialog.show();
    auto* create = widget<QPushButton>(dialog, "glCreate");
    auto* table = widget<QTableWidget>(dialog, "glLabels");
    auto* cutting = widget<QComboBox>(dialog, "glCutting");
    auto* sizes = widget<QPlainTextEdit>(dialog, "glMedia");
    const auto ready = [&] { return waitFor([&] { return create->isEnabled(); }); };
    const auto failed = [&] { return waitFor([&] { return !widget<QLabel>(dialog, "glFailure")->text().isEmpty() &&
                                                          widget<QLabel>(dialog, "glFailure")->isVisible(); }); };

    sizes->setPlainText("200 x 150");
    CHECK(table->rowCount() == 1 && ready());
    dialog.addFile(second);
    CHECK(table->rowCount() == 2 && ready());
    CHECK(dialog.plan() && dialog.plan()->results.size() == 2 && dialog.plan()->results[1].copies > 0);
    CHECK(table->item(1, 5)->text().toInt() == dialog.plan()->results[1].copies);
    CHECK(dialog.summaryText().contains("Impressions:") && dialog.summaryText().contains("Web length:"));

    // What cannot be used is disabled, with the reason.
    for (const char* name : {"glMaterial", "glGripper", "glEndMargin"}) {
        auto* field = widget<QWidget>(dialog, name);
        CHECK(!field->isEnabled() && !field->toolTip().isEmpty());
    }
    CHECK(!widget<QGroupBox>(dialog, "glCropMarks")->isEnabled() && widget<QDoubleSpinBox>(dialog, "glHeight")->isEnabled());

    // A new quantity makes a new plan; the old one cannot be written meanwhile.
    const long long before = dialog.plan()->impressions;
    static_cast<QSpinBox*>(table->cellWidget(0, 2))->setValue(5000);
    CHECK(!create->isEnabled() && ready() && dialog.plan()->impressions > before);

    sizes->setPlainText("banana");
    CHECK(failed() && !create->isEnabled());
    sizes->setPlainText("40 x 40");
    CHECK(failed() && !create->isEnabled());

    cutting->setCurrentIndex(1);
    sizes->setPlainText("320 x 450");
    CHECK(ready() && !dialog.plan()->cutMarks.empty());
    CHECK(widget<QWidget>(dialog, "glGripper")->isEnabled() && !widget<QWidget>(dialog, "glHeight")->isEnabled());
    cutting->setCurrentIndex(2);
    CHECK(ready() && widget<QWidget>(dialog, "glMaterial")->isEnabled());
    widget<QGroupBox>(dialog, "glMarks")->setChecked(true);
    CHECK(!create->isEnabled());

    cutting->setCurrentIndex(0);
    sizes->setPlainText("200 x 150\n330 x 200");
    widget<QDoubleSpinBox>(dialog, "glSideMargin")->setValue(12);
    CHECK(ready());
    if (argc > 1) {
        QApplication::processEvents();
        dialog.grab().save(QString::fromLocal8Bit(argv[1]) + "/gang-labels.png");
    }

    // Cancel while writing leaves no file and closes nothing else.
    slow = true;
    create->click();
    CHECK(!create->isEnabled());
    const auto shown = dialog.plan()->copies.size();

    // The written file is made from the plan that is shown.
    dialog.reject();
    CHECK(waitFor([&] { return !dialog.isVisible(); }) && !QFileInfo::exists(out));
    slow = false;
    dialog.show();
    CHECK(create->isEnabled());
    create->click();
    CHECK(waitFor([&] { return dialog.findChild<QMessageBox*>("glDone") != nullptr; }));
    CHECK(QFileInfo::exists(out));
    pdffix::GangPlan again;
    std::string error;
    CHECK(pdffix::planGangLayout(written, {}, &again, &error) && again.copies.size() == shown);
    CHECK(pdffix::checkGangLayout(input, out.toUtf8().toStdString(), written, {}, {}, &error));
    if (auto* box = dialog.findChild<QMessageBox*>("glDone")) {
        CHECK(box->text() == dialog.summaryText());
        box->defaultButton()->click();
    }
    CHECK(waitFor([&] { return !dialog.isVisible(); }) && dialog.result() == QDialog::Accepted && dialog.output() == out);
    CHECK(QApplication::clipboard()->text() == dialog.summaryText());

    return failures ? 1 : 0;
}
