// Offscreen functional test of the whole window. It is the safety net for the UI modernization:
// every phase must keep it green. Assertions are semantic (what the user would observe), not
// "does not crash": ink list contents and coverage, visibility / solo effects on the displayed
// page, overlays (page boxes, safe margin, die-line, wireframe) as geometry, Before/After
// preview, Live toggle, double-click-to-open, preflight output.
#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTreeWidget>

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/panels/SeparationsPanel.h"
#include "ui/widgets/InkRowDelegate.h"

namespace {

using librexpress::ui::InkRowData;
using librexpress::ui::InkRowDelegate;
using librexpress::ui::SeparationsPanel;

int g_failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)
#define CHECK_MSG(cond, msg)                                                           \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #cond, msg); \
            ++g_failures;                                                              \
        }                                                                              \
    } while (0)

const QString kData = QStringLiteral(PDFFIX_TESTDATA_DIR);

template <typename Predicate>
bool waitFor(Predicate done, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        if (done()) return true;
    }
    return done();
}

void settle(int ms = 400) {
    waitFor([] { return false; }, ms);
}

/** Opens a file and waits for its page. Until then the previous file's inks and overlays are still shown. */
void openAndRender(MainWindow& window, const QString& path) {
    window.openPath(path);
    CHECK(waitFor([&] { return !window.engineBusyForTest(); }, 30000));
}

uint64_t imageHash(const QImage& image) {
    uint64_t h = 1469598103934665603ull;
    for (int y = 0; y < image.height(); ++y) {
        const uchar* line = image.constScanLine(y);
        for (qsizetype i = 0; i < image.bytesPerLine(); ++i) {
            h ^= line[i];
            h *= 1099511628211ull;
        }
    }
    return h;
}

uint64_t viewHash(PageView* view) { return imageHash(view->grab().toImage().convertToFormat(QImage::Format_RGBA8888)); }

QTreeWidgetItem* row(QTreeWidget* tree, const QString& name) {
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
        if (tree->topLevelItem(i)->text(0) == name) return tree->topLevelItem(i);
    return nullptr;
}

InkRowData inkRow(QTreeWidgetItem* item) {
    const QVariant v = item ? item->data(0, InkRowDelegate::kRowDataRole) : QVariant();
    return v.canConvert<InkRowData>() ? v.value<InkRowData>() : InkRowData{};
}

const PageView::OverlayRect* overlayNamed(PageView* view, const QString& label) {
    for (const auto& overlay : view->overlays())
        if (overlay.label == label) return &overlay;
    return nullptr;
}

bool contains(const QRectF& outer, const QRectF& inner, double slack = 0.75) {
    return inner.left() >= outer.left() - slack && inner.top() >= outer.top() - slack &&
           inner.right() <= outer.right() + slack && inner.bottom() <= outer.bottom() + slack;
}

bool near(double a, double b, double tolerance) { return std::fabs(a - b) <= tolerance; }

// Interactive widgets must be nameable by assistive technology: visible text, an accessible
// name or a tooltip. Reported always; enforced once kEnforceAccessibility is switched on.
constexpr bool kEnforceAccessibility = false;

