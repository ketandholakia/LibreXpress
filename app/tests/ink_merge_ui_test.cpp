// Separations > Merge into another ink: the menu, the window, the pending change, After and Save.
#include "export_tiff_test_support.h"
#include "InkMerge.h"
#include "MainWindow.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/MergeInkDialog.h"
#include "ui/theme/ThemeManager.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>

#include <array>
#include <functional>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct InPlaceSaveTestAccess {
    /** "This CMYK fill becomes that one", through the same path as the replacement window. */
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
using Names = std::vector<std::string>;

template <class T> T* widget(QWidget& parent, const char* name) {
    auto* result = parent.findChild<T*>(QString::fromLatin1(name));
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
    const auto directory = qEnvironmentVariable("LX_MERGE_GRAB_DIR");
    if (directory.isEmpty()) return;
    QApplication::processEvents();
    CHECK(window.grab().save(QDir(directory).filePath(QString::fromLatin1(name) + QStringLiteral(".png"))));
}

QByteArray read(const QString& path) {
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

/** An ink the preflight profile calls a die-line, next to a normal one. */
void writeDieline(const QString& path) {
    tt::MiniPdf pdf;
    pdf.page("/D cs 1 scn 10 10 60 60 re f /R cs 1 scn 100 10 60 60 re f",
             "/ColorSpace << /D " + tt::sepCs("CutContour", "0 1 0 0") + " /R " + tt::sepCs("Brand Red", "0 .9 .7 .1") + " >>");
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
    QApplication::setApplicationName("MergeInk");
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    ThemeManager::instance().initialize(&app);
    QLocale::setDefault(QLocale::c());

    const auto fixture = [](const char* name) {
        return QStringLiteral(PDFFIX_TESTDATA_DIR "/ink_merge/") + QString::fromLatin1(name);
    };
    const auto mixes = dir.filePath("mixes.pdf"), overlap = dir.filePath("overlap.pdf"), plain = dir.filePath("plain.pdf"),
               die = dir.filePath("die.pdf");
    CHECK(QFile::copy(fixture("mix_table.pdf"), mixes) && QFile::copy(fixture("overlap_half_overprint.pdf"), overlap) &&
          QFile::copy(fixture("plain.pdf"), plain));
    writeDieline(die);
    const auto original = read(mixes);

    MainWindow window;
    window.resize(1140, 820);
    window.show();
    auto* tree = widget<QTreeWidget>(window, "separationsTree");
    auto* rules = widget<QListWidget>(window, "rulesList");
    auto* after = window.actionRegistry()->action(actions::kViewAfter);
    const auto row = [&](const QString& ink) -> QTreeWidgetItem* {
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
            if (tree->topLevelItem(i)->text(0) == ink) return tree->topLevelItem(i);
        return nullptr;
    };
    const auto open = [&](const QString& path) {
        window.openPath(path);
        CHECK(waitFor([&] { return !window.engineBusyForTest() && window.objectsForTest().objects.size() >= 2 &&
                                   window.windowTitle().startsWith(QFileInfo(path).fileName()); }));
    };
    /** Opens the ink's menu and chooses the command. Without `check`, no window may follow. */
    const auto merge = [&](const QString& ink, bool keyboard, const std::function<void(MergeInkDialog&)>& check) {
        auto* item = row(ink);
        CHECK(item);
        bool menuSeen = false, dialogSeen = false;
        QTimer::singleShot(0, &window, [&] {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!menu) return;
            CHECK(menu->actions().size() == 1 && menu->actions()[0]->text().remove('&') == QStringLiteral("Merge into another ink…"));
            menuSeen = true;
            QTimer::singleShot(0, &window, [&] {
                auto* dialog = qobject_cast<MergeInkDialog*>(QApplication::activeModalWidget());
                if (!dialog) return;
                CHECK(check);
                dialogSeen = true;
                check(*dialog);
            });
            menu->setActiveAction(menu->actions()[0]);
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QApplication::sendEvent(menu, &enter);
        });
        const auto centre = tree->visualItemRect(item).center();
        if (keyboard) {
            tree->setCurrentItem(item);
            QContextMenuEvent event(QContextMenuEvent::Keyboard, QPoint(1, 1), tree->mapToGlobal(QPoint(1, 1)));
            QApplication::sendEvent(tree, &event);
        } else {
            QContextMenuEvent event(QContextMenuEvent::Mouse, centre, tree->viewport()->mapToGlobal(centre));
            QApplication::sendEvent(tree->viewport(), &event);
        }
        QApplication::processEvents();
        CHECK(dialogSeen == static_cast<bool>(check));
        return menuSeen;
    };

    // Only spot inks have the command.
    open(mixes);
    CHECK(row("Cyan") && !merge("Cyan", false, {}) && !merge("Black", true, {}));

    // With several inks to choose from, nothing is chosen in advance; every choice is checked.
    CHECK(merge("Brand Red", true, [&](MergeInkDialog& dialog) {
        auto* target = widget<QComboBox>(dialog, "mergeInkTarget");
        auto* apply = widget<QPushButton>(dialog, "mergeInkApply");
        auto* status = widget<QLabel>(dialog, "mergeInkStatus");
        CHECK(target->count() == 3 && target->currentIndex() == -1 && !apply->isEnabled());
        CHECK(target->findText("Brand Red") < 0 && target->findText("PANTONE 485 C") >= 0);
        CHECK(!target->accessibleName().isEmpty() && !apply->accessibleName().isEmpty());
        CHECK(!widget<QListWidget>(dialog, "mergeInkBlockers")->accessibleName().isEmpty());
        CHECK(!widget<QLabel>(dialog, "mergeInkSourceSwatch")->pixmap().isNull() && !target->itemIcon(0).isNull());
        CHECK(target->focusPolicy() & Qt::TabFocus && apply->focusPolicy() & Qt::TabFocus && dialog.focusWidget() == target);
        capture(dialog, "merge_open");
        target->setCurrentText("Gold");  // replaced before its check is finished
        target->setCurrentText("PANTONE 485 C");
        CHECK(!apply->isEnabled() && status->text().contains("Checking"));
        CHECK(widget<QLabel>(dialog, "mergeInkSentence")->text() ==
              "Every Brand Red object on all pages will print in PANTONE 485 C at the same tint. Brand Red will be removed.");
        CHECK(waitFor([&] { return apply->isEnabled(); }));
        CHECK(!status->text().contains("plain") && status->text().contains("12 mixed"));
        CHECK(!widget<QListWidget>(dialog, "mergeInkBlockers")->isVisible());
        capture(dialog, "merge_ready");
        dialog.reject();
    }));
    CHECK(rules->count() == 0 && !after->isEnabled());

    // Closing the window while it is still checking must not leave anything behind.
    CHECK(merge("Brand Red", false, [&](MergeInkDialog& dialog) {
        widget<QComboBox>(dialog, "mergeInkTarget")->setCurrentText("PANTONE 485 C");
        dialog.reject();
    }));

    const auto accept = [&](const QString& ink, const QString& target) {
        CHECK(merge(ink, false, [&](MergeInkDialog& dialog) {
            widget<QComboBox>(dialog, "mergeInkTarget")->setCurrentText(target);
            auto* apply = widget<QPushButton>(dialog, "mergeInkApply");
            CHECK(waitFor([&] { return apply->isEnabled(); }));
            apply->click();
        }));
    };
    accept("Brand Red", "PANTONE 485 C");
    CHECK(rules->count() == 1 && after->isEnabled());
    CHECK(rules->item(0)->text() == "Merge \"Brand Red\" into \"PANTONE 485 C\" (all pages)");

    // Both inks are taken now; a second source for the same target is fine.
    CHECK(merge("Brand Red", false, {}) && merge("PANTONE 485 C", false, {}));
    CHECK(merge("Gold", false, [&](MergeInkDialog& dialog) {
        CHECK(widget<QComboBox>(dialog, "mergeInkTarget")->findText("Brand Red") < 0);
        dialog.reject();
    }));
    accept("Gold", "PANTONE 485 C");
    CHECK(rules->count() == 2);

    // After shows the merged plates; Before still has the original.
    const auto fill = [&](size_t i) { return window.objectsForTest().objects[i].fill; };
    after->trigger();
    CHECK(waitFor([&] { return !window.engineBusyForTest() && window.windowTitle().contains("PREVIEW") &&
                               window.objectsForTest().objects.size() == 12 && !row("Brand Red"); }));
    CHECK(!row("Gold") && row("PANTONE 485 C") && row("Brand Blue"));
    CHECK(waitFor([&] { return fill(5).colorants == Names{"PANTONE 485 C"}; }));
    CHECK(std::fabs(fill(5).comps[0] - .65f) < 1e-4f && std::fabs(fill(11).comps[0] - .875f) < 1e-4f);
    capture(window, "merge_after");
    window.actionRegistry()->action(actions::kViewBefore)->trigger();
    CHECK(waitFor([&] { return !window.engineBusyForTest() && row("Brand Red") && fill(5).colorants.size() == 2; }));

    // A pending merge can be removed one by one or with the rest.
    rules->setCurrentRow(0);  // sorted by the ink that goes away: Brand Red, Gold
    CHECK(QMetaObject::invokeMethod(&window, "removeSelectedRule", Qt::DirectConnection));
    CHECK(rules->count() == 1 && rules->item(0)->text().contains("Gold"));
    CHECK(QMetaObject::invokeMethod(&window, "clearRules", Qt::DirectConnection));
    CHECK(rules->count() == 0 && !after->isEnabled());

    // Save puts the merge in the open PDF, names it in the question and keeps the original.
    accept("Brand Red", "PANTONE 485 C");
    QStringList questions;
    QTimer answers;
    QObject::connect(&answers, &QTimer::timeout, [&] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box) return;
        questions << box->text();
        box->button(box->button(QMessageBox::Save) ? QMessageBox::Save : QMessageBox::Ok)->click();
    });
    answers.start(10);
    window.actionRegistry()->action(actions::kFileSave)->trigger();
    CHECK(waitFor([&] { return read(mixes) != original && rules->count() == 0 && !window.engineBusyForTest() &&
                               window.objectsForTest().objects.size() == 12 && !row("Brand Red"); }));
    answers.stop();
    CHECK(questions.size() == 1 && questions[0].contains("Merge \"Brand Red\" into \"PANTONE 485 C\""));
    CHECK(fill(4).colorants == (Names{"PANTONE 485 C", "Brand Blue"}) && std::fabs(fill(4).comps[0] - .65f) < 1e-4f);
    CHECK(read(dir.filePath("mixes_original.pdf")) == original);
    pdffix::InkMergeReport again;
    std::string error;
    CHECK(pdffix::previewInkMerge(mixes.toStdString(), {{{"Brand Red", "PANTONE 485 C"}}}, &again, &error));
    CHECK(!again.blockers.empty());

    // Saving a copy: the merge alone, then together with a colour replacement. The open PDF stays as it is.
    open(plain);
    const auto before = read(plain);
    accept("Brand Red", "PANTONE 485 C");
    for (const bool recoloured : {false, true}) {
        if (recoloured) {
            InPlaceSaveTestAccess::recolour(window, {.1f, .2f, .3f, .4f}, {0, 0, 0, 1});
            CHECK(rules->count() == 2 && rules->item(1)->text().startsWith("Merge"));
            after->trigger();  // both at once
            CHECK(waitFor([&] { return !window.engineBusyForTest() && window.windowTitle().contains("PREVIEW") &&
                                       fill(5).comps == std::vector<float>{0, 0, 0, 1}; }));
            CHECK(fill(1).colorants == Names{"PANTONE 485 C"} && !row("Brand Red"));
            window.actionRegistry()->action(actions::kViewBefore)->trigger();
            CHECK(waitFor([&] { return !window.engineBusyForTest() && row("Brand Red"); }));
        }
        const auto copy = dir.filePath(recoloured ? "copy2.pdf" : "copy1.pdf");
        QString finished;
        QTimer driver;
        QObject::connect(&driver, &QTimer::timeout, [&] {
            if (auto* files = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                files->selectFile(copy);
                CHECK(QMetaObject::invokeMethod(files, "accept"));
            } else if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                finished = box->text();
                CHECK(box->button(QMessageBox::No));
                box->button(QMessageBox::No)->click();
            }
        });
        driver.start(20);
        CHECK(QMetaObject::invokeMethod(&window, "saveWithReplacements", Qt::DirectConnection));
        CHECK(waitFor([&] { return !finished.isEmpty(); }));
        driver.stop();
        CHECK(finished.startsWith("Saved and verified") && finished.contains("Merge \"Brand Red\" into \"PANTONE 485 C\""));
        CHECK(finished.contains("1 colour settings replaced") == recoloured && !finished.contains("No eligible"));
        pdffix::PdfSeparationEngine engine;
        pdffix::PageObjects found;
        CHECK(engine.loadDocument(copy.toStdString(), &error) && engine.scanObjects(0, &found, &error));
        CHECK(found.objects.size() == 6 && found.objects[1].fill.colorants == Names{"PANTONE 485 C"});
        CHECK((std::fabs(found.objects[5].fill.comps[3] - 1) < 1e-4f) == recoloured);
        CHECK(read(plain) == before && rules->count() == (recoloured ? 2 : 1));
    }
    CHECK(QMetaObject::invokeMethod(&window, "clearRules", Qt::DirectConnection));

    // Reasons against a merge are listed, and there is no way to go on.
    open(overlap);
    CHECK(merge("Brand Red", false, [&](MergeInkDialog& dialog) {
        auto* blockers = widget<QListWidget>(dialog, "mergeInkBlockers");
        CHECK(widget<QComboBox>(dialog, "mergeInkTarget")->currentText() == "PANTONE 485 C");  // the only other ink
        CHECK(waitFor([&] { return blockers->isVisible(); }));
        CHECK(blockers->count() == 1 && blockers->item(0)->text().contains(
            "Brand Red overlaps PANTONE 485 C here. Merging them would change the printed result."));
        CHECK(blockers->item(0)->text().startsWith("Page 1") && !widget<QPushButton>(dialog, "mergeInkApply")->isEnabled());
        CHECK(blockers->focusPolicy() & Qt::TabFocus);
        capture(dialog, "merge_blocked");
        dialog.reject();
    }));

    // A die-line on either side needs a clear yes; the safe answer is the default.
    open(die);
    for (const auto& ink : {QStringLiteral("CutContour"), QStringLiteral("Brand Red")})
        for (const bool yes : {false, true}) {
            bool asked = false;
            CHECK(merge(ink, false, [&](MergeInkDialog& dialog) {
                auto* apply = widget<QPushButton>(dialog, "mergeInkApply");
                CHECK(waitFor([&] { return apply->isEnabled(); }));
                QTimer::singleShot(0, &window, [&] {
                    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                    CHECK(box && box->text().contains("CutContour") && !box->text().contains("Brand Red"));
                    CHECK(box->defaultButton() == box->button(QMessageBox::No));
                    capture(*box, "merge_dieline");
                    asked = true;
                    box->button(yes ? QMessageBox::Yes : QMessageBox::No)->click();
                });
                apply->click();
            }));
            CHECK(asked && rules->count() == (yes ? 1 : 0));
            CHECK(QMetaObject::invokeMethod(&window, "clearRules", Qt::DirectConnection));
        }
    CHECK(waitFor([&] { return !window.engineBusyForTest(); }));
    std::printf("ink_merge_ui_test: all passed\n");
    return 0;
}
