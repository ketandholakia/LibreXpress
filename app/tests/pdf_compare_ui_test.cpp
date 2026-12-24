// View > Compare with another PDF: choosing the reference, the panel, stepping, showing the reference, saving.
#include "export_tiff_test_support.h"

#include "CompareReferenceView.h"
#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/panels/ComparePanel.h"
#include "ui/theme/ThemeManager.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>

#include <array>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct CompareTestAccess {
    static void start(MainWindow& window, const QString& path) { window.startComparison(path); }
    static bool running(const MainWindow& window) { return window.comparing_; }
    static const std::optional<pdffix::PdfCompareReport>& report(const MainWindow& window) { return window.compareReport_; }
    static CompareReferenceView* reference(const MainWindow& window) { return window.referenceView_; }
    static QString original(const MainWindow& window) { return window.knownOriginal(); }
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
using Access = CompareTestAccess;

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
    const auto directory = qEnvironmentVariable("LX_COMPARE_GRAB_DIR");
    if (directory.isEmpty()) return;
    QApplication::processEvents();
    CHECK(window.grab().save(QDir(directory).filePath(QString::fromLatin1(name) + QStringLiteral(".png"))));
}
QByteArray read(const QString& path) {
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

std::string content(const std::string& weight, const std::string& extra, bool red) {
    return std::string(red ? "/R cs 1 scn 20 20 60 40 re f\n" : "") + "/B cs 1 scn 100 20 40 40 re f\n"
           "0 0 0 1 k BT /F 14 Tf 20 160 Td (Fruit Tea) Tj ET BT /F 5 Tf 20 100 Td (Net weight " + weight + ") Tj ET\n"
           ".2 .4 .1 0 k 20 110 30 20 re f\n" + extra;
}
/** Pages 1 and 3 have differences: a digit and an ink on page 1, a dot on page 3. */
void write(const QString& path, bool changed, int pages = 3) {
    tt::MiniPdf pdf;
    const std::string resources = "/ColorSpace << /R " + tt::sepCs("Brand Red", "0 .9 .7 .1") + " /B " + tt::sepCs("Brand Blue", "1 .6 0 0") +
                                  " >> /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
    for (int i = 0; i < pages; ++i)
        pdf.page(content(changed && i == 0 ? "260 g" : "250 g", changed && i == 2 ? "0 0 0 1 k 150 150 3 3 re f\n" : "", i != 0 || !changed), resources);
    const auto bytes = QByteArray::fromStdString(pdf.build());
    QFile out(path);
    CHECK(out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size());
}
}  // namespace

