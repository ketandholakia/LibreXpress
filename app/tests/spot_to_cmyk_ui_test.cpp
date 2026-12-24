// Edit > Allow replacing spot colours with CMYK: the option, the window, the warnings and the result.
#include "export_tiff_test_support.h"
#include "MainWindow.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/InkColourReplacementDialog.h"
#include "ui/theme/ThemeManager.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
using namespace librexpress::ui;

template <class T> T* widget(QWidget& parent, const char* name) {
    auto* result = parent.findChild<T*>(QString::fromLatin1(name));
    CHECK(result);
    return result;
}

template <class F> bool waitFor(F done) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 20000 && !done()) QApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

void capture(QWidget& window, const char* name) {
    const auto directory = qEnvironmentVariable("LX_SPOT_GRAB_DIR");
    if (directory.isEmpty()) return;
    QApplication::processEvents();
    CHECK(window.grab().save(QDir(directory).filePath(QString::fromLatin1(name) + QStringLiteral(".png"))));
}

/** Object 0: the ink at 100%. Object 1: at 50%, in grouped artwork. The tint transform is Type 4. */
void write(const QString& path, const std::string& ink, bool gradient) {
    tt::MiniPdf pdf;
    const auto function = std::to_string(pdf.stream("/FunctionType 4 /Domain [0 1] /Range [0 1 0 1 0 1 0 1]",
                                                    "{ dup .2 mul exch dup .4 mul exch .8 mul 0 }")) + " 0 R";
    const auto space = "[/Separation /" + ink + " /DeviceCMYK " + function + "]";
    const auto form = std::to_string(pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 60 60] /Resources << "
                                                "/ColorSpace << /S " + space + " >> >>",
                                                "/S cs .5 scn 0 0 50 50 re f")) + " 0 R";
    const auto ramp = std::to_string(pdf.add("<< /FunctionType 2 /Domain [0 1] /C0 [0] /C1 [1] /N 1 >>")) + " 0 R";
    pdf.page("/S cs 1 scn 10 10 60 60 re f\nq 1 0 0 1 100 10 cm /Fm Do Q\n" +
             std::string(gradient ? "q 10 100 60 60 re W n /Sh sh Q" : ""),
             "/ColorSpace << /S " + space + " >> /XObject << /Fm " + form + " >>" +
             (gradient ? " /Shading << /Sh << /ShadingType 2 /ColorSpace " + space +
                         " /Coords [10 0 70 0] /Function " + ramp + " >> >>" : std::string()));
    QFile out(path);
    const auto bytes = QByteArray::fromStdString(pdf.build());
    CHECK(out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size());
}
}  // namespace

