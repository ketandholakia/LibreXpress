#include "export_tiff_test_support.h"
#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/InkColourReplacementDialog.h"
#include "ui/theme/ThemeManager.h"

#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
using namespace librexpress::ui;
using namespace pdffix;

template<class T> T* widget(QWidget& parent, const char* name) {
    auto* result = parent.findChild<T*>(QString::fromLatin1(name));
    CHECK(result);
    return result;
}

template<class F> bool waitFor(F done) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 15000 && !done()) QApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

void capture(QWidget& window, const QString& name) {
    const auto directory = qEnvironmentVariable("LX_OE3A_GRAB_DIR");
    if (directory.isEmpty()) return;
    QApplication::processEvents();
    CHECK(QDir().mkpath(directory));
    CHECK(window.grab().save(QDir(directory).filePath(name + ".png")));
}

QByteArray fixture(bool form, const QString& path) {
    tt::MiniPdf pdf;
    std::string resources = "/ColorSpace << /S " + tt::sepCs("Varnish #23Coat", "0 .8 .1 0") +
        " /W " + tt::sepCs("Opaque White", "0 0 0 0") +
        " >> /Font << /Ft << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
    std::string contents = "q /S cs 1 scn 20 30 80 80 re f Q /W cs .4 scn 120 30 30 80 re f";
    contents += " q 0 0 0 1 k BT /Ft 12 Tf 20 160 Td (Ordinary label text) Tj ET Q";
    if (form) {
        const int object = pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 20 20] /Resources << >>",
                                      "0 0 20 20 re f");
        resources += " /XObject << /F " + std::to_string(object) + " 0 R >>";
        contents += " q 1 0 0 1 20 125 cm /F Do Q";
    }
    pdf.page(contents, resources);
    const auto bytes = QByteArray::fromStdString(pdf.build());
    QFile out(path);
    CHECK(out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size());
    return bytes;
}