int main(int argc, char** argv) {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.filePath("settings"));
    QApplication::setOrganizationName("LibreXpressTest");
    QApplication::setApplicationName("Compare");
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    ThemeManager::instance().initialize(&app);
    QLocale::setDefault(QLocale::c());

    const auto revision = dir.filePath("revision.pdf"), approved = dir.filePath("approved.pdf"), brief = dir.filePath("brief.pdf");
    write(revision, true);
    write(approved, false);
    write(brief, false, 2);
    const auto approvedBytes = read(approved), revisionBytes = read(revision);

    MainWindow window;
    window.resize(1240, 860);
    window.show();
    const auto action = [](const MainWindow& w, const char* id) {
        QAction* found = w.actionRegistry()->action(QLatin1String(id));
        CHECK(found);
        return found;
    };
    const auto ready = [](MainWindow& w, int page) {
        return waitFor([&] { return !w.engineBusyForTest() && w.currentPageIndexForTest() == page && w.objectsForTest().pageIndex == page &&
                                    !w.objectsForTest().objects.empty(); });
    };
    const auto compared = [&](MainWindow& w) { return waitFor([&] { return !Access::running(w); }); };
    auto* panel = window.findChild<ComparePanel*>();
    CHECK(panel);
    auto* dock = widget<QDockWidget>(window, "dockCompare");
    auto* tree = widget<QTreeWidget>(window, "compareTree");
    auto* view = window.pageViewForTest();
    auto* pageSpin = widget<QSpinBox>(window, "pageSpin");
    auto* show = action(window, actions::kViewShowReference);
    auto* next = action(window, actions::kViewNextDifference);
    auto* previous = action(window, actions::kViewPreviousDifference);
    CHECK(!dock->isVisible() && !show->isEnabled() && !next->isEnabled() && !previous->isEnabled());
    CHECK(panel->allowedLevels() == 2 && panel->allPages());

    // Nothing open: the command says so and nothing starts.
    action(window, actions::kViewCompare)->trigger();
    CHECK(!Access::running(window) && !dock->isVisible());
    window.openPath(revision);
    CHECK(ready(window, 0));

    // Without another candidate the file window opens at once.
    bool fileWindow = false;
    QTimer chooser;
    QObject::connect(&chooser, &QTimer::timeout, [&] {
        if (auto* files = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            fileWindow = true;
            files->selectFile(approved);
            CHECK(QMetaObject::invokeMethod(files, "accept"));
        }
    });
    chooser.start(50);
    action(window, actions::kViewCompare)->trigger();
    chooser.stop();
    CHECK(fileWindow && Access::running(window) && dock->isVisible());
    CHECK(widget<QPushButton>(window, "compareCancel")->isVisible() && !widget<QPushButton>(window, "compareAgain")->isVisible());
    CHECK(compared(window));
    CHECK(Access::report(window) && Access::report(window)->complete());
    CHECK(panel->summary() == "2 of 3 pages differ. Brand Red was removed from page 1.");
    CHECK(widget<QLabel>(window, "compareDetails")->text().startsWith("Compared at 300 ppi. Tint differences under 1.2% ink are not listed."));
    CHECK(tree->topLevelItemCount() == 3 && tree->topLevelItem(0)->text(0) == "Page 1: 2 areas differ" &&
          tree->topLevelItem(1)->text(0) == "Page 2: no differences found" && tree->topLevelItem(2)->text(0) == "Page 3: 1 area differs");
    CHECK(tree->topLevelItem(0)->isExpanded() && tree->topLevelItem(0)->child(0)->text(0) == "Ink removed: Brand Red" &&
          tree->topLevelItem(0)->child(1)->text(0).startsWith("Ink changed: Black (by up to ") && tree->topLevelItem(2)->childCount() == 0);
    CHECK(show->isEnabled() && next->isEnabled() && previous->isEnabled());
    CHECK(view->overlays().size() == 2 && view->overlays()[0].style == Qt::DashLine);
    CHECK(widget<QLabel>(window, "compareLabel")->isVisible() && widget<QLabel>(window, "compareLabel")->text() == "This PDF: revision.pdf");
    capture(window, "result");

    // Stepping goes through every page, selects the row and wraps around.
    const double fitted = view->zoom();
    auto* position = widget<QLabel>(window, "comparePosition");
    next->trigger();
    CHECK(position->text() == "1 of 3" && view->zoom() > fitted * 1.5);
    CHECK(view->overlays()[0].style == Qt::SolidLine && view->overlays()[0].label == "Difference 1" && view->overlays()[1].label.isEmpty());
    CHECK(view->visibleImageRect().contains(view->overlays()[0].rect.center()));
    CHECK(tree->currentItem() && tree->currentItem()->text(0).startsWith("1.  x "));
    capture(window, "digit");
    next->trigger();
    CHECK(position->text() == "2 of 3");
    next->trigger();
    CHECK(position->text() == "3 of 3" && ready(window, 2));
    CHECK(view->overlays().size() == 1 && view->overlays()[0].style == Qt::SolidLine && view->zoom() > fitted * 1.5);
    CHECK(view->visibleImageRect().contains(view->overlays()[0].rect.center()));
    next->trigger();
    CHECK(position->text() == "1 of 3" && ready(window, 0));
    previous->trigger();
    CHECK(position->text() == "3 of 3" && ready(window, 2));
    // A row in the list does the same; a page row only shows the page.
    tree->setCurrentItem(tree->topLevelItem(0)->child(2));
    CHECK(position->text() == "1 of 3" && ready(window, 0));
    tree->setCurrentItem(tree->topLevelItem(1));
    CHECK(ready(window, 1) && view->overlays().isEmpty());
    tree->setCurrentItem(tree->topLevelItem(0)->child(2));
    CHECK(ready(window, 0));

    // The reference: same place, same zoom, nothing of the hidden PDF can be changed.
    auto* reference = Access::reference(window);
    const auto referenceShown = [&](MainWindow& w) {
        return waitFor([&] { return Access::reference(w)->canvas() && Access::reference(w)->canvas()->isVisible() && Access::reference(w)->isIdle(); });
    };
    show->trigger();
    CHECK(show->isChecked() && referenceShown(window));
    PageView* canvas = reference->canvas();
    const auto together = [&] { return canvas->zoom() == view->zoom() && canvas->pageWidgetRect() == view->pageWidgetRect() && canvas->geometry() == view->rect(); };
    CHECK(together() && canvas->overlays().size() == 2);
    CHECK(canvas->grab().toImage() != view->grab(QRect(0, 0, 1, 1)).toImage());
    CHECK(widget<QLabel>(window, "compareReferenceLabel")->text() == "Reference: approved.pdf");
    capture(window, "reference");
    action(window, actions::kViewFit)->trigger();
    CHECK(together() && view->zoom() < fitted * 1.5);
    CHECK(waitFor([&] { return reference->isIdle(); }));
    capture(window, "reference_fit");
    const double before = view->zoom();
    canvas->zoomIn();
    CHECK(together() && view->zoom() > before);
    for (const char* id : {actions::kFileSave, actions::kEditReplaceColor, actions::kEditConvertSpots, actions::kEditTextToOutlines,
                           actions::kEditSaveReplacements, actions::kSelectSameFill, actions::kFileExportForPrint})
        CHECK(!action(window, id)->isEnabled());
    CHECK(!widget<QWidget>(window, "dockFixups")->findChild<QWidget*>("fixHairlines")->isEnabled());
    const QPoint middle = canvas->rect().center();
    QMouseEvent move(QEvent::MouseMove, middle, canvas->mapToGlobal(middle), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    CHECK(waitFor([&] { return reference->isIdle(); }));
    QApplication::sendEvent(canvas, &move);
    // Another page, and an ink that is switched off.
    pageSpin->setValue(3);
    CHECK(ready(window, 2) && referenceShown(window) && canvas->overlays().size() == 1 && together());
    show->trigger();
    CHECK(!show->isChecked() && !canvas->isVisible() && action(window, actions::kFileSave)->isEnabled() &&
          action(window, actions::kEditReplaceColor)->isEnabled() && widget<QWidget>(window, "fixHairlines")->isEnabled());
    CHECK(waitFor([&] { return reference->isIdle(); }));
    pageSpin->setValue(1);
    CHECK(ready(window, 0));

    // A coarser setting and one page only.
    widget<QComboBox>(window, "comparePages")->setCurrentIndex(1);
    widget<QComboBox>(window, "compareLevels")->setCurrentIndex(2);
    widget<QPushButton>(window, "compareAgain")->click();
    CHECK(Access::running(window) && !show->isEnabled() && compared(window));
    CHECK(Access::report(window)->pages.size() == 1 && Access::report(window)->allowedLevels == 13 && panel->summary() == "Page 1 differs. Brand Red was removed.");
    widget<QComboBox>(window, "comparePages")->setCurrentIndex(0);
    widget<QComboBox>(window, "compareLevels")->setCurrentIndex(0);

    // Cancelling, a refusal, and a reference with fewer pages.
    Access::start(window, approved);
    widget<QPushButton>(window, "compareCancel")->click();
    CHECK(compared(window) && Access::report(window));
    if (Access::report(window)->cancelled) CHECK(panel->summary().startsWith("Cancelled: "));
    Access::start(window, revision);
    CHECK(compared(window) && !Access::report(window) && panel->summary().contains("the open PDF itself") && !show->isEnabled());
    Access::start(window, brief);
    CHECK(compared(window) && panel->summary() == "2 of 3 pages differ. Brand Red was removed from page 1.");
    CHECK(tree->topLevelItem(3)->text(0) == "Page 3: only in this PDF" && tree->topLevelItem(0)->text(0).startsWith("Note: This PDF has 3 pages"));
    show->trigger();
    CHECK(referenceShown(window));
    pageSpin->setValue(3);
    CHECK(ready(window, 2) && !show->isChecked() && !canvas->isVisible());
    show->trigger();
    CHECK(!show->isChecked());
    pageSpin->setValue(1);
    CHECK(ready(window, 0));

    // Saving makes the result old, and the file as it was before is then offered first.
    Access::start(window, approved);
    CHECK(compared(window));
    InPlaceSaveTestAccess::recolour(window, {.2f, .4f, .1f, 0.f}, {.9f, 0.f, .9f, 0.f});
    auto* after = action(window, actions::kViewAfter);
    after->trigger();
    CHECK(waitFor([&] { return after->isChecked() && !window.engineBusyForTest() && window.windowTitle().contains("PREVIEW"); }));
    CHECK(waitFor([&] { return view->overlays().isEmpty(); }));  // the areas belong to the saved file
    next->trigger();
    CHECK(ready(window, 0) && waitFor([&] { return !window.engineBusyForTest() && view->overlays().size() == 2; }) &&
          !window.windowTitle().contains("PREVIEW"));
    QTimer answer;
    QObject::connect(&answer, &QTimer::timeout, [&] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
            if (box->button(QMessageBox::Save)) box->button(QMessageBox::Save)->click();
    });
    answer.start(50);
    action(window, actions::kFileSave)->trigger();
    CHECK(waitFor([&] { return !Access::original(window).isEmpty() && !window.engineBusyForTest(); }));
    answer.stop();
    CHECK(ready(window, 0) && read(revision) != revisionBytes && read(Access::original(window)) == revisionBytes);
    CHECK(panel->summary().startsWith("Out of date: ") && Access::report(window));
    capture(window, "out_of_date");

    MainWindow* second = MainWindow::createWindow(&window);
    second->show();
    second->openPath(approved);
    CHECK(ready(*second, 0));
    bool listed = false;
    QTimer::singleShot(100, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        CHECK(dialog && dialog->objectName() == "compareReferenceDialog");
        auto* list = widget<QListWidget>(*dialog, "compareReferenceList");
        CHECK(list->count() == 2 && list->currentRow() == 0 && list->item(0)->text().startsWith("revision_original.pdf\n") &&
              list->item(1)->text().startsWith("approved.pdf\nOpen in another window"));
        capture(*dialog, "choose");
        listed = true;
        widget<QPushButton>(*dialog, "compareReferenceAccept")->click();
    });
    action(window, actions::kViewCompare)->trigger();
    CHECK(listed && Access::running(window) && compared(window));
    CHECK(panel->summary() == "3 of 3 pages differ. Magenta was removed from 3 pages.");  // the recoloured rectangle, on every page

    // Saving the reference in its own window: this one lets go of the file and says that the result is old.
    Access::start(window, approved);
    CHECK(compared(window));
    show->trigger();
    CHECK(referenceShown(window));
    InPlaceSaveTestAccess::recolour(*second, {.2f, .4f, .1f, 0.f}, {.9f, 0.f, .9f, 0.f});
    answer.start(50);
    action(*second, actions::kFileSave)->trigger();
    CHECK(waitFor([&] { return !Access::original(*second).isEmpty() && !second->engineBusyForTest(); }));
    answer.stop();
    CHECK(read(approved) != approvedBytes && !show->isChecked() && !canvas->isVisible() && panel->summary().startsWith("Out of date: "));
    show->trigger();
    CHECK(!show->isChecked());  // it is not the file that was compared
    second->close();

    // Another PDF ends the comparison, also a running one; so does the button.
    Access::start(window, approved);
    window.openPath(brief);
    CHECK(ready(window, 0) && compared(window) && !Access::report(window) && !show->isEnabled() && view->overlays().isEmpty());
    CHECK(widget<QLabel>(window, "compareIntro")->isVisibleTo(panel) && !tree->isVisibleTo(panel) && !widget<QLabel>(window, "compareLabel")->isVisible());
    Access::start(window, approved);
    CHECK(compared(window) && Access::report(window));
    widget<QPushButton>(window, "compareClose")->click();
    CHECK(!Access::report(window) && !next->isEnabled());

    // Closing a window with a comparison and a visible reference.
    MainWindow* third = MainWindow::createWindow(&window);
    third->show();
    third->openPath(revision);
    CHECK(ready(*third, 0));
    Access::start(*third, approved);
    CHECK(compared(*third));
    action(*third, actions::kViewShowReference)->trigger();
    third->close();
    CHECK(waitFor([&] { return MainWindow::openWindows().size() == 1; }));
    // Nothing may keep a file: Windows would refuse to replace it. Only this window's own PDF is still open.
    for (const auto& path : {approved, revision}) {
        const bool free = waitFor([&] { return !QFile::exists(path) || QFile::rename(path, path + ".moved"); });
        if (!free) std::fprintf(stderr, "still open: %s\n", qPrintable(path));
        CHECK(free);
    }
    std::puts("ok");
    return 0;
}