int countUnlabelled(QWidget* root) {
    int unlabelled = 0;
    const auto check = [&](QWidget* w, const QString& text) {
        if (!w->isVisible()) return;
        if (!w->accessibleName().isEmpty() || !text.isEmpty() || !w->toolTip().isEmpty()) return;
        if (w->objectName().startsWith(QStringLiteral("qt_"))) return;  // Qt-internal helpers
        std::printf("  unlabelled: %s '%s'\n", w->metaObject()->className(), qPrintable(w->objectName()));
        ++unlabelled;
    };
    for (auto* b : root->findChildren<QAbstractButton*>()) check(b, b->text());
    for (auto* c : root->findChildren<QComboBox*>()) check(c, c->currentText().isEmpty() ? QString() : QStringLiteral("x"));
    for (auto* s : root->findChildren<QAbstractSpinBox*>()) check(s, QString());
    return unlabelled;
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    // The offscreen plugin has no system font database on Windows; without this every
    // glyph in the screenshots is a placeholder box. (Portability backlog: see docs.)
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressUiTest");
    QApplication::setApplicationName("LibreXpressUiTest");
    QSettings().clear();

    const QString grabDir = qEnvironmentVariable("LX_UI_GRAB_DIR");
    const auto grab = [&](QWidget* w, const QString& name) {
        if (!grabDir.isEmpty()) w->grab().save(QDir(grabDir).filePath(name + QStringLiteral(".png")));
    };

    // --- empty state: double-click requests the file dialog; with a page it does not ---------
    {
        PageView empty;
        empty.resize(300, 200);
        int requests = 0;
        QObject::connect(&empty, &PageView::emptyDoubleClicked, [&] { ++requests; });
        QMouseEvent doubleClick(QEvent::MouseButtonDblClick, QPointF(50, 50), QPointF(50, 50),
                                Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&empty, &doubleClick);
        CHECK(requests == 1);
        QMouseEvent rightDouble(QEvent::MouseButtonDblClick, QPointF(50, 50), QPointF(50, 50),
                                Qt::RightButton, Qt::RightButton, Qt::NoModifier);
        QApplication::sendEvent(&empty, &rightDouble);
        CHECK(requests == 1);  // only the left button opens the dialog
        QImage page(40, 40, QImage::Format_RGBA8888);
        page.fill(Qt::white);
        empty.setImage(page, true);
        QApplication::sendEvent(&empty, &doubleClick);
        CHECK(requests == 1);  // a page is shown: double-click must not open the dialog
    }

    {
        MainWindow window;
        window.resize(1500, 900);
        window.show();

        const QList<QDockWidget*> toolDocks = window.findChildren<QDockWidget*>();
        int dockCount = 0;
        for (QDockWidget* d : toolDocks) {
            if (d->objectName().startsWith(QStringLiteral("dock"))) ++dockCount;
        }
        auto* view = window.findChild<PageView*>(QStringLiteral("pageView"));
        auto* inks = window.findChild<QTreeWidget*>(QStringLiteral("separationsTree"));
        auto* sepsPanel = window.findChild<SeparationsPanel*>();
        auto* before = window.findChild<QAction*>(QStringLiteral("actionBefore"));
        auto* after = window.findChild<QAction*>(QStringLiteral("actionAfter"));
        auto* live = window.findChild<QAction*>(QStringLiteral("actionLive"));
        auto* hairlines = window.findChild<QCheckBox*>(QStringLiteral("fixHairlines"));
        auto* rules = window.findChild<QListWidget*>(QStringLiteral("rulesList"));
        auto* convertSpots = window.findChild<QAction*>(QStringLiteral("actionConvertSpots"));
        auto* exportForPrint = window.findChild<QAction*>(QStringLiteral("actionExportForPrint"));
        auto* summary = window.findChild<QLabel*>(QStringLiteral("preflightSummary"));
        auto* findings = window.findChild<QTreeWidget*>(QStringLiteral("findingsTree"));
        auto* pageSpin = window.findChild<QSpinBox*>(QStringLiteral("pageSpin"));
        auto* raster = window.findChild<QComboBox*>(QStringLiteral("rasterWidth"));
        CHECK(dockCount == 8 && view && inks && before && after && live && hairlines && rules &&
              convertSpots && exportForPrint && summary && findings && pageSpin && raster);
        if (!(dockCount == 8 && view && inks && before && after && live && hairlines && rules &&
              convertSpots && exportForPrint && summary && findings && pageSpin && raster))
            return 1;
        CHECK(window.actionRegistry()->action(QStringLiteral("file.exportForPrint")) == exportForPrint);
        CHECK(!exportForPrint->isEnabled());
        CHECK(!convertSpots->isEnabled());
        CHECK(window.actionRegistry()->action(QStringLiteral("file.open"))->isEnabled());

        // Empty window: nothing to show, controls that need a page are inert.
        CHECK(!view->hasImage());
        CHECK(!after->isEnabled());
        CHECK(before->isChecked());
        CHECK(!pageSpin->isEnabled());
        grab(&window, QStringLiteral("empty"));

        // === 1. Open a CMYK + 2-spot PDF: ink list, coverage, page spin ==========================
        openAndRender(window, kData + QStringLiteral("/cmyk_spot_test.pdf"));
        CHECK(waitFor([&] { return inks->topLevelItemCount() == 6 && view->hasImage(); }, 30000));
        settle();
        CHECK(exportForPrint->isEnabled() && convertSpots->isEnabled() && before->isEnabled());
        const QStringList expectedNames = {"Cyan", "Magenta", "Yellow", "Black", "PANTONE 300 C", "PANTONE 485 C"};
        const double expectedCoverage[6] = {6.4, 5.7, 4.3, 4.7, 1.4, 3.1};  // % of the page, from the engine
        for (int i = 0; i < 6 && i < inks->topLevelItemCount(); ++i) {
            auto* item = inks->topLevelItem(i);
            const InkRowData data = inkRow(item);
            CHECK_MSG(item->text(0) == expectedNames[i], qPrintable(item->text(0)));
            CHECK_MSG(near(data.coveragePercent.toDouble(), expectedCoverage[i], 0.4),
                      qPrintable(data.coveragePercent));
            CHECK(data.visible);            // visible
            CHECK(!data.solo);              // not soloed
            CHECK(!data.swatch.isNull());   // profile-derived colour swatch
            CHECK(!data.isSpot || i >= 4);  // spots flagged only on the PANTONE rows
        }
        CHECK(pageSpin->minimum() == 1 && pageSpin->maximum() == 1 && !pageSpin->isEnabled());
        grab(&window, QStringLiteral("separations"));

        // === 2. Visibility and solo change what is displayed, and restoring restores it exactly ===
        const uint64_t original = viewHash(view);
        auto* cyan = row(inks, "Cyan");
        auto* magenta = row(inks, "Magenta");
        CHECK(cyan && magenta);
        if (cyan && magenta && sepsPanel) {
            sepsPanel->setRowVisible(cyan->data(0, Qt::UserRole).toInt(), false);
            settle(100);
            const uint64_t noCyan = viewHash(view);
            CHECK(noCyan != original);
            sepsPanel->setRowVisible(cyan->data(0, Qt::UserRole).toInt(), true);
            settle(100);
            CHECK(viewHash(view) == original);

            sepsPanel->setRowSolo(magenta->data(0, Qt::UserRole).toInt(), true);
            settle(100);
            const uint64_t solo = viewHash(view);
            CHECK(solo != original && solo != noCyan);
            sepsPanel->setRowSolo(magenta->data(0, Qt::UserRole).toInt(), false);
            settle(100);
            CHECK(viewHash(view) == original);
        }

        // === 3. Raster width keeps the user's plate choices and the plate list ==================
        if (cyan && sepsPanel) {
            sepsPanel->setRowVisible(cyan->data(0, Qt::UserRole).toInt(), false);
            raster->setCurrentIndex(0);  // 1600 px
            settle(1500);
            CHECK(inks->topLevelItemCount() == 6);
            auto* cyanAfter = row(inks, "Cyan");
            CHECK(cyanAfter && !inkRow(cyanAfter).visible);
            if (cyanAfter) sepsPanel->setRowVisible(cyanAfter->data(0, Qt::UserRole).toInt(), true);
            raster->setCurrentIndex(1);  // back to 2400 px
            settle(1500);
            CHECK(inks->topLevelItemCount() == 6);
        }

        // === 4. Preflight panel reports on the page ============================================
        CHECK_MSG(summary->text().startsWith("Page 1:") && summary->text().contains("error"), qPrintable(summary->text()));
        CHECK(findings->topLevelItemCount() > 0);
        for (int i = 0; i < findings->topLevelItemCount(); ++i)
            std::printf("  finding: %s\n", qPrintable(findings->topLevelItem(i)->text(0)));

        // === 5. Before / After preview with a pending colour rule =============================
        const uint64_t beforeHash = viewHash(view);
        CHECK(rules->count() == 0 && !after->isEnabled());
        convertSpots->trigger();  // Edit > Convert all spot colors to CMYK
        CHECK(rules->count() == 1);
        CHECK(after->isEnabled());
        after->trigger();
        CHECK(waitFor([&] { return window.windowTitle().contains("PREVIEW") && inks->topLevelItemCount() == 4; }, 60000));
        CHECK(after->isChecked());
        settle(300);
        CHECK(viewHash(view) != beforeHash);  // the displayed page really is the changed one
        grab(&window, QStringLiteral("after"));
        // Colour picking is refused in the After view (it shows already-changed colours).
        const int rulesBefore = rules->count();
        before->trigger();
        CHECK(waitFor([&] { return !window.windowTitle().contains("PREVIEW") && inks->topLevelItemCount() == 6; }, 30000));
        settle(300);
        CHECK(viewHash(view) == beforeHash);  // Before is the untouched original
        CHECK(rules->count() == rulesBefore);
        for (auto* button : window.findChildren<QPushButton*>())
            if (button->text() == "Clear") { button->click(); break; }
        CHECK(rules->count() == 0);
        CHECK(!after->isEnabled());

        // === 6. Live preview off: After builds only on request =================================
        live->setChecked(false);
        hairlines->setChecked(true);
        settle(1500);
        CHECK(after->isEnabled());
        CHECK(!window.windowTitle().contains("PREVIEW"));  // live is off: nothing shown automatically
        after->trigger();
        CHECK(waitFor([&] { return window.windowTitle().contains("PREVIEW"); }, 60000));
        hairlines->setChecked(false);  // no pending edits: back to the original, After disabled
        settle(500);
        CHECK(!after->isEnabled());
        CHECK(!window.windowTitle().contains("PREVIEW"));
        CHECK(before->isChecked());
        live->setChecked(true);
        settle(200);

        // === 7. Page boxes, safe margin, die-line, wireframe (geometry assertions) =============
        auto box = [&](const char* name) { return window.findChild<QCheckBox*>(QStringLiteral("box") + name); };
        auto* safe = window.findChild<QCheckBox*>(QStringLiteral("safeMargin"));
        auto* dieline = window.findChild<QCheckBox*>(QStringLiteral("dielineHighlight"));
        auto* wire = window.findChild<QCheckBox*>(QStringLiteral("wireframe"));
        CHECK(box("Media") && box("Crop") && box("Bleed") && box("Trim") && box("Art") && safe && dieline && wire);
        if (box("Media") && box("Crop") && box("Bleed") && box("Trim") && box("Art") && safe && dieline && wire) {
            // phase2 fixture: Media 420x320, Crop 380x270, Bleed 372x264, Trim 340x237, Art 307x196, /Rotate 90.
            openAndRender(window, kData + QStringLiteral("/page_boxes_phase2.pdf"));
            CHECK(waitFor([&] { return overlayNamed(view, "Trim") != nullptr; }, 30000));  // Trim is on by default
            CHECK(view->overlays().size() == 1);
            for (const char* name : {"Media", "Crop", "Bleed", "Art"}) box(name)->setChecked(true);
            settle(100);
            CHECK(view->overlays().size() == 5);
            const auto* media = overlayNamed(view, "Media");
            const auto* crop = overlayNamed(view, "Crop");
            const auto* bleed = overlayNamed(view, "Bleed");
            const auto* trim = overlayNamed(view, "Trim");
            const auto* art = overlayNamed(view, "Art");
            CHECK(media && crop && bleed && trim && art);
            if (media && crop && bleed && trim && art) {
                CHECK(contains(media->rect, crop->rect));
                CHECK(contains(crop->rect, bleed->rect));
                CHECK(contains(bleed->rect, trim->rect));
                CHECK(contains(trim->rect, art->rect));
                const auto area = [](const QRectF& r) { return r.width() * r.height(); };
                CHECK(near(area(trim->rect) / area(crop->rect), 340.0 * 237 / (380.0 * 270), 0.003));
                CHECK(near(area(art->rect) / area(trim->rect), 307.0 * 196 / (340.0 * 237), 0.003));
                CHECK(near(area(bleed->rect) / area(crop->rect), 372.0 * 264 / (380.0 * 270), 0.003));
                CHECK(near(area(media->rect) / area(crop->rect), 420.0 * 320 / (380.0 * 270), 0.004));
                CHECK(trim->color == QColor("#1aa864") && media->color == QColor("#ed6a5a"));
                CHECK(trim->style == Qt::SolidLine);
                // Safe margin: the TrimBox inset by the profile's margin (3 mm = 8.504 pt) on every side.
                safe->setChecked(true);
                settle(100);
                const auto* margin = overlayNamed(view, "Safe margin");
                trim = overlayNamed(view, "Trim");  // the overlay list was rebuilt: re-fetch pointers
                CHECK(margin != nullptr && trim != nullptr);
                if (!margin || !trim) margin = nullptr;
                if (margin) {
                    std::printf("  safe: trim %.1fx%.1f margin %.1fx%.1f\n", trim->rect.width(), trim->rect.height(),
                                margin->rect.width(), margin->rect.height());
                    CHECK(margin->style == Qt::DashLine);
                    CHECK(contains(trim->rect, margin->rect));
                    const double pxPerPt = std::sqrt(area(trim->rect) / (340.0 * 237));
                    CHECK(near(trim->rect.width() - margin->rect.width(), 2 * 8.504 * pxPerPt, 1.0));
                    CHECK(near(trim->rect.height() - margin->rect.height(), 2 * 8.504 * pxPerPt, 1.0));
                    CHECK(near(margin->rect.center().x(), trim->rect.center().x(), 0.75));
                }
                safe->setChecked(false);
                box("Trim")->setChecked(false);
                settle(100);
                CHECK(overlayNamed(view, "Trim") == nullptr && overlayNamed(view, "Safe margin") == nullptr);
                CHECK(view->overlays().size() == 4);
            }
            grab(&window, QStringLiteral("overlays_boxes"));

            // A file without Trim/Bleed/Art boxes: those overlays simply do not exist.
            openAndRender(window, kData + QStringLiteral("/page_boxes_missing.pdf"));
            CHECK(waitFor([&] { return overlayNamed(view, "Crop") != nullptr || overlayNamed(view, "Media") != nullptr; }, 30000));
            for (const char* name : {"Media", "Crop", "Bleed", "Trim", "Art"}) box(name)->setChecked(true);
            safe->setChecked(true);
            settle(150);
            CHECK(view->overlays().size() == 2);  // Media + Crop only
            CHECK(overlayNamed(view, "Bleed") == nullptr && overlayNamed(view, "Trim") == nullptr &&
                  overlayNamed(view, "Art") == nullptr && overlayNamed(view, "Safe margin") == nullptr);
            safe->setChecked(false);
            for (const char* name : {"Media", "Crop", "Bleed", "Art"}) box(name)->setChecked(false);
            box("Trim")->setChecked(true);  // restore the default state

            // Die-line: one object filled with the "DieCut" spot, rect (40,40)-(260,180) on a 300x240 page.
            openAndRender(window, kData + QStringLiteral("/phase3_dieline.pdf"));
            CHECK(waitFor([&] { return inks->topLevelItemCount() > 0 && view->hasImage() && row(inks, "DieCut"); }, 30000));
            settle(300);
            CHECK(overlayNamed(view, "Technical spot") == nullptr);  // off by default
            dieline->setChecked(true);
            box("Media")->setChecked(true);
            settle(150);
            int technical = 0;
            for (const auto& overlay : view->overlays()) technical += overlay.label == "Technical spot";
            CHECK(technical == 1);
            const auto* spot = overlayNamed(view, "Technical spot");
            const auto* page = overlayNamed(view, "Media");
            CHECK(spot && page);
            if (spot && page) {
                CHECK(spot->color == QColor("#ec2990") && spot->style == Qt::DashLine);
                const double pw = page->rect.width(), ph = page->rect.height();
                CHECK(near((spot->rect.left() - page->rect.left()) / pw, 40.0 / 300, 0.006));
                CHECK(near((spot->rect.top() - page->rect.top()) / ph, 60.0 / 240, 0.006));  // y is flipped
                CHECK(near(spot->rect.width() / pw, 220.0 / 300, 0.006));
                CHECK(near(spot->rect.height() / ph, 140.0 / 240, 0.006));
            }
            dieline->setChecked(false);
            box("Media")->setChecked(false);
            settle(100);
            CHECK(overlayNamed(view, "Technical spot") == nullptr);
            // A page with no die-line spot highlights nothing even when the option is on.
            openAndRender(window, kData + QStringLiteral("/cmyk_spot_test.pdf"));
            CHECK(waitFor([&] { return inks->topLevelItemCount() == 6; }, 30000));
            dieline->setChecked(true);
            settle(300);
            CHECK(overlayNamed(view, "Technical spot") == nullptr);
            dieline->setChecked(false);

            // Wireframe: outlines for paths and text, coloured by kind; none when off.
            openAndRender(window, kData + QStringLiteral("/phase3_black_overlap.pdf"));
            CHECK(waitFor([&] { return inks->topLevelItemCount() > 0 && view->hasImage() && row(inks, "Black"); }, 30000));
            settle(300);
            CHECK(!view->wireframe() && view->outlines().isEmpty());
            wire->setChecked(true);
            settle(150);
            CHECK(view->wireframe());
            bool sawPath = false, sawText = false;
            for (const auto& outline : view->outlines()) {
                sawPath = sawPath || outline.color == QColor("#188b54");
                sawText = sawText || outline.color == QColor("#2c70cf");
                CHECK(!outline.path.isEmpty());
            }
            CHECK(sawPath);  // the magenta rectangle
            CHECK(sawText);  // the black "K"
            grab(&window, QStringLiteral("overlays_wireframe"));
            wire->setChecked(false);
            settle(100);
            CHECK(!view->wireframe() && view->outlines().isEmpty());
        }

        // === 8. Every tool dock can be shown; every plain check box toggles without side effects =
        openAndRender(window, kData + QStringLiteral("/cmyk_spot_test.pdf"));
        CHECK(waitFor([&] { return inks->topLevelItemCount() == 6; }, 30000));
        const char* dockNames[4] = {"dockSeparations", "dockObjects", "dockPreflight", "dockFixups"};
        for (int i = 0; i < 4; ++i) {
            QDockWidget* dock = window.findChild<QDockWidget*>(QLatin1String(dockNames[i]));
            CHECK(dock != nullptr);
            if (!dock) continue;
            dock->show();
            dock->raise();
            QApplication::processEvents();
            CHECK(dock->isVisible() && dock->widget() && dock->widget()->isVisible());
            grab(&window, QStringLiteral("tab%1").arg(i));
        }
        settle(1500);  // let live-preview jobs started by earlier edits finish before the toggle sweep
        for (auto* check : window.findChildren<QCheckBox*>()) {
            if (!check->isEnabled()) continue;
            const bool was = check->isChecked();
            check->click();
            CHECK(check->isChecked() != was);
            check->click();
            CHECK(check->isChecked() == was);
            QApplication::processEvents();
        }
        settle(1500);
        grab(&window, QStringLiteral("final"));

        const int unlabelled = countUnlabelled(&window);
        std::printf("ui_smoke_test: %d unlabelled interactive widget(s)\n", unlabelled);
        if (kEnforceAccessibility) CHECK(unlabelled == 0);
        exportForPrint->trigger();
        QPointer<QDialog> printDialog = window.findChild<QDialog*>(QStringLiteral("exportForPrintDialog"));
        CHECK(printDialog && !printDialog->isModal());
        CHECK(window.isEnabled());
        if (printDialog) printDialog->close();  // closing an inspection cancels and joins its worker
        CHECK(waitFor([&] { return printDialog.isNull(); }, 30000));
        settle(500);  // drain background jobs before the window is destroyed
    }

    QSettings().clear();
    if (g_failures == 0) std::printf("ui_smoke_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
