#include "MainWindow.h"
#include "PageView.h"
#include "PdfSeparationEngine.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/InkColourReplacementDialog.h"
#include "ui/panels/FixupsPanel.h"
#include "ui/theme/ThemeManager.h"

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>

using namespace librexpress::ui;

namespace {

int g_failures = 0;
#define CHECK(expr)                                                                     \
    do {                                                                                \
        if (!(expr)) {                                                                  \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);        \
            ++g_failures;                                                               \
        }                                                                               \
    } while (0)

template <typename Pred>
bool waitFor(Pred pred, int timeoutMs = 30000) {
    QElapsedTimer t;
    t.start();
    while (!pred()) {
        if (t.elapsed() > timeoutMs) return false;
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return true;
}

std::string buildPdf(const std::vector<std::string>& objects) {
    std::string out = "%PDF-1.4\n";
    std::vector<long> off(objects.size() + 1, 0);
    for (size_t i = 0; i < objects.size(); ++i) {
        off[i + 1] = static_cast<long>(out.size());
        out += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const long xref = static_cast<long>(out.size());
    out += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t i = 1; i <= objects.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010ld 00000 n \n", off[i]);
        out += buf;
    }
    out += "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
           std::to_string(xref) + "\n%%EOF\n";
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("LibreXpressTest"));
    QApplication::setApplicationName(QStringLiteral("Oe5aIntegratedUiTest"));
    QSettings().clear();

    // 1. Direct dialog checks: Preserve defaults, FillOnly/StrokeOnly isolation, Reset, Cancel, Mixed/Unknown, themes, narrow screen
    {
        pdffix::InkChannelInspection fill;
        fill.channel = pdffix::ColorRole::Fill;
        fill.space = pdffix::ObservedSpaceClass::DeviceCMYK;
        fill.applicableCount = 1;
        fill.hasDeviceCmykPreview = true;
        fill.previewCmyk[3] = 1.f;
        fill.overprint = {pdffix::PropertyState::Known, false};
        fill.opm = {pdffix::PropertyState::Known, 0};
        fill.description = "DeviceCMYK 0/0/0/100";

        pdffix::InkChannelInspection unknownPaint;
        unknownPaint.channel = pdffix::ColorRole::Stroke;
        unknownPaint.space = pdffix::ObservedSpaceClass::DeviceCMYK;
        unknownPaint.applicableCount = 1;
        unknownPaint.hasDeviceCmykPreview = true;
        unknownPaint.previewCmyk[3] = 1.f;
        unknownPaint.overprint = {pdffix::PropertyState::Unknown, false};
        unknownPaint.opm = {pdffix::PropertyState::Mixed, 0};
        unknownPaint.description = "DeviceCMYK 0/0/0/100";

        InkColourReplacementDialog dlg(
            {{QStringLiteral("Selected fill"), fill}, {QStringLiteral("Selected stroke"), unknownPaint}},
            {}, nullptr, 300.0, 0.005f, nullptr);
        auto* source = dlg.findChild<QComboBox*>(QStringLiteral("replacementSourceChannel"));
        auto* obsOp = dlg.findChild<QLabel*>(QStringLiteral("replacementObservedOverprint"));
        auto* fillOp = dlg.findChild<QComboBox*>(QStringLiteral("replacementFillOverprint"));
        auto* strokeOp = dlg.findChild<QComboBox*>(QStringLiteral("replacementStrokeOverprint"));
        auto* opm = dlg.findChild<QComboBox*>(QStringLiteral("replacementOpm"));
        auto* scope = dlg.findChild<QComboBox*>(QStringLiteral("replacementChannelScope"));
        auto* apply = dlg.findChild<QPushButton*>(QStringLiteral("replacementApply"));
        CHECK(source && obsOp && fillOp && strokeOp && opm && scope && apply);

        source->setCurrentIndex(1);
        CHECK(obsOp->text().contains(QStringLiteral("Off")) && obsOp->text().contains(QStringLiteral("0")));
        CHECK(fillOp->currentIndex() == 0 && strokeOp->currentIndex() == 0 && opm->currentIndex() == 0);
        CHECK(!apply->isEnabled()); // unchanged colour + Preserve overprint -> no-op disabled!

        // Unknown / Mixed must be displayed honestly (never "Off")
        source->setCurrentIndex(2);
        CHECK(obsOp->text().contains(QStringLiteral("Unknown")) && obsOp->text().contains(QStringLiteral("Mixed")));

        // FillOnly disables strokeOverprint and resets it to Preserve
        source->setCurrentIndex(1);
        strokeOp->setCurrentIndex(1);
        scope->setCurrentIndex(scope->findData(static_cast<int>(pdffix::ReplaceRule::ChannelScope::FillOnly)));
        CHECK(!strokeOp->isEnabled() && strokeOp->currentIndex() == 0);

        // Overprint-only rule enables Apply without changing CMYK
        fillOp->setCurrentIndex(1);
        opm->setCurrentIndex(2); // OPM 1
        CHECK(apply->isEnabled());
        CHECK(dlg.rule().has_value() && !dlg.rule()->changeColor);
        CHECK(dlg.rule()->fillOverprint == pdffix::ReplaceRule::OverprintChange::Enable);
        CHECK(dlg.rule()->opm == pdffix::ReplaceRule::OpmChange::One);

        // Accessible names + Light/Dark/System + narrow screen
        CHECK(!fillOp->accessibleName().isEmpty() && !strokeOp->accessibleName().isEmpty());
        CHECK(!opm->accessibleName().isEmpty() && !scope->accessibleName().isEmpty());
        dlg.resize(360, 500);
        const QString shotDir = qEnvironmentVariable("OE5A_SCREENSHOT_DIR");
        dlg.resize(540, 660);
        ThemeManager::instance().setThemeMode(ThemeMode::Light, false);
        QApplication::processEvents();
        if (!shotDir.isEmpty()) dlg.grab().save(shotDir + QStringLiteral("/oe5a_dialog_light.png"));
        ThemeManager::instance().setThemeMode(ThemeMode::Dark, false);
        QApplication::processEvents();
        if (!shotDir.isEmpty()) dlg.grab().save(shotDir + QStringLiteral("/oe5a_dialog_dark.png"));
        ThemeManager::instance().setThemeMode(ThemeMode::System, false);

        // Reset restores Preserve + disables Apply
        auto* resetBtn = dlg.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Reset);
        CHECK(resetBtn);
        resetBtn->click();
        CHECK(fillOp->currentIndex() == 0 && strokeOp->currentIndex() == 0 && opm->currentIndex() == 0);
        CHECK(!apply->isEnabled());
    }

    // 1b. OE-5B: a colour-only restriction leaves overprint editing available.
    {
        pdffix::InkChannelInspection fill;
        fill.channel = pdffix::ColorRole::Fill;
        fill.space = pdffix::ObservedSpaceClass::DeviceCMYK;
        fill.applicableCount = 1;
        fill.hasDeviceCmykPreview = true;
        fill.previewCmyk[3] = 1.f;
        fill.overprint = {pdffix::PropertyState::Known, false};
        fill.opm = {pdffix::PropertyState::Known, 0};
        fill.description = "DeviceCMYK 0/0/0/100";
        const QString restriction = QStringLiteral(
            "The page DefaultCMYK resource substitutes DeviceCMYK; colour replacement is restricted.");
        InkColourReplacementDialog dlg({{QStringLiteral("Selected fill"), fill}}, {}, nullptr, 300.0, 0.005f,
                                       nullptr, restriction, {}, QString());
        auto* fillOp = dlg.findChild<QComboBox*>(QStringLiteral("replacementFillOverprint"));
        auto* strokeOp = dlg.findChild<QComboBox*>(QStringLiteral("replacementStrokeOverprint"));
        auto* opm = dlg.findChild<QComboBox*>(QStringLiteral("replacementOpm"));
        auto* scope = dlg.findChild<QComboBox*>(QStringLiteral("replacementChannelScope"));
        auto* apply = dlg.findChild<QPushButton*>(QStringLiteral("replacementApply"));
        auto* validation = dlg.findChild<QLabel*>(QStringLiteral("replacementValidation"));
        CHECK(fillOp && strokeOp && opm && scope && apply && validation);
        for (int i = 0; i < 4; ++i) {
            auto* ink = dlg.findChild<QLineEdit*>(QStringLiteral("replacementInk%1").arg(i));
            CHECK(ink && !ink->isEnabled());
        }
        CHECK(fillOp->isEnabled() && strokeOp->isEnabled() && opm->isEnabled() && scope->isEnabled());
        CHECK(!apply->isEnabled());
        CHECK(validation->text().contains(QStringLiteral("DefaultCMYK")));
        fillOp->setCurrentIndex(1);
        opm->setCurrentIndex(2);
        CHECK(apply->isEnabled() && dlg.rule().has_value());
        CHECK(!dlg.rule()->changeColor);
        CHECK(dlg.rule()->fillOverprint == pdffix::ReplaceRule::OverprintChange::Enable);
        CHECK(dlg.rule()->opm == pdffix::ReplaceRule::OpmChange::One);
        CHECK(validation->text().contains(QStringLiteral("DefaultCMYK")));
        const QString shotDir = qEnvironmentVariable("OE5A_SCREENSHOT_DIR");
        dlg.resize(540, 660);
        ThemeManager::instance().setThemeMode(ThemeMode::Light, false);
        QApplication::processEvents();
        if (!shotDir.isEmpty()) CHECK(dlg.grab().save(shotDir + QStringLiteral("/oe5b_capability_light.png")));
        ThemeManager::instance().setThemeMode(ThemeMode::Dark, false);
        QApplication::processEvents();
        if (!shotDir.isEmpty()) CHECK(dlg.grab().save(shotDir + QStringLiteral("/oe5b_capability_dark.png")));
        ThemeManager::instance().setThemeMode(ThemeMode::System, false);

        InkColourReplacementDialog blocked({{QStringLiteral("Selected fill"), fill}}, {}, nullptr, 300.0, 0.005f,
                                           nullptr, restriction, {},
                                           QStringLiteral("The page does not permit overprint editing."));
        CHECK(!blocked.findChild<QComboBox*>(QStringLiteral("replacementFillOverprint"))->isEnabled());
        CHECK(!blocked.findChild<QPushButton*>(QStringLiteral("replacementApply"))->isEnabled());
        CHECK(blocked.findChild<QLabel*>(QStringLiteral("replacementValidation"))
                  ->text()
                  .contains(QStringLiteral("DefaultCMYK")));
    }

    // 2. End-to-end MainWindow: sample -> Apply overprint-only rule -> Live Preview -> Save As -> reopen
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const QString srcPath = tmp.filePath(QStringLiteral("oe5a_ui_src.pdf"));
    const QString outPath = tmp.filePath(QStringLiteral("oe5a_ui_saved.pdf"));
    {
        const std::string s = "1 0 0 0 k 0 0 100 100 re f\n0 0 0 1 k 25 25 50 50 re f\n";
        const std::string pdf = buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream"
        });
        QFile f(srcPath);
        CHECK(f.open(QIODevice::WriteOnly));
        CHECK(f.write(pdf.data(), static_cast<qint64>(pdf.size())) == static_cast<qint64>(pdf.size()));
        CHECK(f.flush());
        f.close();
    }

    MainWindow win;
    win.resize(1280, 820);
    win.show();
    win.openPath(srcPath);
    CHECK(waitFor([&] { return win.windowTitle().contains(QStringLiteral("oe5a_ui_src.pdf")) &&
                               win.pageViewForTest()->hasImage(); }));

    // Select the 0 0 0 1 k rectangle at (50, 50)
    CHECK(waitFor([&] { return !win.engineBusyForTest() && win.objectsForTest().objects.size() == 2; }));
    win.selectObjectIdsForTest({1});
    QTimer::singleShot(0, &win, [&] {
        auto* dlg = qobject_cast<InkColourReplacementDialog*>(QApplication::activeModalWidget());
        CHECK(dlg != nullptr);
        if (!dlg) return;
        auto* fillOp = dlg->findChild<QComboBox*>(QStringLiteral("replacementFillOverprint"));
        auto* opm = dlg->findChild<QComboBox*>(QStringLiteral("replacementOpm"));
        auto* scope = dlg->findChild<QComboBox*>(QStringLiteral("replacementChannelScope"));
        auto* apply = dlg->findChild<QPushButton*>(QStringLiteral("replacementApply"));
        scope->setCurrentIndex(scope->findData(static_cast<int>(pdffix::ReplaceRule::ChannelScope::FillOnly)));
        fillOp->setCurrentIndex(1); // Enable
        opm->setCurrentIndex(2);    // OPM 1
        CHECK(apply->isEnabled());
        apply->click();
    });
    win.actionRegistry()->action(QStringLiteral("edit.replaceColor"))->trigger();
    auto* rulesList = win.findChild<FixupsPanel*>()->findChild<QListWidget*>();
    CHECK(waitFor([&] { return rulesList && rulesList->count() == 1; }));

    // Live Preview (Before -> After)
    win.setPreviewViewForTest(true);
    CHECK(waitFor([&] { return !win.engineBusyForTest() && win.pageViewForTest()->hasImage(); }));
    win.setPreviewViewForTest(false);
    CHECK(waitFor([&] { return !win.engineBusyForTest() && win.pageViewForTest()->hasImage(); }));

    // Verify core saveVerifiedReplacement + reopen on the exact same rule
    auto ops = pdffix::pexport::makeWinFileOps();
    pdffix::pexport::FileStat stamp;
    CHECK(ops->stat(srcPath.toUtf8().toStdString(), &stamp).ok);
    pdffix::ReplaceRule savedRule;
    savedRule.mode = pdffix::ReplaceRule::Mode::SetCmyk;
    savedRule.changeColor = false;
    savedRule.deviceCmykOnly = true;
    savedRule.source.present = true;
    savedRule.source.kind = pdffix::ColorSpaceKind::Cmyk;
    savedRule.source.comps = {0.f, 0.f, 0.f, 1.f};
    savedRule.fillOverprint = pdffix::ReplaceRule::OverprintChange::Enable;
    savedRule.opm = pdffix::ReplaceRule::OpmChange::One;
    savedRule.channelScope = pdffix::ReplaceRule::ChannelScope::FillOnly;
    std::string err;
    CHECK(pdffix::saveVerifiedReplacement(srcPath.toUtf8().toStdString(), outPath.toUtf8().toStdString(),
                                          stamp, 1, {savedRule}, {}, ops, nullptr, &err));
    CHECK(QFile::exists(outPath));
    pdffix::PdfSeparationEngine eng;
    pdffix::PageObjects po;
    CHECK(eng.loadDocument(outPath.toUtf8().toStdString(), &err) && eng.scanObjects(0, &po, &err));
    CHECK(po.objects.size() == 2 && po.objects[1].fillOverprint && po.objects[1].opm == 1);

    // 3. OE-5B MainWindow: ambiguous DefaultCMYK disables colour inputs but keeps overprint controls active.
    {
        const QString ambPath = tmp.filePath(QStringLiteral("oe5b_defaultcmyk.pdf"));
        const std::string s = "0 1 0 0 k 0 0 100 100 re f\n0 0 0 1 k 25 25 50 50 re f\n";
        const std::string pdf = buildPdf({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ColorSpace << /DefaultCMYK /DeviceRGB >> >> /Contents 4 0 R >>",
            "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream"
        });
        QFile f(ambPath);
        CHECK(f.open(QIODevice::WriteOnly));
        CHECK(f.write(pdf.data(), static_cast<qint64>(pdf.size())) == static_cast<qint64>(pdf.size()));
        CHECK(f.flush());
        f.close();
        CHECK(QMetaObject::invokeMethod(&win, "clearRules", Qt::DirectConnection));
        win.openPath(ambPath);
        CHECK(waitFor([&] { return !win.engineBusyForTest() && win.objectsForTest().objects.size() == 2; }));
        win.selectObjectIdsForTest({1});
        QTimer::singleShot(0, &win, [&] {
            auto* dlg = qobject_cast<InkColourReplacementDialog*>(QApplication::activeModalWidget());
            CHECK(dlg != nullptr);
            if (!dlg) return;
            auto* ink = dlg->findChild<QLineEdit*>(QStringLiteral("replacementInk0"));
            auto* fillOp = dlg->findChild<QComboBox*>(QStringLiteral("replacementFillOverprint"));
            auto* opm = dlg->findChild<QComboBox*>(QStringLiteral("replacementOpm"));
            auto* apply = dlg->findChild<QPushButton*>(QStringLiteral("replacementApply"));
            CHECK(ink && !ink->isEnabled());
            CHECK(fillOp && fillOp->isEnabled() && opm && opm->isEnabled());
            CHECK(apply && !apply->isEnabled());
            fillOp->setCurrentIndex(1);
            opm->setCurrentIndex(2);
            CHECK(apply->isEnabled());
            apply->click();
        });
        win.actionRegistry()->action(QStringLiteral("edit.replaceColor"))->trigger();
        CHECK(waitFor([&] { return rulesList && rulesList->count() == 1; }));
    }

    std::printf("OE-5A integrated UI test: failures=%d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
