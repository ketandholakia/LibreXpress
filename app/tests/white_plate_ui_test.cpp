// UI tests for File > White plate... and WhitePlateDialog (review points 1 and 9a-g).
#include "MainWindow.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/WhitePlateDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QTimer>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>

namespace {
namespace fs = std::filesystem;
using librexpress::ui::WhitePlateDialog;

int failures = 0;
void check(bool ok, const char* expr, int line) {
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL white_plate_ui_test line %d: %s\n", line, expr);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

template <class T>
T* find(QWidget* root, const char* name) {
    auto* w = root->findChild<T*>(QString::fromLatin1(name));
    if (!w) {
        ++failures;
        std::fprintf(stderr, "FAIL white_plate_ui_test: missing widget %s\n", name);
    }
    return w;
}

bool waitFor(const std::function<bool()>& done, int ms = 5000) {
    for (int i = 0; i < ms / 20; ++i) {
        QApplication::processEvents();
        if (done()) return true;
        QTimer timer;
        QEventLoop loop;
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        timer.start(20);
        loop.exec();
    }
    return done();
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("LibreXpressTest"));
    QCoreApplication::setApplicationName(QStringLiteral("WhitePlateUiTest"));
    // 4. Cancelling while the file is being written calls cancel token and leaves no file.
    {
        const auto cancelOut = fs::temp_directory_path() / "wp_ui_cancel_out.pdf";
        std::error_code ec;
        fs::remove(cancelOut, ec);
        std::atomic<bool> sawCancel{false};
        std::atomic<bool> writeStarted{false};
        WhitePlateDialog::Source src;
        src.pageIndex = 0;
        src.pagePt = {200, 150};
        WhitePlateDialog dlg(
            src,
            [](const pdffix::WhitePlateOptions&, const pdffix::CancellationToken&,
               const std::function<void(double)>&, pdffix::WhitePlatePlan* p, std::string*) {
                p->coveragePercent = 25.0;
                return true;
            },
            [&](const QString& out, const pdffix::WhitePlateOptions&, const pdffix::WhitePlatePlan&,
                const pdffix::CancellationToken& cancel, const std::function<void(double)>&, std::string* err) {
                writeStarted.store(true);
                for (int i = 0; i < 100; ++i) {
                    if (cancel.isCancellationRequested()) {
                        sawCancel.store(true);
                        if (err) *err = "Operation cancelled.";
                        return false;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                }
                std::ofstream(out.toUtf8().toStdString()) << "should-not-exist";
                return true;
            },
            [&](const pdffix::WhitePlateOptions&) {
                return QString::fromStdString(cancelOut.u8string());
            });
        dlg.show();
        QApplication::processEvents();
        auto* wField = find<QDoubleSpinBox>(&dlg, "wpLabel2");
        auto* hField = find<QDoubleSpinBox>(&dlg, "wpLabel3");
        auto* createBtn = find<QPushButton>(&dlg, "wpCreate");
        wField->setValue(50.0);
        hField->setValue(40.0);
        CHECK(waitFor([&] { return createBtn->isEnabled(); }));
        createBtn->click();
        CHECK(waitFor([&] { return writeStarted.load(); }));
        dlg.reject();
        CHECK(waitFor([&] { return !dlg.isVisible(); }));
        CHECK(sawCancel.load());
        CHECK(!fs::exists(cancelOut));
        fs::remove(cancelOut, ec);
    }

    QSettings().clear();

    // 1. Check File menu actually contains White plate... action.
    MainWindow window;
    auto* wpAction = window.actionRegistry()->action(librexpress::ui::actions::kFileWhitePlate);
    CHECK(wpAction != nullptr);
    bool inFileMenu = false;
    for (QAction* top : window.menuBar()->actions()) {
        if (top->text().contains(QStringLiteral("File"))) {
            if (QMenu* menu = top->menu()) {
                for (QAction* act : menu->actions()) {
                    if (act == wpAction) inFileMenu = true;
                }
            }
        }
    }
    CHECK(inFileMenu);

    // 2. Dialog with NO selected object and NO useful TrimBox: suggests no area and explains why.
    {
        WhitePlateDialog::Source src;
        src.pageIndex = 0;
        src.pagePt = {200, 150};
        src.inks = {{pdffix::kInkCyan, "", {}}, {pdffix::kInkSpot, "Pearl White", {}}};
        WhitePlateDialog dlg(
            src,
            [](const pdffix::WhitePlateOptions&, const pdffix::CancellationToken&,
               const std::function<void(double)>&, pdffix::WhitePlatePlan* p, std::string*) {
                p->coveragePercent = 42.5;
                p->lostParts.resize(3);
                p->suggestedBarcodeBoxes.push_back({20, 20, 80, 50});
                p->suggestedBarcodeBoxes.push_back({100, 20, 160, 50});
                return true;
            },
            [](const QString& out, const pdffix::WhitePlateOptions&, const pdffix::WhitePlatePlan&,
               const pdffix::CancellationToken&, const std::function<void(double)>&, std::string*) {
                std::ofstream(out.toUtf8().toStdString()) << "stub";
                return true;
            },
            [](const pdffix::WhitePlateOptions&) {
                return QString::fromStdString((fs::temp_directory_path() / "wp_ui_out.pdf").u8string());
            });
        dlg.show();
        QApplication::processEvents();

        auto* msg = find<QLabel>(&dlg, "wpLabelMessage");
        auto* wField = find<QDoubleSpinBox>(&dlg, "wpLabel2");
        auto* hField = find<QDoubleSpinBox>(&dlg, "wpLabel3");
        auto* createBtn = find<QPushButton>(&dlg, "wpCreate");
        auto* confirmWhite = find<QCheckBox>(&dlg, "wpConfirmOtherWhite");
        CHECK(msg && !msg->text().isEmpty());
        CHECK(wField && wField->value() == 0.0);
        CHECK(hField && hField->value() == 0.0);
        CHECK(createBtn && !createBtn->isEnabled());
        // 9c: Confirm checkbox is visible when another white-named ink exists.
        CHECK(confirmWhite && confirmWhite->isVisibleTo(&dlg));

        // Type label size -> plan runs -> Create enables.
        wField->setValue(50.0);
        hField->setValue(40.0);
        CHECK(waitFor([&] { return createBtn->isEnabled(); }));

        // 9b: Confirm barcode boxes one by one; never duplicate.
        auto* addBc = find<QPushButton>(&dlg, "wpAddBarcodeBox");
        auto* boxList = find<QListWidget>(&dlg, "wpBoxList");
        auto* removeBox = find<QPushButton>(&dlg, "wpRemoveBox");
        CHECK(addBc && addBc->isEnabled() && addBc->text().contains(QStringLiteral("2 left")));

        // The settings are never cut off at the side, also with the longer button text.
        auto* scroll = find<QScrollArea>(&dlg, "wpSettingsScroll");
        CHECK(scroll && waitFor([&] {
            return scroll->viewport()->width() >= scroll->widget()->minimumSizeHint().width() &&
                   scroll->widget()->width() <= scroll->viewport()->width();
        }));

        // The summary says whether the small parts get white.
        auto* summary = find<QLabel>(&dlg, "wpSummary");
        auto* smallParts = find<QComboBox>(&dlg, "wpSmallParts");
        CHECK(summary && smallParts && summary->text().contains(QStringLiteral("without white: 3")));
        smallParts->setCurrentIndex(1);
        CHECK(waitFor([&] { return summary->text().contains(QStringLiteral("with white, not shrunk: 3")); }));
        CHECK(!summary->text().contains(QStringLiteral("without white")));
        smallParts->setCurrentIndex(0);
        CHECK(waitFor([&] { return summary->text().contains(QStringLiteral("without white: 3")); }));
        addBc->click();
        CHECK(waitFor([&] { return boxList->count() == 1 && addBc->text().contains(QStringLiteral("1 left")); }));
        addBc->click();
        CHECK(waitFor([&] { return boxList->count() == 2 && !addBc->isEnabled(); }));
        // Remove one box individually.
        boxList->setCurrentRow(0);
        removeBox->click();
        CHECK(boxList->count() == 1);

        // 9a: Type a box position/size and add it.
        auto* bx = find<QDoubleSpinBox>(&dlg, "wpBox0");
        auto* by = find<QDoubleSpinBox>(&dlg, "wpBox1");
        auto* bw = find<QDoubleSpinBox>(&dlg, "wpBox2");
        auto* bh = find<QDoubleSpinBox>(&dlg, "wpBox3");
        auto* addTyped = find<QPushButton>(&dlg, "wpAddTypedBox");
        bx->setValue(5.0); by->setValue(5.0); bw->setValue(12.0); bh->setValue(8.0);
        addTyped->click();
        CHECK(waitFor([&] { return boxList->count() == 2; }));

        // 9a: Draw a box with the mouse on the preview.
        auto* drawBtn = find<QPushButton>(&dlg, "wpDrawBox");
        auto* preview = find<QWidget>(&dlg, "wpPreview");
        CHECK(drawBtn && preview);
        drawBtn->click();
        QApplication::processEvents();
        const QPointF p0(preview->width() * 0.25, preview->height() * 0.25);
        const QPointF p1(preview->width() * 0.55, preview->height() * 0.55);
        QMouseEvent press(QEvent::MouseButtonPress, p0, preview->mapToGlobal(p0), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove, p1, preview->mapToGlobal(p1), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, p1, preview->mapToGlobal(p1), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(preview, &press);
        QApplication::sendEvent(preview, &move);
        QApplication::sendEvent(preview, &release);
        CHECK(waitFor([&] { return boxList->count() == 3 && !drawBtn->isChecked(); }));

        // Save shrink setting and verify cancel vs create.
        auto* shrink = find<QDoubleSpinBox>(&dlg, "wpShrink");
        shrink->setValue(0.25);
        CHECK(waitFor([&] { return createBtn->isEnabled(); }));
        const auto outFile = fs::temp_directory_path() / "wp_ui_out.pdf";
        std::error_code ec;
        fs::remove(outFile, ec);
        createBtn->click();
        CHECK(waitFor([&] { return !dlg.isVisible(); }));
        CHECK(fs::exists(outFile));
        fs::remove(outFile, ec);
    }

    // 3. Reopening remembers shrink=0.25, but does NOT remember label area or boxes.
    {
        WhitePlateDialog::Source src;
        src.pagePt = {200, 150};
        WhitePlateDialog dlg(src, nullptr, nullptr, nullptr);
        auto* boxList = find<QListWidget>(&dlg, "wpBoxList");
        auto* wField = find<QDoubleSpinBox>(&dlg, "wpLabel2");
        auto* shrink = find<QDoubleSpinBox>(&dlg, "wpShrink");
        CHECK(shrink && shrink->value() == 0.25);
        CHECK(boxList && boxList->count() == 0);
        CHECK(wField && wField->value() == 0.0);
    }

    // 4. Cancelling while the file is being written calls cancel token and leaves no file.
    {
        const auto cancelOut = fs::temp_directory_path() / "wp_ui_cancel_out.pdf";
        std::error_code ec;
        fs::remove(cancelOut, ec);
        std::atomic<bool> sawCancel{false};
        std::atomic<bool> writeStarted{false};
        WhitePlateDialog::Source src;
        src.pageIndex = 0;
        src.pagePt = {200, 150};
        WhitePlateDialog dlg(
            src,
            [](const pdffix::WhitePlateOptions&, const pdffix::CancellationToken&,
               const std::function<void(double)>&, pdffix::WhitePlatePlan* p, std::string*) {
                p->coveragePercent = 25.0;
                return true;
            },
            [&](const QString& out, const pdffix::WhitePlateOptions&, const pdffix::WhitePlatePlan&,
                const pdffix::CancellationToken& cancel, const std::function<void(double)>&, std::string* err) {
                writeStarted.store(true);
                for (int i = 0; i < 100; ++i) {
                    if (cancel.isCancellationRequested()) {
                        sawCancel.store(true);
                        if (err) *err = "Operation cancelled.";
                        return false;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                }
                std::ofstream(out.toUtf8().toStdString()) << "should-not-exist";
                return true;
            },
            [&](const pdffix::WhitePlateOptions&) {
                return QString::fromStdString(cancelOut.u8string());
            });
        dlg.show();
        QApplication::processEvents();
        auto* wField = find<QDoubleSpinBox>(&dlg, "wpLabel2");
        auto* hField = find<QDoubleSpinBox>(&dlg, "wpLabel3");
        auto* createBtn = find<QPushButton>(&dlg, "wpCreate");
        wField->setValue(50.0);
        hField->setValue(40.0);
        CHECK(waitFor([&] { return createBtn->isEnabled(); }));
        createBtn->click();
        CHECK(waitFor([&] { return writeStarted.load(); }));
        dlg.reject();
        CHECK(waitFor([&] { return !dlg.isVisible(); }));
        CHECK(sawCancel.load());
        CHECK(!fs::exists(cancelOut));
        fs::remove(cancelOut, ec);
    }

    QSettings().clear();
    std::printf(failures ? "%d checks failed\n" : "All white plate UI checks passed\n", failures);
    return failures ? 1 : 0;
}
