#include "MainWindow.h"
#include "PageView.h"
#include "CmykDisplay.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/InkColourReplacementDialog.h"
#include "ui/theme/ThemeManager.h"

#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <cstdio>
#include <cstdlib>
#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace pdffix;
using namespace librexpress::ui;
namespace actions = librexpress::ui::actions;

namespace {
const QString fixtures = QStringLiteral(PDFFIX_TESTDATA_DIR "/oe2_inks/");

template <typename Check>
bool waitFor(Check done, int limitMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < limitMs && !done()) QApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

template <typename T>
T* widget(QWidget& owner, const QString& name) {
    auto* result = owner.findChild<T*>(name);
    CHECK(result);
    return result;
}

void saveCapture(QWidget& widget, const QString& name) {
    const QString dir = qEnvironmentVariable("LX_OE3_GRAB_DIR");
    QApplication::processEvents();
    if (!dir.isEmpty()) {
        CHECK(QDir().mkpath(dir));
        CHECK(widget.grab().save(QDir(dir).filePath(name + QStringLiteral(".png"))));
    }
}

void key(QWidget& target, Qt::Key k) {
    QKeyEvent event(QEvent::KeyPress, k, Qt::NoModifier);
    QApplication::sendEvent(&target, &event);
}

qint64 workingSet() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS counters{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) return counters.WorkingSetSize;
#endif
    return 0;
}

void standalone() {
    PdfSeparationEngine pdf;
    std::string error;
    const auto profile = CmykDisplayTransform::fromIccFile(PDFFIX_TESTDATA_DIR "/icc/artifex_cmyk_swop.icc", &error);
    CHECK(profile);
    CHECK(pdf.loadDocument((fixtures + "cmyk_fill.pdf").toStdString(), &error));
    PageObjects page;
    CHECK(pdf.scanObjects(0, &page, &error));
    auto inventory = InkInspectionInventory{};
    const std::string longName = "Technical White / varnish — " + std::string(200, 'W');
    inventory.inks.push_back({longName, -1, true, {1, 1, 1}});
    for (int i = 0; i < 1000; ++i) inventory.inks.push_back({"Cached technical ink " + std::to_string(i)});
    const PropertyContext context{1, 0, 1, 0, 0};
    InkSelectionInspection ink;
    CHECK(inspectInkComponents(page, context, {context, {0}}, inventory, true, &ink));

    QElapsedTimer timer;
    timer.start();
    InkColourReplacementDialog dialog({{QStringLiteral("Selected fill"), ink.fill}}, inventory, profile, 300, .005f, nullptr);
    dialog.resize(405, 685);
    dialog.show();
    QApplication::processEvents();
    std::printf("Offscreen open + source + 1001 cached inks: %.2f ms\n", timer.nsecsElapsed() / 1e6);
    auto* apply = widget<QPushButton>(dialog, "replacementApply");
    auto* cyan = widget<QLineEdit>(dialog, "replacementInk0");
    auto* magenta = widget<QLineEdit>(dialog, "replacementInk1");
    auto* yellow = widget<QLineEdit>(dialog, "replacementInk2");
    auto* black = widget<QLineEdit>(dialog, "replacementInk3");
    auto* rows = widget<QTreeWidget>(dialog, "replacementInkInventory");
    CHECK(rows->topLevelItemCount() == 1001 && rows->verticalScrollBar()->maximum() > 0);
    CHECK(rows->topLevelItem(0)->text(0) == QString::fromStdString(longName));
    CHECK(rows->topLevelItem(0)->toolTip(0).contains(QString::fromStdString(longName)));
    CHECK(rows->topLevelItem(0)->text(1) == QStringLiteral("—"));
    CHECK(rows->editTriggers() == QAbstractItemView::NoEditTriggers);
    CHECK(!apply->isEnabled() && yellow->text() == "0");
    CHECK(QAccessible::queryAccessibleInterface(cyan)->text(QAccessible::Name).contains("Cyan"));
    QPixmap firstProof;
    for (auto* label : dialog.findChildren<QLabel*>())
        if (label->accessibleName().contains("Replacement colour proof")) firstProof = label->pixmap();
    CHECK(!firstProof.isNull());
    saveCapture(dialog, "offscreen_light_zero_absent");
    // insert() goes through the validator, like typing and pasting.
    for (const char* rejected : {"200", "100.5", "-1", "abc"}) {
        yellow->selectAll();
        yellow->insert(QString::fromLatin1(rejected));
        CHECK(yellow->text() == "0");
    }
    yellow->selectAll();
    yellow->insert(QStringLiteral("100"));
    CHECK(yellow->text() == "100");
    yellow->setText(QStringLiteral("0"));
    cyan->setFocus();
    key(*cyan, Qt::Key_Tab);
    CHECK(magenta->hasFocus());
    magenta->setText(QStringLiteral("95,125"));
    CHECK(apply->isEnabled() && dialog.rule()->cmyk[1] == static_cast<float>(.95125));
    yellow->setText(QStringLiteral("95"));
    black->setText(QStringLiteral("80"));
    CHECK(widget<QLabel>(dialog, "replacementProcessSum")->text().contains("Above profile limit"));
    for (auto* label : dialog.findChildren<QLabel*>())
        if (label->accessibleName().contains("Replacement colour proof")) CHECK(firstProof.toImage() != label->pixmap().toImage());
    dialog.findChild<QScrollArea*>()->ensureWidgetVisible(widget<QLabel>(dialog, "replacementProcessSum"));
    saveCapture(dialog, "offscreen_live_proof_sum");
    timer.restart();
    for (int i = 0; i < 200; ++i) magenta->setText(i % 2 ? "93,75" : "95,125");
    std::printf("200 numeric edits + ICC swatches (synchronous): %.2f ms\n", timer.nsecsElapsed() / 1e6);
    for (auto invalid : {"", "NaN", "Inf", "100,0001", "-0,1", "99.5", "1,2,3"}) {
        magenta->setText(QString::fromLatin1(invalid));
        CHECK(!apply->isEnabled() && !dialog.rule());
    }
    saveCapture(dialog, "offscreen_invalid");
    ThemeManager::instance().setThemeMode(ThemeMode::Dark, false);
    dialog.resize(320, 565);
    dialog.findChild<QScrollArea*>()->ensureWidgetVisible(rows);
    saveCapture(dialog, "offscreen_dark_narrow_inventory");
    CHECK(dialog.rect().contains(apply->mapTo(&dialog, apply->rect().bottomRight())));
    ThemeManager::instance().setThemeMode(ThemeMode::System, false);
    saveCapture(dialog, "offscreen_system");
    auto* buttons = dialog.findChild<QDialogButtonBox*>();
    CHECK(buttons);
    buttons->button(QDialogButtonBox::Reset)->click();
    CHECK(!apply->isEnabled() && cyan->text() == "100" && yellow->text() == "0");
    key(dialog, Qt::Key_Escape);
    CHECK(!dialog.isVisible());
}

