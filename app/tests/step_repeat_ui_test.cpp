// File > Step and repeat: the label area, the settings, the preview, writing, cancelling and opening the result.
// Acceptance tests SR-08, SR-09, SR-17, SR-19 and SR-20 of docs/prepress/STEP_REPEAT_SPEC.md, and MD-07, MD-10, MD-17 and
// MD-18 of docs/prepress/MARKS_DISTORTION_SPEC.md.
#include "export_tiff_test_support.h"
#include "MainWindow.h"
#include "StepRepeat.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/StepRepeatDialog.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/StatusInfoBar.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTimer>

#include <cmath>
#include <functional>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct InPlaceSaveTestAccess {
    static void recolour(MainWindow& window) {
        pdffix::ReplaceRule rule;
        rule.deviceCmykOnly = true;
        rule.source.present = true;
        rule.source.kind = pdffix::ColorSpaceKind::Cmyk;
        rule.source.comps = {0, 0, 0, 1};
        rule.cmyk[0] = 1;
        window.addRule(rule);
    }
};

namespace {
using librexpress::ui::StepRepeatDialog;
using librexpress::ui::StepRepeatPreview;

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
    const auto directory = qEnvironmentVariable("LX_STEP_GRAB_DIR");
    if (directory.isEmpty()) return;
    QApplication::processEvents();
    CHECK(window.grab().save(QDir(directory).filePath(QString::fromLatin1(name) + QStringLiteral(".png"))));
}
QByteArray read(const QString& path) {
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    return file.readAll();
}
bool close(double a, double b, double by = 0.01) { return std::abs(a - b) < by; }
constexpr double kMm = 72 / 25.4;

/** A job sheet of 300 x 200 pt. The cut line, 1 pt wide, is 200 x 100 pt at view (40, 30). */
void writeJob(const QString& path, const std::string& trim, const std::string& second = "Brand Blue") {
    tt::MiniPdf file;
    file.page("0 0 0 .2 k 30 60 220 120 re f /R cs 1 scn 45 145 30 20 re f /B cs 1 scn 215 75 20 10 re f\n"
              "0 0 0 1 k BT /F 14 Tf 90 115 Td (Label Agx) Tj ET 0 1 0 0 K 1 w 40 70 200 100 re S 0 1 1 0 k 60 10 80 20 re f\n"
              "0 0 0 1 K 20 190 m 280 190 l S",
              "/ColorSpace << /R " + tt::sepCs("Brand Red", "0 .9 .7 .1") + " /B " + tt::sepCs(second, "1 .6 0 0") +
                  " >> /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>",
              "/MediaBox [0 0 300 200] " + trim);
    QFile out(path);
    const std::string bytes = file.build();
    CHECK(out.open(QIODevice::WriteOnly) && out.write(bytes.data(), qint64(bytes.size())) == qint64(bytes.size()));
}
}  // namespace