void exercise(const QString& accepted, const QString& rejected, const QByteArray& original) {
    MainWindow window;
    window.resize(1140, 820);
    window.show();
    auto* view = window.pageViewForTest();
    auto* action = window.actionRegistry()->action(actions::kEditReplaceColor);
    auto* after = window.actionRegistry()->action(actions::kViewAfter);
    auto* before = window.actionRegistry()->action(actions::kViewBefore);
    auto* live = window.actionRegistry()->action(actions::kViewLivePreview);
    if (live->isChecked()) live->trigger();
    auto* rules = widget<QListWidget>(window, "rulesList");
    const auto open = [&](const QString& path) {
        window.openPath(path);
        CHECK(waitFor([&] { return !window.engineBusyForTest() && !window.objectsForTest().objects.empty(); }));
        window.selectObjectIdsForTest({0});
    };
    const auto edit = [&](auto check) {
        bool opened = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<InkColourReplacementDialog*>(QApplication::activeModalWidget());
            CHECK(dialog);
            // The offscreen platform does not give exec() native window activation.
            // Activate the modal explicitly before exercising keyboard focus.
            QApplication::setActiveWindow(dialog);
            CHECK(waitFor([&] { return QApplication::activeWindow() == dialog; }));
            opened = true;
            check(*dialog);
        });
        action->trigger();
        CHECK(opened);
    };
    open(accepted);
    const auto origin = view->mapToGlobal(QPoint{});
    const auto geometry = view->geometry();
    const auto canvas = view->grab().toImage();
    edit([](auto& dialog) {
        auto* value = widget<QLineEdit>(dialog, "replacementSpotTint");
        auto* apply = widget<QPushButton>(dialog, "replacementApply");
        auto* inventory = widget<QTreeWidget>(dialog, "replacementInkInventory");
        CHECK(value->isVisible() && value->isEnabled() && value->text() == "100");
        CHECK(dialog.height() <= 560);
        CHECK(widget<QLabel>(dialog, "replacementSpotIdentity")->text().contains("Varnish #Coat"));
        CHECK(widget<QLabel>(dialog, "replacementSpotSource")->text().contains("100"));
        CHECK(QAccessible::queryAccessibleInterface(value)->text(QAccessible::Name).contains("tint"));
        CHECK(inventory->editTriggers() == QAbstractItemView::NoEditTriggers && !apply->isEnabled());
        for (const auto* invalid : {"", "-1", "100,1", "NaN", "Inf", "1.234,5"}) {
            value->setText(QString::fromLatin1(invalid));
            CHECK(!dialog.rule() && !apply->isEnabled());
        }
        QElapsedTimer edits;
        edits.start();
        for (int i = 0; i < 100; ++i) value->setText(i % 2 ? "60,125" : "0");
        std::printf("100 draft edits: %.2f ms\n", edits.nsecsElapsed() / 1e6);
        CHECK(dialog.rule() && dialog.rule()->spotTint == .60125f);
        value->setFocus();
        CHECK(waitFor([&] { return QApplication::focusWidget() == value && value->hasFocus(); }));
        QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
        QApplication::sendEvent(value, &tab);
        CHECK(!value->hasFocus());
        capture(dialog, "supported_light_fractional");
        ThemeManager::instance().setThemeMode(ThemeMode::Dark, false);
        value->setText("0");
        CHECK(dialog.rule() && dialog.rule()->spotTint == 0.f && apply->isEnabled());
        capture(dialog, "supported_dark_zero");
        ThemeManager::instance().setThemeMode(ThemeMode::System, false);
        capture(dialog, "supported_system");
        ThemeManager::instance().setThemeMode(ThemeMode::Light, false);
        apply->click();
    });
    CHECK(rules->count() == 1 && window.selectedCountForTest() == 1);
    CHECK(view->geometry() == geometry && view->mapToGlobal(QPoint{}) == origin && view->grab().toImage() == canvas);
    const auto applyAgain = [](auto& dialog) {
        widget<QLineEdit>(dialog, "replacementSpotTint")->setText("62,5");
        widget<QPushButton>(dialog, "replacementApply")->click();
    };
    edit(applyAgain);
    CHECK(rules->count() == 1);
    after->trigger();
    CHECK(QMetaObject::invokeMethod(&window, "clearRules", Qt::DirectConnection));
    CHECK(rules->count() == 0);
    window.selectObjectIdsForTest({0});
    edit(applyAgain);
    after->trigger();
    const auto observedTint = [&](float expected) {
        const auto& objects = window.objectsForTest().objects;
        return !window.engineBusyForTest() && !objects.empty() && !objects.front().fill.comps.empty() &&
               objects.front().fill.comps[0] == expected;
    };
    CHECK(waitFor([&] { return window.windowTitle().contains("[PREVIEW") && observedTint(.625f); }));
    capture(window, "supported_after");
    before->trigger();
    CHECK(waitFor([&] { return !window.windowTitle().contains("[PREVIEW") && observedTint(1.f); }));
    capture(window, "supported_before");
    {
        QFile input(accepted);
        CHECK(input.open(QIODevice::ReadOnly) && input.readAll() == original);
    }
    CHECK(QMetaObject::invokeMethod(&window, "clearRules", Qt::DirectConnection));
    window.selectObjectIdsForTest({0});
    edit([&](auto& dialog) {
        QFile source(accepted);
        CHECK(source.open(QIODevice::Append) && source.write("\n% changed during dialog\n") > 0);
        source.close();
        applyAgain(dialog);
    });
    CHECK(rules->count() == 0);
    open(rejected);
    edit([](auto& dialog) {
        CHECK(!widget<QPushButton>(dialog, "replacementApply")->isEnabled());
        CHECK(!widget<QLineEdit>(dialog, "replacementSpotTint")->isEnabled());
        CHECK(widget<QLabel>(dialog, "replacementSpotSource")->text().contains("100"));
        CHECK(widget<QLabel>(dialog, "replacementValidation")->text().contains("Form XObject /F"));
        capture(dialog, "rejected_form");
        dialog.reject();
    });
    CHECK(rules->count() == 0);
}
} // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
    QApplication app(argc, argv);
    QTemporaryDir settings;
    CHECK(settings.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    app.setOrganizationName("LibreXpressOE3ATest");
    app.setApplicationName("RestrictedSpotTintReplacement");
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    ThemeManager::instance().initialize(&app);
    ThemeManager::instance().setThemeMode(ThemeMode::Light, false);
    const auto source = settings.filePath("vector.pdf");
    const auto form = settings.filePath("form.pdf");
    const auto bytes = fixture(false, source);
    fixture(true, form);
    exercise(source, form, bytes);
    std::puts("OE-3A offscreen: supported and refused spot tint, accessibility, stale sample and Before/After passed.");
}