void mainWindow() {
    QTemporaryDir inputFolder;
    CHECK(inputFolder.isValid());
    const QString source = inputFolder.filePath("test.pdf");
    CHECK(QFile::copy(fixtures + "cmyk_fill.pdf", source));
    MainWindow window;
    window.resize(1150, 850);
    window.show();
    auto* view = window.pageViewForTest();
    auto* command = window.actionRegistry()->action(actions::kEditReplaceColor);
    auto* after = window.actionRegistry()->action(actions::kViewAfter);
    auto* before = window.actionRegistry()->action(actions::kViewBefore);
    auto* live = window.actionRegistry()->action(actions::kViewLivePreview);
    if (live->isChecked()) live->trigger();
    auto* rules = widget<QListWidget>(window, "rulesList");
    CHECK(command->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_R));
    auto* entry = widget<QToolButton>(window, "propertiesReplaceMatchingColour");
    CHECK(entry->defaultAction() == command);
    const auto open = [&](const QString& path) {
        window.openPath(path);
        CHECK(waitFor([&] { return !window.engineBusyForTest() && !window.objectsForTest().objects.empty(); }));
    };
    const auto edit = [&](auto run, bool fromProperties = false) {
        QElapsedTimer latency;
        latency.start();
        bool entered = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<InkColourReplacementDialog*>(QApplication::activeModalWidget());
            CHECK(dialog);
            entered = true;
            std::printf("MainWindow to modal: %.2f ms\n", latency.nsecsElapsed() / 1e6);
            run(*dialog);
            CHECK(!dialog->isVisible());
        });
        if (fromProperties) entry->click();
        else command->trigger();
        CHECK(entered);
    };
    open(source);
    edit([](auto& dialog) {
        CHECK(!widget<QPushButton>(dialog, "replacementApply")->isEnabled());
        saveCapture(dialog, "offscreen_no_selection");
        dialog.reject();
    });
    window.selectObjectIdsForTest({0});
    const auto canvas = view->grab().toImage();
    const auto rect = view->geometry();
    const auto origin = view->mapToGlobal(QPoint());
    saveCapture(*view, "offscreen_canvas_before_dialog");
    edit([](auto& dialog) {
        widget<QLineEdit>(dialog, "replacementInk1")->setText("51,125");
        CHECK(dialog.rule());
        saveCapture(dialog, "offscreen_selected_fill");
        key(dialog, Qt::Key_Escape);
    }, true);
    CHECK(rules->count() == 0 && window.selectedCountForTest() == 1);
    CHECK(view->geometry() == rect && view->mapToGlobal(QPoint()) == origin && view->grab().toImage() == canvas);
    saveCapture(*view, "offscreen_canvas_after_dialog");
    const auto apply = [&](auto& dialog) {
        widget<QLineEdit>(dialog, "replacementInk1")->setText("51,125");
        CHECK(dialog.rule());
        CHECK(widget<QPushButton>(dialog, "replacementApply")->isEnabled());
        widget<QPushButton>(dialog, "replacementApply")->click();
    };
    edit(apply);
    CHECK(rules->count() == 1);
    edit(apply);
    CHECK(rules->count() == 1);  // same source already has precedence
    // Supersede a job before its watcher can accept the result.
    after->trigger();
    std::puts("Queued preview to supersede.");
    CHECK(QMetaObject::invokeMethod(&window, "clearRules", Qt::DirectConnection));
    CHECK(rules->count() == 0);
    window.selectObjectIdsForTest({0});
    edit(apply);
    std::puts("Replacement rule requeued.");
    QElapsedTimer preview;
    preview.start();
    const auto memoryBefore = workingSet();
    for (int i = 0; i < 4; ++i) {
        after->trigger();
        CHECK(waitFor([&] { return window.windowTitle().contains("[PREVIEW") && !window.engineBusyForTest(); }));
        CHECK(rules->count() == 1);
        if (i == 0) saveCapture(window, "offscreen_existing_after_view");
        before->trigger();
        CHECK(waitFor([&] { return !window.windowTitle().contains("[PREVIEW") && !window.engineBusyForTest(); }));
        if (i == 0) saveCapture(window, "offscreen_existing_before_view");
        window.selectObjectIdsForTest({0});
        edit([](auto& dialog) { dialog.reject(); });
    }
    std::printf("4 Before/After and reopen/cancel cycles: %lld ms, working set delta %lld KiB\n",
                preview.elapsed(), (workingSet() - memoryBefore) / 1024);
    CHECK(rules->count() == 1);
    // Change the source identity while the dialog is open; acceptance must not append a rule.
    edit([&](auto& dialog) {
        QFile file(source);
        CHECK(file.open(QIODevice::Append));
        CHECK(file.write("\n% external change\n") > 0);
        file.close();
        widget<QLineEdit>(dialog, "replacementInk1")->setText("52,25");
        widget<QPushButton>(dialog, "replacementApply")->click();
    });
    CHECK(rules->count() == 1);
    after->trigger();
    CHECK(!window.windowTitle().contains("[PREVIEW"));

    open(fixtures + "combined.pdf");
    window.selectObjectIdsForTest({0, 1});
    edit([](auto& dialog) {
        auto* sourceChoice = widget<QComboBox>(dialog, "replacementSourceChannel");
        CHECK(sourceChoice->count() == 3 && sourceChoice->currentIndex() == 0);
        CHECK(!widget<QPushButton>(dialog, "replacementApply")->isEnabled());
        saveCapture(dialog, "offscreen_choose_fill_or_stroke");
        sourceChoice->setCurrentIndex(2);
        CHECK(widget<QLineEdit>(dialog, "replacementInk1")->isEnabled());
        saveCapture(dialog, "offscreen_explicit_stroke");
        dialog.reject();
    });

    open(fixtures + "spot.pdf");
    window.selectObjectIdsForTest({1});
    edit([](auto& dialog) {
        CHECK(!widget<QLineEdit>(dialog, "replacementInk0")->isEnabled());
        CHECK(!widget<QPushButton>(dialog, "replacementApply")->isEnabled());
        saveCapture(dialog, "offscreen_unsupported_spot");
        dialog.reject();
    });
    open(fixtures + "mixed_selection.pdf");
    window.selectObjectIdsForTest({0, 1});
    edit([](auto& dialog) {
        CHECK(!widget<QPushButton>(dialog, "replacementApply")->isEnabled());
        CHECK(widget<QLabel>(dialog, "replacementValidation")->text().contains("Mixed"));
        saveCapture(dialog, "offscreen_mixed_selection");
        dialog.reject();
    });
    open(fixtures + "icc.pdf");
    CHECK(window.objectsForTest().cmykAdmission.colourRestriction.empty());
    CHECK(window.objectsForTest().cmykAdmission.overprintRestriction.empty());
    window.selectObjectIdsForTest({0});
    edit([](auto& dialog) {
        CHECK(!widget<QLineEdit>(dialog, "replacementInk0")->isEnabled());
        CHECK(!widget<QComboBox>(dialog, "replacementFillOverprint")->isEnabled());
        CHECK(!widget<QPushButton>(dialog, "replacementApply")->isEnabled());
        CHECK(widget<QLabel>(dialog, "replacementValidation")->text().contains("unavailable as a DeviceCMYK match sample"));
        saveCapture(dialog, "offscreen_icc_source_guard");
        dialog.reject();
    });

    // Separate negative fixture: a broken ICCBased CMYK profile that falls back to device values
    // must still block DeviceCMYK colour replacement as ambiguous.
    {
        const QString brokenIccPath = inputFolder.filePath("broken_icc_fallback.pdf");
        const std::string s = "0 0 0 1 k 10 10 40 40 re f\n";
        const std::vector<std::string> objs = {
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] "
            "/Resources << /ColorSpace << /CS1 [/ICCBased 5 0 R] >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream",
            "<< /N 4 /Alternate /DeviceCMYK /Length 18 >>\nstream\nnot-an-icc-profile\nendstream"
        };
        std::string pdf = "%PDF-1.4\n";
        std::vector<long> off(objs.size() + 1, 0);
        for (size_t i = 0; i < objs.size(); ++i) {
            off[i + 1] = static_cast<long>(pdf.size());
            pdf += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
        }
        const long xref = static_cast<long>(pdf.size());
        pdf += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
        for (size_t i = 1; i <= objs.size(); ++i) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%010ld 00000 n \n", off[i]);
            pdf += buf;
        }
        pdf += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
               std::to_string(xref) + "\n%%EOF\n";
        QFile f(brokenIccPath);
        CHECK(f.open(QIODevice::WriteOnly));
        CHECK(f.write(pdf.data(), static_cast<qint64>(pdf.size())) == static_cast<qint64>(pdf.size()));
        CHECK(f.flush());
        f.close();
        open(brokenIccPath);
        CHECK(!window.objectsForTest().cmykAdmission.colourRestriction.empty());
        CHECK(!window.objectsForTest().cmykReplacementSampleSafe);
        window.selectObjectIdsForTest({0});
        edit([](auto& dialog) {
            CHECK(!widget<QLineEdit>(dialog, "replacementInk0")->isEnabled());
            CHECK(widget<QComboBox>(dialog, "replacementFillOverprint")->isEnabled());
            CHECK(!widget<QPushButton>(dialog, "replacementApply")->isEnabled());
            CHECK(widget<QLabel>(dialog, "replacementValidation")->text().contains("ambiguous"));
            dialog.reject();
        });
    }

    open(fixtures + "cmyk_fill.pdf");
    window.selectObjectIdsForTest({0});
    edit(apply);
    CHECK(rules->count() == 1);
    QTimer::singleShot(0, &window, [] {
        auto* message = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        CHECK(message);
        message->accept();
    });
    window.openPath(inputFolder.filePath("missing.pdf"));
    CHECK(rules->count() == 1);
    open(QStringLiteral(PDFFIX_TESTDATA_DIR "/phase7_images.pdf"));
    auto* pageSpin = widget<QSpinBox>(window, "pageSpin");
    CHECK(pageSpin->maximum() >= 2);
    window.selectObjectIdsForTest({0});
    pageSpin->setValue(2);
    CHECK(waitFor([&] { return window.currentPageIndexForTest() == 1 && !window.engineBusyForTest(); }));
    CHECK(window.selectedCountForTest() == 0);
    edit([](auto& dialog) {
        CHECK(!widget<QPushButton>(dialog, "replacementApply")->isEnabled());
        dialog.reject();
    });
}
} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
    QApplication app(argc, argv);
    QTemporaryDir settings;
    CHECK(settings.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    app.setOrganizationName("LibreXpressOE3Test");
    app.setApplicationName("ReplaceMatchingColour");
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    ThemeManager::instance().initialize(&app);
    ThemeManager::instance().setThemeMode(ThemeMode::Light, false);
    standalone();
    ThemeManager::instance().setThemeMode(ThemeMode::Light, false);
    mainWindow();
    puts("OE-3 offscreen UI integration passed.");
}
