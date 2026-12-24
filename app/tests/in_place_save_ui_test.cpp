// File > Save: the open PDF gets the pending changes, the original is kept, and nothing is lost when
// the save cannot go through.

#include "export_tiff_test_support.h"
#include "ImageInventoryController.h"
#include "MainWindow.h"
#include "ui/actions/ActionRegistry.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

#define CHECK(x)                                                                          \
    do {                                                                                  \
        if (!(x)) {                                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);             \
            std::exit(1);                                                                 \
        }                                                                                 \
    } while (0)

namespace acts = librexpress::ui::actions;

struct InPlaceSaveTestAccess {
    static bool idle(const MainWindow& w) {
        return !w.busy_ && !w.replaceBusy_ && !w.fixupBusy_ && !w.inPlaceSaving_ && !w.previewRunning_;
    }
    static size_t rules(const MainWindow& w) { return w.rules_.size(); }
    static bool pending(const MainWindow& w) { return w.hasPendingChanges(); }
    static void clearRules(MainWindow& w) { w.rules_.clear(); w.refreshRuleList(); }
    static void tickDielines(MainWindow& w, bool on) {
        auto checks = w.fixupsPanel_->fixupChecks();
        checks.dielines = on;
        w.fixupsPanel_->setFixupChecks(checks);
    }
    static void clearFixups(MainWindow& w) { w.fixupsPanel_->setFixupChecks({}); }
    static float ink(const MainWindow& w, int kind) {
        for (const auto& plane : w.page_.planes)
            if (plane.kind == kind) return plane.coveragePercent / 100.0f;
        return -1.0f;
    }
    /** "This CMYK fill becomes that one", through the same path as the replacement dialog. */
    static void recolour(MainWindow& w, float c, float m, float newC, float newM) {
        pdffix::ReplaceRule rule;
        rule.deviceCmykOnly = true;
        rule.source.kind = pdffix::ColorSpaceKind::Cmyk;
        rule.source.present = true;
        rule.source.comps = {c, m, 0.f, 0.f};
        rule.cmyk[0] = newC;
        rule.cmyk[1] = newM;
        w.addRule(rule);
    }
    static void slowSave(MainWindow& w, std::atomic<bool>* go) {
        MainWindow::InPlaceJob job;
        job.changes << QStringLiteral("test");
        job.write = [go](const std::string&, const QString&, const pdffix::CancellationToken&) {
            while (!*go) Sleep(5);
            MainWindow::InPlaceResult result;
            result.error = "There is not enough space on the disk.";
            return result;
        };
        w.startInPlaceSave(std::move(job));
    }
    static void goToPage(MainWindow& w, int page) { w.pageSpin_->setValue(page + 1); }
    static void textToOutlines(MainWindow& w) { w.convertTextToOutlines(); }
    static void editBoxes(MainWindow& w) { w.editPageBoxes(); }
    static bool hasTrim(const MainWindow& w) { return w.geometry_.hasTrim; }
    static bool showsAfter(const MainWindow& w) { return w.showingPreview_ && w.havePage_ && !w.busy_; }
    static int objectCount(const MainWindow& w, pdffix::ObjKind kind) {
        int n = 0;
        for (const auto& o : w.objects_.objects) n += o.kind == kind;
        return n;
    }
};
using A = InPlaceSaveTestAccess;

static bool waitFor(const std::function<bool()>& done, int timeoutMs = 30000) {
    QElapsedTimer t;
    t.start();
    while (!done()) {
        if (t.elapsed() > timeoutMs) return false;
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return true;
}
static QByteArray read(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
static void write(const QString& path, const QByteArray& data) {
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly) && f.write(data) == data.size());
}

/** Clicks through message boxes as they come and keeps their texts. */
struct Answers {
    QStringList texts;
    QTimer timer;
    QMessageBox::StandardButton yes = QMessageBox::Yes;
    bool cancelSave = false;
    Answers() {
        QObject::connect(&timer, &QTimer::timeout, [this] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) return;
            texts << box->text();
            QAbstractButton* button = cancelSave ? box->button(QMessageBox::Cancel) : box->button(QMessageBox::Save);
            if (!button) button = box->button(yes);
            if (!button) button = box->button(QMessageBox::Ok);
            CHECK(button);
            button->click();
        });
        timer.start(10);
    }
    QString take() { const QString all = texts.join('|'); texts.clear(); return all; }
};

static QStringList filesIn(const QString& dir) {
    return QDir(dir).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);
}

