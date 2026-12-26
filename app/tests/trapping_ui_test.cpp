// UI tests for File > Trapping... and TrappingDialog (docs/prepress/TRAPPING_SPEC.md section 7).
#include "MainWindow.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/TrappingDialog.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QTableWidget>
#include <QTimer>

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

namespace {
namespace fs = std::filesystem;
using librexpress::ui::TrappingDialog;

int failures = 0;
void check(bool ok, const char* expr, int line) {
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL trapping_ui_test line %d: %s\n", line, expr);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

template <class T>
T* find(QWidget* root, const char* name) {
    auto* w = root->findChild<T*>(QString::fromLatin1(name));
    if (!w) {
        ++failures;
        std::fprintf(stderr, "FAIL trapping_ui_test: missing widget %s\n", name);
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
    QCoreApplication::setApplicationName(QStringLiteral("TrappingUiTest"));
    // 5. Real planner and writer through the dialog (generated Yellow + Cyan PDF).
    {
        const auto inFile = fs::temp_directory_path() / "tr_ui_real_in.pdf";
        const auto outFile = fs::temp_directory_path() / "tr_ui_real_out.pdf";
        std::error_code ec;
        fs::remove(inFile, ec);
        fs::remove(outFile, ec);
        const std::string pdfBytes =
            "%PDF-1.4\n"
            "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
            "2 0 obj << /Type /Pages /Kids [3 0 R] /Count 1 >> endobj\n"
            "3 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 140 100] /Contents 4 0 R >> endobj\n"
            "4 0 obj << /Length 55 >> stream\n0 0 1 0 k 15 15 55 70 re f 1 0 0 0 k 70 15 55 70 re f\nendstream endobj\n"
            "trailer << /Root 1 0 R >>\n%%EOF\n";
        std::ofstream(inFile, std::ios::binary) << pdfBytes;
        const std::string inPath = inFile.u8string();
        TrappingDialog::Source src;
        src.pagePt = {140, 100};
        src.inks = {{pdffix::kInkCyan, "", {}}, {pdffix::kInkYellow, "", {}}};
        TrappingDialog dlg(
            src,
            [inPath](const pdffix::TrappingOptions& opts, const pdffix::CancellationToken& cancel,
                     const std::function<void(double)>& prog, pdffix::TrappingPlan* plan, std::string* err) {
                return pdffix::planTrapping(inPath, opts, cancel, prog, plan, err);
            },
            [inPath](const QString& out, const pdffix::TrappingOptions& opts, const pdffix::TrappingPlan& plan,
                     const pdffix::CancellationToken& cancel, const std::function<void(double)>& prog, std::string* err) {
                return pdffix::writeTrapping(inPath, out.toUtf8().toStdString(), opts, plan, nullptr, cancel, prog, nullptr, err);
            },
            [&](const pdffix::TrappingOptions&) { return QString::fromStdString(outFile.u8string()); });
        dlg.show();
        auto* createBtn = find<QPushButton>(&dlg, "trCreate");
        auto* pairs = find<QTableWidget>(&dlg, "trPairsTable");
        CHECK(waitFor([&] { return createBtn->isEnabled() && pairs->rowCount() == 1; }, 15000));
        createBtn->click();
        CHECK(waitFor([&] { return !dlg.isVisible(); }, 20000));
        CHECK(fs::exists(outFile));
        CHECK(pdffix::isPageMarkedTrapped(outFile.u8string(), 0));
        fs::remove(inFile, ec);
        fs::remove(outFile, ec);
    }

    QSettings().clear();

    // 1. File menu contains Trapping...
    MainWindow window;
    auto* act = window.actionRegistry()->action(librexpress::ui::actions::kFileTrapping);
    CHECK(act != nullptr);
    bool inFileMenu = false;
    for (QAction* top : window.menuBar()->actions()) {
        if (top->text().contains(QStringLiteral("File"))) {
            if (QMenu* menu = top->menu()) {
                for (QAction* m : menu->actions()) {
                    if (m == act) inFileMenu = true;
                }
            }
        }
    }
    CHECK(inFileMenu);

    // 2. Dialog defaults, pair override, create file, and width persistence.
    {
        const auto outFile = fs::temp_directory_path() / "tr_ui_out.pdf";
        std::error_code ec;
        fs::remove(outFile, ec);
        TrappingDialog::Source src;
        src.pagePt = {150, 100};
        src.inks = {{pdffix::kInkCyan, "", {}}, {pdffix::kInkYellow, "", {}}, {pdffix::kInkSpot, "White", {}}};
        pdffix::TrapDirection seenOverride = pdffix::TrapDirection::Auto;
        TrappingDialog dlg(
            src,
            [&](const pdffix::TrappingOptions& opts, const pdffix::CancellationToken&,
                const std::function<void(double)>&, pdffix::TrappingPlan* p, std::string*) {
                auto it = opts.pairOverrides.find("Y|C");
                if (it != opts.pairOverrides.end()) seenOverride = it->second;
                pdffix::TrapPair pair;
                pair.key = "Y|C";
                pair.colorA.density = 0.16;
                pair.colorB.density = 0.61;
                pair.active = true;
                p->pairs.push_back(pair);
                pdffix::TrapStrip st;
                st.pairKey = "Y|C";
                st.inkIndex = 1;
                st.tint = 255;
                p->strips.push_back(st);
                return true;
            },
            [](const QString& out, const pdffix::TrappingOptions&, const pdffix::TrappingPlan&,
               const pdffix::CancellationToken&, const std::function<void(double)>&, std::string*) {
                std::ofstream(out.toUtf8().toStdString()) << "stub";
                return true;
            },
            [&](const pdffix::TrappingOptions&) { return QString::fromStdString(outFile.u8string()); });
        dlg.show();
        QApplication::processEvents();

        auto* width = find<QDoubleSpinBox>(&dlg, "trWidth");
        auto* inkList = find<QListWidget>(&dlg, "trInkList");
        auto* pairs = find<QTableWidget>(&dlg, "trPairsTable");
        auto* createBtn = find<QPushButton>(&dlg, "trCreate");
        CHECK(width && std::abs(width->value() - 0.15) < 1e-6);
        CHECK(inkList && inkList->count() == 3);
        CHECK(inkList->item(2)->checkState() == Qt::Unchecked);  // White auto-excluded
        CHECK(waitFor([&] { return createBtn->isEnabled() && pairs->rowCount() == 1; }));

        auto* dirCombo = find<QComboBox>(&dlg, "trPairDir0");
        auto* summary = find<QLabel>(&dlg, "trSummary");
        CHECK(dirCombo != nullptr);
        if (dirCombo) dirCombo->setCurrentIndex(2);  // B -> A
        CHECK(waitFor([&] { return seenOverride == pdffix::TrapDirection::BToA; }));
        // Verify ink name/percentage in table, active pair count, and NO horizontal scroll cutoff on Direction column.
        CHECK(pairs->item(0, 0) && !pairs->item(0, 0)->text().contains(QStringLiteral("ND ")));
        CHECK(summary && summary->text().contains(QStringLiteral("Active traps: 1")));
        QApplication::processEvents();
        if (pairs->horizontalScrollBar()->maximum() > 0)
            std::fprintf(stderr, "  R2-2 pairsTable horizontal scrollbar max=%d (expected 0)\n",
                         pairs->horizontalScrollBar()->maximum());
        CHECK(pairs->horizontalScrollBar()->maximum() == 0);

        width->setValue(0.20);
        CHECK(waitFor([&] { return createBtn->isEnabled(); }));
        createBtn->click();
        CHECK(waitFor([&] { return !dlg.isVisible(); }));
        CHECK(fs::exists(outFile));
        fs::remove(outFile, ec);
    }

    // 3. Reopening remembers widthMm = 0.20.
    {
        TrappingDialog::Source src;
        src.pagePt = {150, 100};
        TrappingDialog dlg(src, nullptr, nullptr, nullptr);
        auto* width = find<QDoubleSpinBox>(&dlg, "trWidth");
        CHECK(width && std::abs(width->value() - 0.20) < 1e-6);
    }

    // 4. Cancelling mid-write leaves no file.
    {
        const auto cancelOut = fs::temp_directory_path() / "tr_ui_cancel.pdf";
        std::error_code ec;
        fs::remove(cancelOut, ec);
        std::atomic<bool> started{false}, sawCancel{false};
        TrappingDialog::Source src;
        src.pagePt = {150, 100};
        TrappingDialog dlg(
            src,
            [](const pdffix::TrappingOptions&, const pdffix::CancellationToken&,
               const std::function<void(double)>&, pdffix::TrappingPlan* p, std::string*) {
                pdffix::TrapStrip st; st.inkIndex = 0; st.tint = 255;
                p->strips.push_back(st);
                return true;
            },
            [&](const QString& out, const pdffix::TrappingOptions&, const pdffix::TrappingPlan&,
                const pdffix::CancellationToken& cancel, const std::function<void(double)>&, std::string* err) {
                started.store(true);
                for (int i = 0; i < 100; ++i) {
                    if (cancel.isCancellationRequested()) {
                        sawCancel.store(true);
                        if (err) *err = "Operation cancelled.";
                        return false;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                }
                std::ofstream(out.toUtf8().toStdString()) << "bad";
                return true;
            },
            [&](const pdffix::TrappingOptions&) { return QString::fromStdString(cancelOut.u8string()); });
        dlg.show();
        auto* createBtn = find<QPushButton>(&dlg, "trCreate");
        CHECK(waitFor([&] { return createBtn->isEnabled(); }));
        createBtn->click();
        CHECK(waitFor([&] { return started.load(); }));
        dlg.reject();
        CHECK(waitFor([&] { return !dlg.isVisible(); }));
        CHECK(sawCancel.load());
        CHECK(!fs::exists(cancelOut));
    }

    // 5. Real planner and writer through the dialog (generated Yellow + Cyan PDF).
    {
        const auto inFile = fs::temp_directory_path() / "tr_ui_real_in.pdf";
        const auto outFile = fs::temp_directory_path() / "tr_ui_real_out.pdf";
        std::error_code ec;
        fs::remove(inFile, ec);
        fs::remove(outFile, ec);
        const std::string pdfBytes =
            "%PDF-1.4\n"
            "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
            "2 0 obj << /Type /Pages /Kids [3 0 R] /Count 1 >> endobj\n"
            "3 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 140 100] /Contents 4 0 R >> endobj\n"
            "4 0 obj << /Length 55 >> stream\n0 0 1 0 k 15 15 55 70 re f 1 0 0 0 k 70 15 55 70 re f\nendstream endobj\n"
            "trailer << /Root 1 0 R >>\n%%EOF\n";
        std::ofstream(inFile, std::ios::binary) << pdfBytes;
        const std::string inPath = inFile.u8string();
        TrappingDialog::Source src;
        src.pagePt = {140, 100};
        src.inks = {{pdffix::kInkCyan, "", {}}, {pdffix::kInkYellow, "", {}}};
        TrappingDialog dlg(
            src,
            [inPath](const pdffix::TrappingOptions& opts, const pdffix::CancellationToken& cancel,
                     const std::function<void(double)>& prog, pdffix::TrappingPlan* plan, std::string* err) {
                return pdffix::planTrapping(inPath, opts, cancel, prog, plan, err);
            },
            [inPath](const QString& out, const pdffix::TrappingOptions& opts, const pdffix::TrappingPlan& plan,
                     const pdffix::CancellationToken& cancel, const std::function<void(double)>& prog, std::string* err) {
                return pdffix::writeTrapping(inPath, out.toUtf8().toStdString(), opts, plan, nullptr, cancel, prog, nullptr, err);
            },
            [&](const pdffix::TrappingOptions&) { return QString::fromStdString(outFile.u8string()); });
        dlg.show();
        auto* createBtn = find<QPushButton>(&dlg, "trCreate");
        auto* pairs = find<QTableWidget>(&dlg, "trPairsTable");
        CHECK(waitFor([&] { return createBtn->isEnabled() && pairs->rowCount() == 1; }, 15000));
        createBtn->click();
        CHECK(waitFor([&] { return !dlg.isVisible(); }, 20000));
        CHECK(fs::exists(outFile));
        CHECK(pdffix::isPageMarkedTrapped(outFile.u8string(), 0));
        fs::remove(inFile, ec);
        fs::remove(outFile, ec);
    }

    QSettings().clear();
    std::printf(failures ? "%d checks failed\n" : "All trapping UI checks passed\n", failures);
    return failures ? 1 : 0;
}