int main(int argc, char** argv) {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.filePath("settings"));
    QApplication::setOrganizationName("LibreXpressTest");
    QApplication::setApplicationName("StepRepeat");
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    librexpress::ui::ThemeManager::instance().initialize(&app);
    QLocale::setDefault(QLocale::c());

    const auto job = dir.filePath("job.pdf"), trimmed = dir.filePath("trimmed.pdf"), plain = dir.filePath("plain.pdf");
    writeJob(job, "/TrimBox [0 0 300 200]");
    writeJob(trimmed, "/TrimBox [40 70 240 170]");
    writeJob(plain, "");
    const auto original = read(job);

    MainWindow window;
    window.resize(1100, 800);
    window.show();
    auto* action = window.actionRegistry()->action(librexpress::ui::actions::kFileStepRepeat);
    CHECK(action && action->text().remove('&') == "Step and repeat...");
    action->trigger();  // without a document nothing opens
    CHECK(window.findChild<librexpress::ui::StatusInfoBar*>()->currentDisplayMessage().contains("Open a PDF first") && !QApplication::activeModalWidget());

    const auto open = [&](const QString& path) {
        window.openPath(path);
        CHECK(waitFor([&] { return !window.engineBusyForTest() && window.objectsForTest().objects.size() >= 5 &&
                                   window.windowTitle().startsWith(QFileInfo(path).fileName()); }));
        QApplication::processEvents();
    };
    const auto withDialog = [&](const std::function<void(StepRepeatDialog&)>& use) {
        bool seen = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<StepRepeatDialog*>(QApplication::activeModalWidget());
            CHECK(dialog);
            seen = true;
            use(*dialog);
        });
        action->trigger();
        if (!seen) std::fprintf(stderr, "status: %s\n", qPrintable(window.findChild<librexpress::ui::StatusInfoBar*>()->currentDisplayMessage()));
        CHECK(seen);
    };
    const auto message = [](StepRepeatDialog& d, const char* name) {
        auto* label = widget<QLabel>(d, name);
        return label->isVisibleTo(&d) ? label->text() : QString();
    };
    const auto spin = [](StepRepeatDialog& d, const char* name) { return widget<QDoubleSpinBox>(d, name); };
    const auto cutLine = [&] {
        for (const auto& object : window.objectsForTest().objects)
            if (object.stroke.present && close(object.x1 - object.x0, 201, 1.5)) return object.id;
        CHECK(!"cut line");
        return -1;
    };

    // SR-09: a TrimBox that is the whole page is not suggested, but can be chosen.
    open(job);
    withDialog([&](StepRepeatDialog& d) {
        CHECK(widget<QComboBox>(d, "stepRepeatLabelSource")->currentIndex() == 2);
        CHECK(message(d, "stepRepeatLabelMessage").contains("The TrimBox is the whole page"));
        CHECK(!widget<QPushButton>(d, "stepRepeatCreate")->isEnabled() && widget<QLabel>(d, "stepRepeatSummary")->text().isEmpty());
        auto* items = qobject_cast<QStandardItemModel*>(widget<QComboBox>(d, "stepRepeatLabelSource")->model());
        CHECK(!items->item(0)->isEnabled() && items->item(1)->isEnabled());
        capture(d, "no_label");
        // Typing a size is enough.
        spin(d, "stepRepeatLeft")->setValue(40 / kMm);
        spin(d, "stepRepeatTop")->setValue(30 / kMm);
        spin(d, "stepRepeatWidth")->setValue(200 / kMm);
        CHECK(!widget<QPushButton>(d, "stepRepeatCreate")->isEnabled());
        spin(d, "stepRepeatHeight")->setValue(100 / kMm);
        CHECK(widget<QPushButton>(d, "stepRepeatCreate")->isEnabled() && message(d, "stepRepeatLabelMessage").isEmpty());
        CHECK(close(d.options().labelPt[2], 240) && close(d.options().labelPt[3], 130));
        spin(d, "stepRepeatWidth")->setValue(270 / kMm);
        CHECK(message(d, "stepRepeatLabelMessage").contains("not completely on the page") && !widget<QPushButton>(d, "stepRepeatCreate")->isEnabled());
        d.reject();
    });
    open(plain);
    withDialog([&](StepRepeatDialog& d) {
        CHECK(message(d, "stepRepeatLabelMessage").contains("no TrimBox"));
        d.reject();
    });
    open(trimmed);
    withDialog([&](StepRepeatDialog& d) {
        CHECK(widget<QComboBox>(d, "stepRepeatLabelSource")->currentIndex() == 1 && message(d, "stepRepeatLabelMessage").isEmpty());
        CHECK(close(d.options().labelPt[0], 40) && close(d.options().labelPt[1], 30) && close(d.options().labelPt[3], 130));
        spin(d, "stepRepeatTop")->setValue(3);  // no longer the TrimBox
        CHECK(widget<QComboBox>(d, "stepRepeatLabelSource")->currentIndex() == 2);
        d.reject();
    });

    // SR-08: the cut line without its width; settings and what the window says about them.
    open(job);
    window.selectObjectIdsForTest({cutLine()});
    withDialog([&](StepRepeatDialog& d) {
        CHECK(widget<QComboBox>(d, "stepRepeatLabelSource")->currentIndex() == 0);
        const auto o = d.options();
        CHECK(close(o.labelPt[0], 40) && close(o.labelPt[1], 30) && close(o.labelPt[2], 240) && close(o.labelPt[3], 130));
        CHECK(o.columns == 2 && o.rows == 3 && close(o.gapAcrossPt, 3 * kMm) && close(o.gapAroundPt, 3 * kMm) &&
              close(o.sideMarginPt, 5 * kMm) && close(o.bleedPt, 1.5 * kMm) && o.rotation == 0 && o.repeatPt == 0);
        CHECK(message(d, "stepRepeatLayoutMessage").isEmpty());
        CHECK(widget<QLabel>(d, "stepRepeatSummary")->text().startsWith("6 labels, page 154.1 x 114.8 mm, repeat 114.83 mm (4.521 in)"));
        CHECK(widget<QLabel>(d, "stepRepeatHiddenArtwork")->text().contains("hidden in the new PDF, not removed"));
        capture(d, "selected");

        // The gap and the repeat are two ways to say the same.
        auto* kind = widget<QComboBox>(d, "stepRepeatAroundKind");
        auto* around = spin(d, "stepRepeatAround");
        kind->setCurrentIndex(1);
        CHECK(close(around->value(), 3 * (100 / kMm + 3)) && close(d.options().repeatPt, 3 * (100 + 3 * kMm), 0.02));
        CHECK(widget<QPushButton>(d, "stepRepeatCreate")->isEnabled());
        around->setValue(100);
        CHECK(message(d, "stepRepeatLayoutMessage").contains("smallest possible repeat is 105.83 mm") && !widget<QPushButton>(d, "stepRepeatCreate")->isEnabled());
        around->setValue(0);
        CHECK(message(d, "stepRepeatLayoutMessage").contains("Type the repeat length"));
        around->setValue(3 * (100 / kMm + 3));
        kind->setCurrentIndex(0);
        CHECK(close(around->value(), 3));
        spin(d, "stepRepeatBleed")->setValue(3);
        CHECK(message(d, "stepRepeatLayoutMessage").contains("only 1.5 mm of bleed between the columns"));
        widget<QComboBox>(d, "stepRepeatRotation")->setCurrentIndex(1);
        CHECK(d.options().rotation == 90);
        capture(d, "turned");

        // SR-19: the preview draws the red corner of the label where the plan puts it.
        auto* preview = dynamic_cast<StepRepeatPreview*>(d.findChild<QWidget*>("stepRepeatLayoutPreview"));
        CHECK(preview);
        const auto picture = preview->grab().toImage();
        pdffix::StepRepeatPlan plan;
        std::string error;
        CHECK(pdffix::planStepRepeat(d.options(), &plan, &error));
        const double scale = std::min((preview->width() - 34) / plan.pageWidthPt, (preview->height() - 8) / plan.pageHeightPt);
        const QPointF origin((preview->width() - 26 - plan.pageWidthPt * scale) / 2 + 26, (preview->height() - plan.pageHeightPt * scale) / 2);
        for (const auto& copy : plan.copies) {
            const QPointF at = (origin + QPointF(copy.labelPt[2] - 15, copy.labelPt[1] + 20) * scale) * picture.devicePixelRatio();
            const auto colour = picture.pixelColor(at.toPoint());
            CHECK(colour.red() > 150 && colour.green() < 120);
        }
        // Every field has a name for a screen reader and can be reached with the keyboard.
        for (auto* field : d.findChildren<QAbstractSpinBox*>()) CHECK(!field->accessibleName().isEmpty() && (field->focusPolicy() & Qt::TabFocus));
        for (auto* field : d.findChildren<QComboBox*>()) CHECK(!field->accessibleName().isEmpty() && (field->focusPolicy() & Qt::TabFocus));
        d.reject();
    });
    CHECK(QDir(dir.path()).entryList({"*.pdf"}).size() == 3);

    // Two objects are not one label.
    window.selectObjectIdsForTest({0, 1});
    withDialog([&](StepRepeatDialog& d) {
        CHECK(widget<QComboBox>(d, "stepRepeatLabelSource")->currentIndex() == 2);
        d.reject();
    });

    // Create: the suggested name, a name that is taken, and the new window.
    window.selectObjectIdsForTest({cutLine()});
    const auto windows = MainWindow::openWindows().size();
    QString suggested;
    const auto chooseFile = [&](const QString& name) {
        QTimer::singleShot(0, &window, [&, name] {
            auto* files = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            CHECK(files);
            suggested = files->selectedFiles().value(0);
            if (name.isEmpty()) return void(QMetaObject::invokeMethod(files, "reject"));
            files->selectFile(name);
            CHECK(QMetaObject::invokeMethod(files, "accept"));
        });
    };
    const auto layout = dir.filePath("job_2x3.pdf");
    withDialog([&](StepRepeatDialog& d) {
        chooseFile({});
        widget<QPushButton>(d, "stepRepeatCreate")->click();
        CHECK(QFileInfo(suggested) == QFileInfo(layout) && d.isVisible() && d.output().isEmpty());
        QString warning;
        chooseFile(job);
        QTimer answer;
        QObject::connect(&answer, &QTimer::timeout, [&] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) return;
            warning = box->text();
            box->accept();
        });
        answer.start(20);
        widget<QPushButton>(d, "stepRepeatCreate")->click();
        answer.stop();
        CHECK(warning.contains("cannot be replaced") && read(job) == original);
        chooseFile(layout);
        widget<QPushButton>(d, "stepRepeatCreate")->click();
        CHECK(widget<QProgressBar>(d, "stepRepeatProgress")->isVisibleTo(&d) && !widget<QPushButton>(d, "stepRepeatCreate")->isEnabled());
        CHECK(!widget<QSpinBox>(d, "stepRepeatColumns")->isEnabled());
    });
    CHECK(QFile::exists(layout) && read(job) == original);
    CHECK(MainWindow::openWindows().size() == windows + 1);
    auto* second = MainWindow::openWindows().last();
    CHECK(second != &window && waitFor([&] { return !second->engineBusyForTest() && second->windowTitle().startsWith("job_2x3.pdf"); }));
    capture(*second, "result");
    pdffix::StepRepeatOptions o;
    const double label[4] = {40, 30, 240, 130};
    std::copy(label, label + 4, o.labelPt);
    o.columns = 2;
    o.rows = 3;
    o.gapAcrossPt = o.gapAroundPt = 3 * kMm;
    o.sideMarginPt = 5 * kMm;
    o.bleedPt = 1.5 * kMm;
    std::string error;
    CHECK(pdffix::checkStepRepeat(job.toStdString(), layout.toStdString(), o, {}, {}, &error));  // SR-19: the file is what the window showed
    second->close();
    CHECK(waitFor([&] { return MainWindow::openWindows().size() == windows; }));

    // The settings are remembered, the label area is not; a layout that exists gets another name.
    window.selectObjectIdsForTest({cutLine()});
    withDialog([&](StepRepeatDialog& d) {
        widget<QSpinBox>(d, "stepRepeatColumns")->setValue(20);
        widget<QSpinBox>(d, "stepRepeatRows")->setValue(12);
        // SR-17: cancelled while it runs. The window stays with its settings.
        const auto large = dir.filePath("large.pdf");
        chooseFile(large);
        widget<QPushButton>(d, "stepRepeatCreate")->click();
        widget<QPushButton>(d, "stepRepeatCancel")->click();
        CHECK(waitFor([&] { return message(d, "stepRepeatFailure") == "Cancelled. No file was written."; }));
        CHECK(d.isVisible() && !QFile::exists(large) && widget<QPushButton>(d, "stepRepeatCreate")->isEnabled());
        capture(d, "cancelled");
        // The file changes on disk before Create.
        QFile file(job);
        CHECK(file.open(QIODevice::Append) && file.write("\n") == 1);
        file.close();
        chooseFile(large);
        widget<QPushButton>(d, "stepRepeatCreate")->click();
        CHECK(waitFor([&] { return message(d, "stepRepeatFailure").contains("source PDF has changed"); }));
        CHECK(!QFile::exists(large));
        capture(d, "failed");
        d.reject();
    });
    action->trigger();
    CHECK(window.findChild<librexpress::ui::StatusInfoBar*>()->currentDisplayMessage().contains("changed by another program"));
    open(trimmed);
    withDialog([&](StepRepeatDialog& d) {
        CHECK(d.options().columns == 20 && d.options().rows == 12 && close(d.options().labelPt[0], 40));
        chooseFile({});
        widget<QPushButton>(d, "stepRepeatCreate")->click();
        CHECK(QFileInfo(suggested).fileName() == "trimmed_20x12.pdf");
        // Closing the window while it writes cancels too.
        const auto large = dir.filePath("closed.pdf");
        chooseFile(large);
        widget<QPushButton>(d, "stepRepeatCreate")->click();
        d.close();
    });
    CHECK(!QFile::exists(dir.filePath("closed.pdf")) && QDir(dir.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot) == QStringList("settings"));

    // Marks and distortion.
    const auto die = dir.filePath("die.pdf");
    writeJob(die, "/TrimBox [40 70 240 170]", "Die Cut");
    open(die);
    const auto ready = [&](StepRepeatDialog& d) { return widget<QPushButton>(d, "stepRepeatCreate")->isEnabled(); };
    const auto short_ = dir.filePath("die_2x3_d97.00.pdf");
    withDialog([&](StepRepeatDialog& d) {
        auto* marks = widget<QGroupBox>(d, "stepRepeatMarks");
        auto* distortion = widget<QGroupBox>(d, "stepRepeatDistortion");
        CHECK(!marks->isChecked() && !distortion->isChecked() && ready(d));
        widget<QSpinBox>(d, "stepRepeatColumns")->setValue(2);
        widget<QSpinBox>(d, "stepRepeatRows")->setValue(3);
        CHECK(!d.options().marks.any() && d.options().heightFactor == 1);
        marks->setChecked(true);
        CHECK(!ready(d) && message(d, "stepRepeatMarksMessage").contains("Looking for the inks"));
        auto* inks = widget<QListWidget>(d, "stepRepeatInks");
        CHECK(waitFor([&] { return inks->count() > 0; }));
        // MD-10: only what prints in the label (magenta is the cut line), and the technical ink is off at first.
        QStringList on, off;
        for (int i = 0; i < inks->count(); ++i) (inks->item(i)->checkState() == Qt::Checked ? on : off) << inks->item(i)->text();
        CHECK(on == QStringList({"Magenta", "Black", "Brand Red"}) && off == QStringList({"Die Cut"}));
        CHECK(widget<QComboBox>(d, "stepRepeatTextInk")->currentText() == "Black");
        CHECK(!ready(d) && message(d, "stepRepeatMarksMessage").contains("side margin of at least 8.5 mm"));
        capture(d, "marks_no_room");
        spin(d, "stepRepeatMargin")->setValue(8.5);
        CHECK(ready(d) && message(d, "stepRepeatMarksMessage").isEmpty() && d.options().marks.inks.size() == 3);
        widget<QLineEdit>(d, "stepRepeatTints")->setText("100; 5x");
        CHECK(!ready(d) && message(d, "stepRepeatMarksMessage").contains("tints"));
        widget<QLineEdit>(d, "stepRepeatTints")->setText("100, 50, 10");
        CHECK(ready(d) && d.options().marks.tintsPercent == std::vector<int>({100, 50, 10}));
        widget<QLineEdit>(d, "stepRepeatText")->setText("Job 12");
        CHECK(ready(d) && d.options().marks.inks[size_t(d.options().marks.textInk)].kind == pdffix::kInkBlack);
        inks->item(1)->setCheckState(Qt::Unchecked);
        CHECK(!ready(d) && message(d, "stepRepeatMarksMessage").contains("ink of the text line"));
        inks->item(1)->setCheckState(Qt::Checked);
        for (const char* name : {"stepRepeatRegisters", "stepRepeatNames", "stepRepeatPatches"}) widget<QCheckBox>(d, name)->setChecked(false);
        widget<QLineEdit>(d, "stepRepeatText")->clear();
        CHECK(!ready(d) && message(d, "stepRepeatMarksMessage").contains("at least one kind"));
        for (const char* name : {"stepRepeatRegisters", "stepRepeatNames", "stepRepeatPatches"}) widget<QCheckBox>(d, name)->setChecked(true);
        widget<QLineEdit>(d, "stepRepeatText")->setText("Job 12");
        // Another label area can have other inks.
        spin(d, "stepRepeatHeight")->setValue(20 / kMm);
        CHECK(!ready(d) && waitFor([&] { return !message(d, "stepRepeatMarksMessage").contains("Looking"); }));
        CHECK(inks->findItems("Die Cut", Qt::MatchExactly).isEmpty());
        spin(d, "stepRepeatHeight")->setValue(100 / kMm);
        CHECK(waitFor([&] { return ready(d); }) && inks->count() == 4);

        // Distortion: nothing is suggested, and the three ways agree.
        distortion->setChecked(true);
        CHECK(!ready(d) && spin(d, "stepRepeatPercent")->value() == 0 && message(d, "stepRepeatDistortionMessage").contains("Type the distortion"));
        spin(d, "stepRepeatPercent")->setValue(16);
        CHECK(!ready(d) && message(d, "stepRepeatDistortionMessage").contains("at most 15%"));
        spin(d, "stepRepeatPercent")->setValue(3);
        CHECK(ready(d) && close(d.options().heightFactor, 0.97, 1e-9));
        const double repeat = 3 * (100 / kMm + 3);
        CHECK(message(d, "stepRepeatDistortionMessage").contains(QString("Printed repeat %1 mm, in the PDF %2 mm").arg(repeat, 0, 'f', 2).arg(repeat * 0.97, 0, 'f', 2)));
        CHECK(message(d, "stepRepeatDistortionMessage").contains("Do not also switch on distortion in the RIP."));
        auto* kind = widget<QComboBox>(d, "stepRepeatDistortionKind");
        kind->setCurrentIndex(1);
        CHECK(!ready(d));
        spin(d, "stepRepeatK")->setValue(repeat * 0.03);
        CHECK(ready(d) && close(d.options().heightFactor, 0.97, 1e-5));
        kind->setCurrentIndex(2);
        CHECK(!ready(d));
        spin(d, "stepRepeatThickness")->setValue(1.14);
        CHECK(!ready(d));
        spin(d, "stepRepeatBase")->setValue(0.18);
        CHECK(ready(d) && close(d.options().heightFactor, 1 - 6.0319 / repeat, 1e-5));
        capture(d, "marks_plate");
        kind->setCurrentIndex(0);

        // MD-17: the preview draws a patch where the plan puts it.
        auto* preview = dynamic_cast<StepRepeatPreview*>(d.findChild<QWidget*>("stepRepeatLayoutPreview"));
        const auto picture = preview->grab().toImage();
        pdffix::StepRepeatPlan plan;
        std::string error;
        CHECK(pdffix::planStepRepeat(d.options(), &plan, &error));
        const double scale = std::min((preview->width() - 34) / plan.pageWidthPt, (preview->height() - 8) / plan.pageHeightPt);
        const QPointF origin((preview->width() - 26 - plan.pageWidthPt * scale) / 2 + 26, (preview->height() - plan.pageHeightPt * scale) / 2);
        int seen = 0;
        for (const auto& mark : plan.marks) {
            if (mark.kind != pdffix::LayoutMark::Kind::Patch || mark.tintPercent != 100) continue;
            const auto& r = mark.rectPt;
            const auto colour = picture.pixelColor(((origin + QPointF(r[0] + r[2], r[1] + r[3]) / 2 * scale) * picture.devicePixelRatio()).toPoint());
            CHECK(colour.green() < 130);  // magenta, black and red are dark in green
            ++seen;
        }
        CHECK(seen == 3);
        for (auto* field : d.findChildren<QAbstractSpinBox*>()) CHECK(!field->accessibleName().isEmpty());
        for (auto* field : d.findChildren<QComboBox*>()) CHECK(!field->accessibleName().isEmpty());
        capture(d, "marks");
        chooseFile(short_);
        widget<QPushButton>(d, "stepRepeatCreate")->click();
        CHECK(QFileInfo(suggested) == QFileInfo(short_));
    });
    CHECK(QFile::exists(short_) && MainWindow::openWindows().size() == windows + 1);
    auto* plate = MainWindow::openWindows().last();
    CHECK(waitFor([&] { return !plate->engineBusyForTest() && plate->windowTitle().startsWith("die_2x3_d97.00.pdf"); }));
    capture(*plate, "marks_result");
    plate->close();
    CHECK(waitFor([&] { return MainWindow::openWindows().size() == windows; }));
    // MD-18: distortion is off again, but its value is not lost. The marks stay, without the text.
    withDialog([&](StepRepeatDialog& d) {
        CHECK(widget<QGroupBox>(d, "stepRepeatMarks")->isChecked() && widget<QLineEdit>(d, "stepRepeatText")->text().isEmpty());
        CHECK(!widget<QGroupBox>(d, "stepRepeatDistortion")->isChecked() && spin(d, "stepRepeatPercent")->value() == 3 && d.options().heightFactor == 1);
        CHECK(waitFor([&] { return ready(d); }));
        widget<QGroupBox>(d, "stepRepeatMarks")->setChecked(false);
        d.reject();
    });
    // MD-07: a distorted layout cannot be distorted again.
    open(short_);
    withDialog([&](StepRepeatDialog& d) {
        CHECK(!widget<QGroupBox>(d, "stepRepeatDistortion")->isEnabled() && widget<QGroupBox>(d, "stepRepeatDistortion")->title().contains("already distorted (97.00%)"));
        capture(d, "already_distorted");
        d.reject();
    });
    open(trimmed);

    // SR-20: pending changes have to be saved first.
    InPlaceSaveTestAccess::recolour(window);
    CHECK(widget<QListWidget>(window, "rulesList")->count() == 1);
    CHECK(waitFor([&] { return !window.engineBusyForTest(); }));
    action->trigger();
    CHECK(!QApplication::activeModalWidget());
    std::printf("status with pending changes: %s\n", qPrintable(window.findChild<librexpress::ui::StatusInfoBar*>()->currentDisplayMessage()));
    CHECK(window.findChild<librexpress::ui::StatusInfoBar*>()->currentDisplayMessage().contains("pending changes first"));

    std::printf("All step and repeat window checks passed\n");
    return 0;
}