int main(int argc, char** argv) {
    QTemporaryDir settings, dir;
    CHECK(settings.isValid() && dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QApplication app(argc, argv);

    const QString label = dir.filePath(QStringLiteral("label.pdf"));
    const QString kept = dir.filePath(QStringLiteral("label_original.pdf"));
    tt::MiniPdf pdf;
    pdf.page("0.2 0 0 0 k 0 0 200 200 re f\n");
    pdf.page("0.5 0 0 0 k 0 0 200 200 re f\n");
    const QByteArray original = QByteArray::fromStdString(pdf.build());
    write(label, original);

    Answers answers;
    MainWindow w;
    w.show();
    A::clearFixups(w);
    const auto save = [&] {
        w.actionRegistry()->action(QString::fromLatin1(acts::kFileSave))->trigger();
        CHECK(waitFor([&] { return A::idle(w); }));
    };
    const auto open = [&](const QString& path) {
        w.openPath(path);
        CHECK(waitFor([&] { return A::idle(w); }));
    };

    // Nothing pending: nothing is written.
    open(label);
    save();
    CHECK(read(label) == original && filesIn(dir.path()) == QStringList{QStringLiteral("label.pdf")});

    // Saying no at the question changes nothing.
    A::recolour(w, 0.5f, 0.f, 0.f, 0.8f);
    CHECK(A::rules(w) == 1);
    answers.cancelSave = true;
    save();
    answers.cancelSave = false;
    CHECK(answers.take().contains(QStringLiteral("label_original.pdf")));
    CHECK(read(label) == original && filesIn(dir.path()).size() == 1 && A::rules(w) == 1);

    // Save: same name, same page, new content; the original is byte for byte in the backup.
    A::goToPage(w, 1);
    CHECK(waitFor([&] { return A::idle(w); }));
    CHECK(std::abs(A::ink(w, pdffix::kInkCyan) - 0.5f) < 0.02f);
    save();
    answers.take();
    CHECK(read(label) != original && read(kept) == original);
    CHECK((filesIn(dir.path()) == QStringList{QStringLiteral("label.pdf"), QStringLiteral("label_original.pdf")}));
    CHECK(A::rules(w) == 0 && !A::pending(w) && w.currentPageIndexForTest() == 1);
    CHECK(std::abs(A::ink(w, pdffix::kInkMagenta) - 0.8f) < 0.02f && A::ink(w, pdffix::kInkCyan) < 0.02f);

    // Later saves do not ask again and leave the backup alone, also after opening the file again.
    A::recolour(w, 0.f, 0.8f, 0.3f, 0.f);
    save();
    CHECK(answers.take().isEmpty());
    open(label);
    A::recolour(w, 0.2f, 0.f, 0.f, 0.6f);
    save();
    CHECK(answers.take().isEmpty());
    CHECK(std::abs(A::ink(w, pdffix::kInkMagenta) - 0.6f) < 0.02f);
    CHECK(read(kept) == original && filesIn(dir.path()).size() == 2);

    // Saving from the After view: the file gets what that view showed.
    A::recolour(w, 0.f, 0.6f, 0.4f, 0.f);
    w.actionRegistry()->action(QString::fromLatin1(acts::kViewAfter))->trigger();
    CHECK(waitFor([&] { return A::idle(w) && A::showsAfter(w); }));
    const float shown = A::ink(w, pdffix::kInkCyan);
    CHECK(std::abs(shown - 0.4f) < 0.02f);
    save();
    CHECK(answers.take().isEmpty() && !A::showsAfter(w) && A::rules(w) == 0);
    CHECK(std::abs(A::ink(w, pdffix::kInkCyan) - shown) < 0.005f);
    CHECK(read(kept) == original && filesIn(dir.path()).size() == 2);

    // A new version of the job under the same name gets its own backup, not the old one.
    write(label, original + "\n% new version\n");
    const QByteArray newVersion = read(label);
    open(label);
    A::recolour(w, 0.2f, 0.f, 0.f, 0.6f);
    save();
    CHECK(answers.take().contains(QStringLiteral("label_original-2.pdf")));
    CHECK(read(kept) == original && read(dir.filePath(QStringLiteral("label_original-2.pdf"))) == newVersion);

    // Open in another program: the file and the edits stay, and the window goes on working.
    const QByteArray current = read(label);
    const QStringList files = filesIn(dir.path());
    A::recolour(w, 0.5f, 0.f, 0.f, 0.8f);
    HANDLE lock = CreateFileW(reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(label).utf16()), GENERIC_READ,
                              FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    save();
    CloseHandle(lock);
    CHECK(answers.take().contains(QStringLiteral("open in another program")));
    CHECK(read(label) == current && filesIn(dir.path()) == files && A::rules(w) == 1);
    A::goToPage(w, 1);
    CHECK(waitFor([&] { return A::idle(w); }));
    CHECK(std::abs(A::ink(w, pdffix::kInkCyan) - 0.5f) < 0.02f);

    // Read-only, then changed by another program: refused before anything is written.
    CHECK(QFile::setPermissions(label, QFile::ReadOwner | QFile::ReadUser));
    save();
    CHECK(answers.take().contains(QStringLiteral("read-only")));
    CHECK(QFile::setPermissions(label, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser));
    write(label, current + "\n% changed elsewhere\n");
    save();
    CHECK(answers.take().contains(QStringLiteral("changed by another program")));
    CHECK(read(label) == current + "\n% changed elsewhere\n" && filesIn(dir.path()) == files);

    // While a save runs its window does not close; a failed write leaves the file alone.
    open(label);
    const QByteArray beforeFailure = read(label);
    std::atomic<bool> go{false};
    A::slowSave(w, &go);
    CHECK(!w.close() && w.isVisible());
    go = true;
    CHECK(waitFor([&] { return A::idle(w); }));
    CHECK(answers.take().contains(QStringLiteral("not enough space")));
    CHECK(read(label) == beforeFailure && filesIn(dir.path()) == files);

    // Ticked fix-ups are saved together with the replacements, and count as done afterwards.
    const QString die = dir.filePath(QStringLiteral("die.pdf"));
    CHECK(QFile::copy(QStringLiteral(PDFFIX_TESTDATA_DIR "/dieline_no_overprint.pdf"), die));
    const QByteArray dieOriginal = read(die);
    open(die);
    A::tickDielines(w, true);
    CHECK(A::pending(w));
    save();
    CHECK(answers.take().contains(QStringLiteral("die-line")));
    CHECK(read(die) != dieOriginal && read(dir.filePath(QStringLiteral("die_original.pdf"))) == dieOriginal);
    CHECK(!A::pending(w));
    const QByteArray dieSaved = read(die);
    save();
    CHECK(read(die) == dieSaved && answers.take().isEmpty());
    A::tickDielines(w, false);
    A::tickDielines(w, true);
    CHECK(A::pending(w));  // ticked again by hand: may be saved again
    A::clearFixups(w);

    // Text to outlines and page boxes update the file as well, and keep waiting replacements.
    const QString text = dir.filePath(QStringLiteral("text.pdf"));
    CHECK(QFile::copy(QStringLiteral(PDFFIX_TESTDATA_DIR "/black_text_knockout.pdf"), text));
    const QByteArray textOriginal = read(text);
    open(text);
    CHECK(A::objectCount(w, pdffix::ObjKind::Text) > 0);
    A::recolour(w, 0.11f, 0.22f, 0.f, 0.f);
    const auto acceptDialog = [](const std::function<void(QDialog*)>& prepare, QDialogButtonBox::StandardButton button) {
        QTimer::singleShot(100, [=] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            CHECK(dialog && !qobject_cast<QMessageBox*>(dialog));
            auto* update = dialog->findChild<QRadioButton*>(QStringLiteral("updateThisFile"));
            CHECK(update && !update->isChecked());  // a copy unless asked otherwise
            update->setChecked(true);
            prepare(dialog);
            dialog->findChild<QDialogButtonBox*>()->button(button)->click();
        });
    };
    acceptDialog([](QDialog* d) {
        for (QCheckBox* box : d->findChildren<QCheckBox*>()) box->setChecked(true);
    }, QDialogButtonBox::Ok);
    A::textToOutlines(w);
    CHECK(waitFor([&] { return A::idle(w); }));
    const QString said = answers.take();
    if (read(text) == textOriginal) std::fprintf(stderr, "outlines said: %s\n", qPrintable(said));
    CHECK(read(text) != textOriginal && read(dir.filePath(QStringLiteral("text_original.pdf"))) == textOriginal);
    CHECK(A::objectCount(w, pdffix::ObjKind::Text) == 0 && A::rules(w) == 1);

    open(label);
    CHECK(!A::hasTrim(w));
    acceptDialog([](QDialog* d) {
        for (QCheckBox* box : d->findChildren<QCheckBox*>()) box->setChecked(box->text() == QStringLiteral("TrimBox"));
    }, QDialogButtonBox::Save);
    A::editBoxes(w);
    CHECK(waitFor([&] { return A::idle(w); }));
    CHECK(A::hasTrim(w));
    for (const QString& name : filesIn(dir.path())) CHECK(!name.startsWith(QStringLiteral(".librexpress")));

    A::clearRules(w);
    std::printf("in_place_save_ui_test: all passed\n");
    return 0;
}
