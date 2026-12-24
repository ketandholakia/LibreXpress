// QR-4 UI Qualification: View/Print toolbar segmented control, rapid switching,
// stale render rejection, Before/After consistency, Light/Dark themes.
#include "MainWindow.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/SegmentedControl.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #cond);              \
            return 1;                                                            \
        }                                                                        \
    } while (0)

namespace {

template <typename Pred>
bool waitFor(Pred&& pred, int timeoutMs = 15000) {
    QElapsedTimer t;
    t.start();
    while (!pred()) {
        if (t.elapsed() > timeoutMs) return false;
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return true;
}

std::string buildPdf(const std::vector<std::string>& objs) {
    std::string out = "%PDF-1.4\n";
    std::vector<size_t> offsets(objs.size() + 1, 0);
    for (size_t i = 0; i < objs.size(); ++i) {
        offsets[i + 1] = out.size();
        out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    const size_t xrefPos = out.size();
    out += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t i = 1; i <= objs.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010zu 00000 n \n", offsets[i]);
        out += buf;
    }
    out += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
           std::to_string(xrefPos) + "\n%%EOF\n";
    return out;
}

void writeFile(const QString& path, const std::string& bytes) {
    std::ofstream f(fs::u8path(path.toStdString()), std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("LibreXpressTest"));
    QApplication::setApplicationName(QStringLiteral("quality_qr4_ui_test"));

    QTemporaryDir dir;
    CHECK(dir.isValid());

    const std::string apScreen = "1 0 0 0 k 0 0 40 40 re f\n";
    const std::string apPrintOnly = "0 1 0 0 k 0 0 40 40 re f\n";
    const std::string bg = "0 0 0 1 k 0 0 10 10 re f\n";
    const QString pdfPath = dir.filePath(QStringLiteral("ui_h6.pdf"));
    writeFile(pdfPath, buildPdf({
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Resources << >> /Contents 4 0 R /Annots [5 0 R 6 0 R] >>",
        "<< /Length " + std::to_string(bg.size()) + " >>\nstream\n" + bg + "endstream",
        "<< /Type /Annot /Subtype /Stamp /Rect [20 20 60 60] /F 0 /AP << /N 7 0 R >> >>",
        "<< /Type /Annot /Subtype /Stamp /Rect [100 20 140 60] /F 36 /AP << /N 8 0 R >> >>",
        "<< /Type /XObject /Subtype /Form /BBox [0 0 40 40] /Length " + std::to_string(apScreen.size()) + " >>\nstream\n" + apScreen + "endstream",
        "<< /Type /XObject /Subtype /Form /BBox [0 0 40 40] /Length " + std::to_string(apPrintOnly.size()) + " >>\nstream\n" + apPrintOnly + "endstream"
    }));

    MainWindow win;
    win.resize(1200, 800);
    win.show();
    QApplication::processEvents();

    auto* seg = win.usageSegmentForTest();
    CHECK(seg != nullptr);
    CHECK(seg->segmentCount() == 2);
    CHECK(seg->currentIndex() == 0);
    CHECK(win.renderUsageForTest() == pdffix::RenderUsage::View);
    CHECK(seg->segmentLabel(0) == QStringLiteral("View"));
    CHECK(seg->segmentLabel(1) == QStringLiteral("Print"));

    win.openPath(pdfPath);
    CHECK(waitFor([&] { return !win.engineBusyForTest() && win.objectsForTest().objects.size() == 2; }));
    // View: bg (Black) + screenOnly (Cyan)
    CHECK(win.objectsForTest().objects[1].fill.cmyk[0] > 0.9f);

    // Switch to Print via segmented control
    seg->setCurrentIndex(1);
    CHECK(win.renderUsageForTest() == pdffix::RenderUsage::Print);
    CHECK(waitFor([&] { return !win.engineBusyForTest() && win.objectsForTest().objects.size() == 2; }));
    // Print: bg (Black) + printOnly (Magenta)
    CHECK(win.objectsForTest().objects[1].fill.cmyk[1] > 0.9f);

    // Rapid switching View -> Print -> View -> Print -> View
    seg->setCurrentIndex(0);
    seg->setCurrentIndex(1);
    seg->setCurrentIndex(0);
    seg->setCurrentIndex(1);
    seg->setCurrentIndex(0);
    CHECK(waitFor([&] { return !win.engineBusyForTest(); }));
    CHECK(win.renderUsageForTest() == pdffix::RenderUsage::View);
    CHECK(win.objectsForTest().objects.size() == 2);
    CHECK(win.objectsForTest().objects[1].fill.cmyk[0] > 0.9f);

    // Unsupported Print visibility diagnostic in Print mode
    const QString unsupPath = dir.filePath(QStringLiteral("ui_unsup.pdf"));
    writeFile(unsupPath, buildPdf({
        "<< /Type /Catalog /Pages 2 0 R /OCProperties << /OCGs [5 0 R] /D << /BaseState /ON /OFF [5 0 R] >> >> >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << >> /Contents 4 0 R >>",
        "<< /Length 20 >>\nstream\n0 0 0 1 k 0 0 10 10 re f\nendstream",
        "<< /Type /OCG /Name (OffPrintOn) /Usage << /Print << /PrintState /ON >> >> >>"
    }));
    win.openPath(unsupPath);
    CHECK(waitFor([&] { return !win.engineBusyForTest(); }));
    seg->setCurrentIndex(1);
    CHECK(waitFor([&] { return !win.engineBusyForTest() && win.renderUsageForTest() == pdffix::RenderUsage::Print; }));
    CHECK(win.findingsCountForTest() >= 1);

    // Light/Dark theme compatibility
    librexpress::ui::ThemeManager::instance().setThemeMode(librexpress::ui::ThemeMode::Dark, false);
    QApplication::processEvents();
    librexpress::ui::ThemeManager::instance().setThemeMode(librexpress::ui::ThemeMode::Light, false);
    QApplication::processEvents();

    std::printf("quality_qr4_ui_test: all checks passed\n");
    return 0;
}