int main(int argc, char** argv) {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.filePath("settings"));
    QApplication::setOrganizationName("LibreXpressTest");
    QApplication::setApplicationName("SpotToCmyk");
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    ThemeManager::instance().initialize(&app);
    QLocale::setDefault(QLocale::c());

    const auto gold = dir.filePath("gold.pdf"), fade = dir.filePath("fade.pdf"), die = dir.filePath("die.pdf");
    write(gold, "Gold", false);
    write(fade, "Gold", true);
    write(die, "CutContour", false);

    MainWindow window;
    window.resize(1140, 820);
    window.show();
    MainWindow other;
    auto* option = window.actionRegistry()->action(actions::kEditAllowSpotToCmyk);
    auto* otherOption = other.actionRegistry()->action(actions::kEditAllowSpotToCmyk);
    auto* replace = window.actionRegistry()->action(actions::kEditReplaceColor);
    auto* rules = widget<QListWidget>(window, "rulesList");
    CHECK(option->isCheckable() && !option->isChecked());  // off until someone turns it on

    const auto open = [&](const QString& path) {
        window.openPath(path);
        CHECK(waitFor([&] { return !window.engineBusyForTest() && window.objectsForTest().objects.size() >= 2 &&
                                   window.windowTitle().startsWith(QFileInfo(path).fileName()); }));
    };
    const auto edit = [&](std::vector<int> ids, auto check) {
        window.selectObjectIdsForTest(ids);
        bool opened = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<InkColourReplacementDialog*>(QApplication::activeModalWidget());
            CHECK(dialog);
            opened = true;
            check(*dialog);
        });
        replace->trigger();
        CHECK(opened);
    };

    // Off: the window works as before and says how to get CMYK values.
    open(gold);
    edit({0}, [](auto& dialog) {
        CHECK(widget<QComboBox>(dialog, "replacementSpotAction")->isHidden());
        CHECK(widget<QLineEdit>(dialog, "replacementInk0")->isHidden() ||
              !widget<QLineEdit>(dialog, "replacementInk0")->isVisible());
        CHECK(!widget<QPushButton>(dialog, "replacementApply")->isEnabled());
        CHECK(widget<QLabel>(dialog, "replacementSpotReason")->text().contains("Allow replacing spot colours"));
        capture(dialog, "spot_off");
        dialog.reject();
    });

    // One option for every window, remembered.
    option->trigger();
    CHECK(option->isChecked() && otherOption->isChecked() && QSettings().value("edit/allowSpotToCmyk").toBool());
    otherOption->trigger();
    CHECK(!option->isChecked());
    option->trigger();
    CHECK(MainWindow().actionRegistry()->action(actions::kEditAllowSpotToCmyk)->isChecked());

    // On: the PDF's own CMYK equivalent is filled in; two tints of one ink may be selected together.
    for (const auto& ids : {std::vector<int>{0}, std::vector<int>{0, 1}}) {
        edit(ids, [&](auto& dialog) {
            auto* action = widget<QComboBox>(dialog, "replacementSpotAction");
            auto* apply = widget<QPushButton>(dialog, "replacementApply");
            CHECK(action->isVisible() && action->currentIndex() == 1);
            const char* expected[] = {"20", "40", "80", "0"};
            for (int i = 0; i < 4; ++i) {
                auto* field = dialog.template findChild<QLineEdit*>(QStringLiteral("replacementInk%1").arg(i));
                CHECK(field && field->isVisible() && field->isEnabled() && field->text() == expected[i]);
            }
            CHECK(!widget<QLineEdit>(dialog, "replacementSpotTint")->isVisible());
            CHECK(!widget<QComboBox>(dialog, "replacementFillOverprint")->isEnabled());
            auto* cyan = widget<QLineEdit>(dialog, "replacementInk0");
            for (const auto* invalid : {"", "-1", "101", "x"}) {
                cyan->setText(QString::fromLatin1(invalid));
                CHECK(!apply->isEnabled() && !dialog.rule());
            }
            cyan->setText("0");
            CHECK(apply->isEnabled() && dialog.rule());
            capture(dialog, "spot_on");
            // The tint editor still refuses this PDF, and going back and forth loses nothing else.
            action->setCurrentIndex(0);
            CHECK(!apply->isEnabled() && widget<QLabel>(dialog, "replacementSpotReason")->isVisible());
            CHECK(!cyan->isVisible());
            action->setCurrentIndex(1);
            CHECK(cyan->isVisible() && cyan->text() == "20" && apply->isEnabled());
            cyan->setText("0");
            if (ids.size() == 2) apply->click();
            else dialog.reject();
        });
    }
    CHECK(waitFor([&] { return rules->count() == 1; }));
    CHECK(rules->item(0)->text().contains("CMYK 0/40/80/0 at 100% tint"));

    // The After view shows the values, scaled for the 50% tint in grouped artwork.
    auto* after = window.actionRegistry()->action(actions::kViewAfter);
    CHECK(waitFor([&] { return after->isEnabled(); }));
    after->trigger();
    CHECK(waitFor([&] {
        const auto& objects = window.objectsForTest().objects;
        return !window.engineBusyForTest() && objects.size() == 2 &&
               objects[0].fill.kind == pdffix::ColorSpaceKind::Cmyk;
    }));
    const auto& objects = window.objectsForTest().objects;
    CHECK(std::fabs(objects[0].fill.comps[1] - .4f) < 1e-3f && std::fabs(objects[0].fill.comps[2] - .8f) < 1e-3f);
    CHECK(objects[1].fill.kind == pdffix::ColorSpaceKind::Cmyk && std::fabs(objects[1].fill.comps[1] - .2f) < 1e-3f);
    window.actionRegistry()->action(actions::kViewBefore)->trigger();
    CHECK(waitFor([&] { return !window.engineBusyForTest() &&
                               window.objectsForTest().objects[0].fill.kind == pdffix::ColorSpaceKind::Separation; }));

    // A second rule for the same ink would never apply.
    edit({0}, [](auto& dialog) { widget<QPushButton>(dialog, "replacementApply")->click(); });
    CHECK(rules->count() == 1);
    CHECK(QMetaObject::invokeMethod(&window, "clearRules", Qt::DirectConnection) && rules->count() == 0);

    // Gradients keep the spot, and the window says so before anything is applied.
    open(fade);
    edit({0}, [](auto& dialog) {
        CHECK(widget<QPushButton>(dialog, "replacementApply")->isEnabled());
        CHECK(widget<QLabel>(dialog, "replacementValidation")->text().contains("gradients"));
        capture(dialog, "spot_gradient");
        dialog.reject();
    });

    // A die-line needs a clear yes; the safe answer is the default.
    open(die);
    for (const bool yes : {false, true}) {
        bool asked = false;
        edit({0}, [&](auto& dialog) {
            QTimer::singleShot(0, &window, [&] {
                auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                CHECK(box && box->text().contains("CutContour"));
                CHECK(box->defaultButton() == box->button(QMessageBox::No));
                capture(*box, "spot_dieline");
                asked = true;
                box->button(yes ? QMessageBox::Yes : QMessageBox::No)->click();
            });
            widget<QPushButton>(dialog, "replacementApply")->click();
        });
        CHECK(asked && rules->count() == (yes ? 1 : 0));
    }
    CHECK(QMetaObject::invokeMethod(&window, "clearRules", Qt::DirectConnection));
    CHECK(waitFor([&] { return !window.engineBusyForTest(); }));
    std::printf("spot_to_cmyk_ui_test: all passed\n");
    return 0;
}
