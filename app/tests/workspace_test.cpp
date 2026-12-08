// Phase 4 automated verification for workspace components:
// - EmptyState visibility, transitions, Open action routing, double-click, drag-and-drop, recent files
// - ZoomControl 1%-6400% range, buttons, editable percentage, invalid input rejection, presets,
//   logarithmic slider, Fit to window / Fit width / Actual pixels, anti-loop synchronization
// - StatusInfoBar document info, page changes, fast-path cursor ink readout, temporary messages,
//   CMYK display proof label, Before/After/Live preview banner, compact 1280 px width layout
// - Theme switching, custom canvas independence, no-document disabled states, keyboard accessibility
// - Optional Phase 4 visual evidence capture when LX_PHASE4_GRAB_DIR is set
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>

#include <cmath>
#include <cstdio>

#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/EmptyState.h"
#include "ui/widgets/StatusInfoBar.h"
#include "ui/widgets/ZoomControl.h"

namespace {

using namespace librexpress::ui;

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

void settle(int ms = 180) {
    waitFor([] { return false; }, ms);
}

QImage renderWidgetAtDpr(QWidget* w, qreal dpr) {
    const int pw = static_cast<int>(w->width() * dpr + 0.5);
    const int ph = static_cast<int>(w->height() * dpr + 0.5);
    QImage img(pw, ph, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Qt::transparent);
    QPainter p(&img);
    w->render(&p);
    p.end();
    return img;
}

void testEmptyStateUnit() {
    EmptyState::clearRecentFiles();
    CHECK(EmptyState::loadRecentFiles().isEmpty());

    EmptyState empty;
    empty.resize(600, 400);
    empty.show();
    QApplication::processEvents();

    // Open button routes through the bound QAction rather than duplicating open logic.
    QAction spyOpen(QStringLiteral("&Open..."));
    spyOpen.setShortcut(QKeySequence::Open);
    int openTriggered = 0;
    QObject::connect(&spyOpen, &QAction::triggered, [&]() { ++openTriggered; });
    empty.setOpenAction(&spyOpen);
    CHECK(empty.openButton()->focusPolicy() == Qt::StrongFocus);
    CHECK(!empty.openButton()->accessibleName().isEmpty());
    empty.openButton()->click();
    CHECK(openTriggered == 1);

    // Double-click on EmptyState background emits doubleClicked(); right double-click does not.
    int dblClicks = 0;
    QObject::connect(&empty, &EmptyState::doubleClicked, [&]() { ++dblClicks; });
    QMouseEvent leftDbl(QEvent::MouseButtonDblClick, QPointF(10, 10), QPointF(10, 10),
                        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&empty, &leftDbl);
    CHECK(dblClicks == 1);
    QMouseEvent rightDbl(QEvent::MouseButtonDblClick, QPointF(10, 10), QPointF(10, 10),
                         Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(&empty, &rightDbl);
    CHECK(dblClicks == 1);

    // Recent files persistence, deduplication, cap at 5, and clear.
    for (int i = 1; i <= 7; ++i) {
        EmptyState::recordRecentFile(QStringLiteral("C:/temp/doc_%1.pdf").arg(i));
    }
    const QStringList recent = EmptyState::loadRecentFiles();
    CHECK(recent.size() == EmptyState::kMaxRecentFiles);
    CHECK(recent.first().endsWith(QStringLiteral("doc_7.pdf")));
    empty.setRecentFiles(recent);
    CHECK(empty.recentFiles().size() == EmptyState::kMaxRecentFiles);
    EmptyState::removeRecentFile(recent.first());
    CHECK(EmptyState::loadRecentFiles().size() == EmptyState::kMaxRecentFiles - 1);
    EmptyState::clearRecentFiles();
    CHECK(EmptyState::loadRecentFiles().isEmpty());
}

void testZoomControlUnit() {
    // Parsing & clamping across 1%–6400%.
    double val = 0.0;
    CHECK(ZoomControl::parseZoomPercent(QStringLiteral("50"), &val) && std::fabs(val - 0.5) < 1e-6);
    CHECK(ZoomControl::parseZoomPercent(QStringLiteral("125.5 %"), &val) && std::fabs(val - 1.255) < 1e-6);
    CHECK(ZoomControl::parseZoomPercent(QStringLiteral("0.2%"), &val) &&
          std::fabs(val - ZoomControl::kMinScale) < 1e-6);
    CHECK(ZoomControl::parseZoomPercent(QStringLiteral("99999%"), &val) &&
          std::fabs(val - ZoomControl::kMaxScale) < 1e-6);
    CHECK(!ZoomControl::parseZoomPercent(QString(), &val));
    CHECK(!ZoomControl::parseZoomPercent(QStringLiteral("abc"), &val));
    CHECK(!ZoomControl::parseZoomPercent(QStringLiteral("0%"), &val));
    CHECK(!ZoomControl::parseZoomPercent(QStringLiteral("-25%"), &val));

    // Logarithmic slider round-trip.
    CHECK(ZoomControl::scaleToSlider(0.01) == 0);
    CHECK(ZoomControl::scaleToSlider(64.0) == ZoomControl::kSliderMax);
    const double midScale = ZoomControl::sliderToScale(ZoomControl::scaleToSlider(1.0));
    CHECK(std::fabs(midScale - 1.0) < 0.02);

    // Control signals, anti-loop synchronization, disabled states, accessibility.
    ZoomControl zc;
    zc.show();
    QApplication::processEvents();
    CHECK(!zc.controlsEnabled());
    CHECK(!zc.zoomOutButton()->isEnabled() && !zc.zoomInButton()->isEnabled() &&
          !zc.zoomCombo()->isEnabled() && !zc.zoomSlider()->isEnabled() &&
          !zc.fitWindowButton()->isEnabled() && !zc.fitWidthButton()->isEnabled() &&
          !zc.actualSizeButton()->isEnabled());

    // Keyboard focus & accessible metadata on all controls.
    for (QWidget* w : QList<QWidget*>{zc.zoomOutButton(), zc.zoomSlider(), zc.zoomInButton(),
                                      zc.zoomCombo(), zc.fitWindowButton(), zc.fitWidthButton(),
                                      zc.actualSizeButton()}) {
        CHECK(w->focusPolicy() == Qt::StrongFocus);
        CHECK(!w->accessibleName().isEmpty());
        CHECK(!w->toolTip().isEmpty());
    }

    int zoomReqCount = 0;
    double lastZoomReq = 0.0;
    int inCount = 0, outCount = 0, fitCount = 0, fitWCount = 0, actCount = 0;
    QObject::connect(&zc, &ZoomControl::zoomRequested, [&](double s) {
        ++zoomReqCount;
        lastZoomReq = s;
    });
    QObject::connect(&zc, &ZoomControl::zoomInRequested, [&]() { ++inCount; });
    QObject::connect(&zc, &ZoomControl::zoomOutRequested, [&]() { ++outCount; });
    QObject::connect(&zc, &ZoomControl::fitToWindowRequested, [&]() { ++fitCount; });
    QObject::connect(&zc, &ZoomControl::fitToWidthRequested, [&]() { ++fitWCount; });
    QObject::connect(&zc, &ZoomControl::actualSizeRequested, [&]() { ++actCount; });

    // Programmatic setZoomScale must NOT emit zoomRequested (anti-loop).
    zc.setControlsEnabled(true);
    zc.setZoomScale(2.0);
    CHECK(zoomReqCount == 0);
    CHECK(zc.zoomCombo()->currentText() == QStringLiteral("200%"));

    // Valid edited entry emits once; invalid entry is rejected and reverts display text.
    zc.zoomCombo()->lineEdit()->setText(QStringLiteral("50%"));
    QKeyEvent enterKey(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(zc.zoomCombo()->lineEdit(), &enterKey);
    CHECK(zoomReqCount == 1 && std::fabs(lastZoomReq - 0.5) < 1e-6);
    CHECK(zc.zoomCombo()->currentText() == QStringLiteral("50%"));

    zc.zoomCombo()->lineEdit()->setText(QStringLiteral("not-a-number"));
    QApplication::sendEvent(zc.zoomCombo()->lineEdit(), &enterKey);
    CHECK(zoomReqCount == 1);  // rejected!
    CHECK(zc.zoomCombo()->currentText() == QStringLiteral("50%"));

    zc.zoomInButton()->click();
    zc.zoomOutButton()->click();
    zc.fitWindowButton()->click();
    zc.fitWidthButton()->click();
    zc.actualSizeButton()->click();
    CHECK(inCount == 1 && outCount == 1 && fitCount == 1 && fitWCount == 1 && actCount == 1);
}

void testPageViewAndZoomSyncNoLoops() {
    PageView view;
    view.resize(800, 600);
    view.show();
    ZoomControl zc;

    int viewZoomSignals = 0;
    int controlZoomSignals = 0;
    QObject::connect(&view, &PageView::zoomChanged, [&](double s) {
        ++viewZoomSignals;
        zc.setZoomScale(s);
    });
    QObject::connect(&zc, &ZoomControl::zoomRequested, [&](double s) {
        ++controlZoomSignals;
        view.setZoom(s);
    });

    // Empty view hides nothing, EmptyState visible.
    CHECK(view.emptyState() && !view.hasImage());

    QImage img(1000, 1400, QImage::Format_RGBA8888);
    img.fill(Qt::white);
    view.setImage(img, true);
    CHECK(view.hasImage() && !view.emptyState()->isVisible());
    zc.setControlsEnabled(true);

    // Min (1%) and max (6400%) clamping + zero recursive feedback loops.
    viewZoomSignals = 0;
    controlZoomSignals = 0;
    view.setZoom(0.001);
    CHECK(std::fabs(view.zoom() - 0.01) < 1e-6);
    CHECK(viewZoomSignals == 1 && controlZoomSignals == 0);
    CHECK(zc.zoomCombo()->currentText() == QStringLiteral("1%"));

    view.setZoom(100.0);
    CHECK(std::fabs(view.zoom() - 64.0) < 1e-6);
    CHECK(viewZoomSignals == 2 && controlZoomSignals == 0);
    CHECK(zc.zoomCombo()->currentText() == QStringLiteral("6400%"));

    // Fit width vs Fit window vs Actual pixels are distinct on a tall 1000x1400 page in 800x600 view.
    view.fitToWindow();
    const double fitWin = view.zoom();
    view.fitToWidth();
    const double fitW = view.zoom();
    view.actualSize();
    const double act = view.zoom();
    CHECK(fitWin < fitW && fitW < act && std::fabs(act - 1.0) < 1e-6);

    // Clearing the page restores EmptyState cleanly.
    view.clear();
    CHECK(!view.hasImage() && view.emptyState()->isVisible());
}

void testStatusInfoBarUnit() {
    StatusInfoBar bar;
    bar.resize(1280, 28);
    bar.show();
    QApplication::processEvents();

    CHECK(bar.readoutText() == QStringLiteral("No document"));
    CHECK(!bar.zoomControl()->controlsEnabled());
    CHECK(!bar.isPreviewBannerVisible());

    // High-frequency readout updates never change height or child widget count.
    const int initHeight = bar.height();
    const int initChildren = bar.findChildren<QWidget*>().size();
    for (int i = 0; i < 300; ++i) {
        bar.setReadout(QStringLiteral("x %1.0 mm  y 40.0 mm    C 100  M 0  Y 0  K 0    TAC 100%").arg(i));
    }
    CHECK(bar.height() == initHeight);
    CHECK(bar.findChildren<QWidget*>().size() == initChildren);

    // Temporary message overrides display then reverts on clearMessage().
    bar.showMessage(QStringLiteral("Rendering page 1..."), 0);
    CHECK(bar.currentDisplayMessage() == QStringLiteral("Rendering page 1..."));
    bar.clearMessage();
    CHECK(bar.currentDisplayMessage().contains(QStringLiteral("TAC 100%")));

    // Document metadata & proof profile (never claiming document color space).
    bar.setDocumentInfo(QStringLiteral("test.pdf"), 2, 5, 595.3, 841.9);
    CHECK(bar.pageInfoText() == QStringLiteral("Page 2 / 5"));
    CHECK(bar.dimensionsText() == QStringLiteral("595.3 x 841.9 pt"));
    CHECK(bar.zoomControl()->controlsEnabled());

    bar.setCmykDisplayProfile(QStringLiteral("ISOcoated_v2_300_eci"),
                              QStringLiteral("C:/profiles/ISOcoated_v2_300_eci.icc"), false);
    CHECK(bar.cmykProfileText().contains(QStringLiteral("Proof:")));

    bar.setPreviewBanner(QStringLiteral("PREVIEW - changes not saved (Ctrl+B: original)"));
    CHECK(bar.isPreviewBannerVisible());
    bar.setDetailPpi(1100);
    CHECK(bar.detailText().contains(QStringLiteral("1100")));
    QApplication::processEvents();

    // Compact 1280 px width: zero horizontal clipping or overlapping visible children.
    QList<QWidget*> visibleKids;
    for (QObject* obj : bar.children()) {
        if (auto* w = qobject_cast<QWidget*>(obj)) {
            if (!w->isVisible()) continue;
            CHECK(w->geometry().right() <= bar.width() + 1);
            visibleKids.append(w);
        }
    }
    for (int i = 0; i < visibleKids.size(); ++i) {
        for (int j = i + 1; j < visibleKids.size(); ++j) {
            CHECK(!visibleKids[i]->geometry().intersects(visibleKids[j]->geometry()));
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressWorkspaceTest");
    QApplication::setApplicationName("LibreXpressWorkspaceTest");
    QSettings().clear();

    auto& theme = ThemeManager::instance();
    theme.initialize(&app);
    theme.setThemeMode(ThemeMode::Light, true);
    theme.setCanvasMode(CanvasBackgroundMode::NeutralGray, true);

    testEmptyStateUnit();
    testZoomControlUnit();
    testPageViewAndZoomSyncNoLoops();
    testStatusInfoBarUnit();

    // === Full MainWindow end-to-end verification & optional Phase 4 screenshot capture =======
    const QString kData = QStringLiteral(PDFFIX_TESTDATA_DIR);
    const QString grabRoot = qEnvironmentVariable("LX_PHASE4_GRAB_DIR");

    // Verify MainWindow does NOT auto-open a stored recent file on startup.
    EmptyState::clearRecentFiles();
    EmptyState::recordRecentFile(kData + QStringLiteral("/cmyk_spot_test.pdf"));

    {
        MainWindow window;
        window.resize(1500, 900);
        window.show();
        settle(150);

        auto* view = window.findChild<PageView*>(QStringLiteral("pageView"));
        auto* statusBar = window.findChild<StatusInfoBar*>(QStringLiteral("statusInfoBar"));
        auto* inks = window.findChild<QTreeWidget*>(QStringLiteral("separationsTree"));
        auto* rasterCombo = window.findChild<QComboBox*>(QStringLiteral("rasterWidth"));
        auto* pageSpin = window.findChild<QSpinBox*>(QStringLiteral("pageSpin"));
        auto* convertSpots = window.findChild<QAction*>(QStringLiteral("actionConvertSpots"));
        auto* beforeAct = window.findChild<QAction*>(QStringLiteral("actionBefore"));
        auto* afterAct = window.findChild<QAction*>(QStringLiteral("actionAfter"));
        CHECK(view && statusBar && inks && rasterCombo && pageSpin && convertSpots && beforeAct &&
              afterAct);
        if (!view || !statusBar || !inks || !rasterCombo || !pageSpin || !convertSpots ||
            !beforeAct || !afterAct) {
            return 1;
        }
        auto* empty = view->emptyState();
        auto* zc = statusBar->zoomControl();
        CHECK(empty && zc);

        // Startup must stay in empty state (never auto-opening recent files).
        CHECK(!view->hasImage() && empty->isVisible());
        CHECK(!zc->controlsEnabled());
        CHECK(empty->recentFiles().size() == 1);

        // Verify ActionRegistry still has zero shortcut conflicts (including new zoom shortcuts).
        CHECK(window.actionRegistry() && window.actionRegistry()->conflictingShortcuts().isEmpty());

        // Failed load leaves EmptyState cleanly visible.
        QTimer::singleShot(120, &window, []() {
            if (QWidget* modal = QApplication::activeModalWidget()) {
                if (auto* mb = qobject_cast<QMessageBox*>(modal)) mb->accept();
                else modal->close();
            }
        });
        window.openPath(kData + QStringLiteral("/definitely_missing_file_xyz.pdf"));
        settle(120);
        CHECK(!view->hasImage() && empty->isVisible());

        const auto saveShot = [&](const QString& subdir, const QString& file, const QImage& img) {
            if (grabRoot.isEmpty()) return;
            QDir dir(QDir(grabRoot).filePath(subdir));
            dir.mkpath(QStringLiteral("."));
            img.save(dir.filePath(file));
        };
        const auto grabWin = [&](const QString& subdir, const QString& file) {
            if (grabRoot.isEmpty()) return;
            saveShot(subdir, file, window.grab().toImage());
        };

        // Capture empty workspace (no recent clutter) and disabled no-document state (with recent list).
        if (!grabRoot.isEmpty()) {
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase4-dark") : QStringLiteral("phase4-light");
                theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
                empty->setRecentFiles({kData + QStringLiteral("/cmyk_spot_test.pdf"),
                                       kData + QStringLiteral("/page_boxes_phase2.pdf")});
                settle(120);
                grabWin(sub, QStringLiteral("disabled_no_document.png"));

                empty->setRecentFiles({});
                settle(120);
                grabWin(sub, QStringLiteral("empty_workspace.png"));
            }
            theme.setThemeMode(ThemeMode::Light, false);
        }

        // Drag-and-drop regression: drop cmyk_spot_test.pdf onto MainWindow.
        {
            QMimeData mime;
            mime.setUrls({QUrl::fromLocalFile(kData + QStringLiteral("/cmyk_spot_test.pdf"))});
            QDragEnterEvent dragEnter(QPoint(500, 400), Qt::CopyAction, &mime, Qt::LeftButton,
                                      Qt::NoModifier);
            QApplication::sendEvent(&window, &dragEnter);
            CHECK(dragEnter.isAccepted());
            QDropEvent drop(QPointF(500, 400), Qt::CopyAction, &mime, Qt::LeftButton,
                            Qt::NoModifier);
            QApplication::sendEvent(&window, &drop);
        }
        CHECK(waitFor([&] { return inks->topLevelItemCount() == 6 && view->hasImage(); }, 30000));
        settle(250);

        CHECK(!empty->isVisible());
        CHECK(zc->controlsEnabled());
        CHECK(statusBar->pageInfoText() == QStringLiteral("Page 1 / 1"));
        CHECK(statusBar->dimensionsText() == QStringLiteral("595.3 x 841.9 pt"));

        // Changing zoom via ZoomControl updates PageView WITHOUT altering base raster width.
        const int rasterBefore = rasterCombo->currentIndex();
        zc->zoomCombo()->lineEdit()->setText(QStringLiteral("50%"));
        QKeyEvent enterKey(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(zc->zoomCombo()->lineEdit(), &enterKey);
        settle(100);
        CHECK(std::fabs(view->zoom() - 0.5) < 1e-4);
        CHECK(rasterCombo->currentIndex() == rasterBefore);

        zc->actualSizeButton()->click();
        settle(100);
        CHECK(std::fabs(view->zoom() - 1.0) < 1e-4);

        zc->zoomCombo()->lineEdit()->setText(QStringLiteral("200%"));
        QApplication::sendEvent(zc->zoomCombo()->lineEdit(), &enterKey);
        settle(100);
        CHECK(std::fabs(view->zoom() - 2.0) < 1e-4);

        zc->fitWindowButton()->click();
        settle(100);
        CHECK(view->zoom() < 1.0);

        // Capture Phase 4 loaded workspace, zoom 50/100/200/fit, cursor readout, custom canvas, 1280px, HiDPI.
        if (!grabRoot.isEmpty()) {
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase4-dark") : QStringLiteral("phase4-light");
                theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
                theme.setCanvasMode(CanvasBackgroundMode::NeutralGray, false);
                window.resize(1500, 900);

                zc->fitWindowButton()->click();
                settle(140);
                grabWin(sub, QStringLiteral("loaded_workspace.png"));
                grabWin(sub, QStringLiteral("zoom_fit.png"));

                // 200% HiDPI status bar + ZoomControl capture.
                saveShot(sub, QStringLiteral("hidpi_200_workspace.png"),
                         renderWidgetAtDpr(statusBar, 2.0));

                // Zoom 50%, 100% (Actual pixels), 200%.
                view->setZoom(0.5);
                settle(120);
                grabWin(sub, QStringLiteral("zoom_50.png"));

                zc->actualSizeButton()->click();
                settle(120);
                grabWin(sub, QStringLiteral("zoom_100_actual.png"));

                view->setZoom(2.0);
                settle(120);
                grabWin(sub, QStringLiteral("zoom_200.png"));

                // Cursor ink readout over the Cyan patch center (~12.8% width, ~21% height).
                zc->fitWindowButton()->click();
                settle(120);
                const QRectF pr = view->pageWidgetRect();
                const QPointF cyanPt(pr.left() + pr.width() * 0.128,
                                     pr.top() + pr.height() * 0.21);
                QMouseEvent moveEv(QEvent::MouseMove, cyanPt, cyanPt, Qt::NoButton, Qt::NoButton,
                                   Qt::NoModifier);
                QApplication::sendEvent(view, &moveEv);
                settle(100);
                CHECK(statusBar->readoutText().contains(QStringLiteral("C 100%")) &&
                      statusBar->readoutText().contains(QStringLiteral("TAC 100%")));
                grabWin(sub, QStringLiteral("cursor_ink_readout.png"));

                // Custom canvas background (#3B4A5A) — untouched PDF raster.
                theme.setCustomCanvasColor(QColor(QStringLiteral("#3B4A5A")), false);
                settle(120);
                grabWin(sub, QStringLiteral("custom_canvas_bg.png"));
                theme.setCanvasMode(CanvasBackgroundMode::NeutralGray, false);

                // 1280 px compact window width.
                window.resize(1280, 800);
                zc->fitWindowButton()->click();
                settle(140);
                grabWin(sub, QStringLiteral("width_1280px.png"));
                window.resize(1500, 900);
            }

            // Before / After Preview banner in Light & Dark.
            convertSpots->trigger();
            afterAct->trigger();
            CHECK(waitFor([&] { return statusBar->isPreviewBannerVisible() && inks->topLevelItemCount() == 4; }, 60000));
            settle(160);
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase4-dark") : QStringLiteral("phase4-light");
                theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
                settle(140);
                grabWin(sub, QStringLiteral("before_after_preview.png"));
            }
            beforeAct->trigger();
            CHECK(waitFor([&] { return !statusBar->isPreviewBannerVisible() && inks->topLevelItemCount() == 6; }, 30000));
            for (auto* b : window.findChildren<QPushButton*>()) {
                if (b->text() == QStringLiteral("Clear")) {
                    b->click();
                    break;
                }
            }
            theme.setThemeMode(ThemeMode::Light, false);
            settle(120);
        }

        // Document replacement & multi-page transitions update StatusInfoBar cleanly.
        window.openPath(kData + QStringLiteral("/bleed_mixed_2page.pdf"));
        CHECK(waitFor([&] { return statusBar->pageInfoText() == QStringLiteral("Page 1 / 2"); }, 30000));
        settle(150);
        CHECK(pageSpin->isEnabled() && pageSpin->maximum() == 2);
        pageSpin->setValue(2);
        CHECK(waitFor([&] { return statusBar->pageInfoText() == QStringLiteral("Page 2 / 2"); }, 30000));
        settle(150);
    }

    QSettings().clear();
    if (g_failures == 0) std::printf("workspace_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
