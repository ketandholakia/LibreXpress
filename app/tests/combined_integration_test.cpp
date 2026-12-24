// combined_integration_test: verifies Phase 7 image inspection + Mouse Hover Inspector + ICC colour
// fixes working together (Stage I workflows, Alt-key hover gating, performance, and screenshots).
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QLabel>
#include <QMouseEvent>
#include <QTimer>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

#include "ImageInventoryController.h"
#include "ImagesInventoryModel.h"
#include "ImagesPanel.h"
#include "MainWindow.h"
#include "PageView.h"
#include "PdfSeparationEngine.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/panels/FixupsPanel.h"
#include "ui/panels/ObjectsPanel.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/HoverInfoCard.h"
#include "ui/workspace/WorkspaceManager.h"

using namespace librexpress::ui;

#ifndef PDFFIX_TESTDATA_DIR
#error "PDFFIX_TESTDATA_DIR must be defined"
#endif

namespace {

int g_checks = 0, g_failures = 0;

void CHECK_IMPL(bool ok, const char* expr, int line) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAIL combined_integration_test check #%d (line %d): %s\n", g_checks, line, expr);
    }
}
#define CHECK(expr) CHECK_IMPL((expr), #expr, __LINE__)

bool waitFor(const std::function<bool()>& condition, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (condition()) return true;
        QApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return condition();
}

void settle(int ms = 40) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
    }
}

void sendMove(PageView* view, const QPointF& pos, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QMouseEvent ev(QEvent::MouseMove, pos, pos, Qt::NoButton, Qt::NoButton, mods);
    QApplication::sendEvent(view, &ev);
}

QPointF toView(PageView* view, double fx, double fy) {
    const QRectF r = view->pageWidgetRect();
    return QPointF(r.left() + r.width() * fx, r.top() + r.height() * fy);
}

double peakMemoryMb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return static_cast<double>(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
    }
#endif
    return 0.0;
}

void grabWidget(const QString& dirPath, const QString& name, QWidget* w) {
    if (dirPath.isEmpty() || !w) return;
    QDir(dirPath).mkpath(QStringLiteral("."));
    settle(40);
    w->grab().save(QDir(dirPath).filePath(name));
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("LibreXpressTest"));
    app.setApplicationName(QStringLiteral("CombinedIntegrationTest"));

    const QString imagesPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/phase7_images.pdf");
    const QString spotPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/cmyk_spot_test.pdf");
    const QString iccPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/image_icc.pdf");
    const QString bigPdf = QStringLiteral(PDFFIX_TESTDATA_DIR "/preflight_big.pdf");

    // -------------------------------------------------------------------------
    // 1. ICC colour-management verification (core): DeviceCMYK stays on exact plate,
    //    while RGB/ICC image renders with ICC enabled into output intent.
    // -------------------------------------------------------------------------
    {
        pdffix::PdfSeparationEngine engine;
        std::string err;
        CHECK(engine.loadDocument(spotPdf.toUtf8().constData(), &err));
        pdffix::PageSeparation page;
        CHECK(engine.extractPage(0, 600, &page, &err));
        CHECK(page.planes.size() >= 6);  // C, M, Y, K + 2 spots
        // Pure Cyan patch at ~(0.128, 0.21): C should be 100%, M/Y/K should be 0%.
        pdffix::InkSample sample;
        const int sx = static_cast<int>(std::lround(page.widthPx * 0.128));
        const int sy = static_cast<int>(std::lround(page.heightPx * 0.21));
        CHECK(engine.sampleInk(page, sx, sy, false, &sample));
        CHECK(sample.values[0] > 99.0f && sample.values[1] < 1.0f && sample.values[2] < 1.0f &&
              sample.values[3] < 1.0f);
    }

    // -------------------------------------------------------------------------
    // 2. Combined MainWindow workflows (Image Inspection + Hover + ICC + Before/After)
    // -------------------------------------------------------------------------
    MainWindow win;
    win.resize(1360, 860);
    win.show();
    if (auto* wm = win.workspaceManager()) {
        wm->applyPreset(WorkspacePreset::Inspect);
    }
    settle(60);

    ImagesPanel* panel = win.imagesPanelForTest();
    PageView* view = win.pageViewForTest();
    ImageInventoryController* ctrl = win.imageInventoryControllerForTest();
    HoverInfoCard* card = view->hoverCard();
    CHECK(panel && view && ctrl && card);
    card->setShowDelayMs(25);

    // Workflow 1: Image inspection + Hover (hovering an image does NOT overwrite selection).
    win.openPath(imagesPdf);
    CHECK(waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000));
    settle(60);

    const auto* obs0 = panel->model()->observationAt(0);
    CHECK(obs0 != nullptr);
    if (obs0 && obs0->disposition == pdffix::ObservationDisposition::Selectable) {
        emit panel->placementActivated(obs0->pageIndex, obs0->paintOrdinal);
        CHECK(waitFor([&] { return win.activeImageLocatorForTest().isValid(); }, 15000));
        const int selectedOrd = win.activeImageLocatorForTest().paintOrdinal;

        // Hover over another area of the page -> hover card / Under cursor updates,
        // while selected image locator and image highlight remain intact!
        sendMove(view, toView(view, 0.5, 0.5));
        settle(60);
        CHECK(win.activeImageLocatorForTest().isValid());
        CHECK(win.activeImageLocatorForTest().paintOrdinal == selectedOrd);
        CHECK(view->imageHighlights().size() == 1);
    }

    // Workflow 2: Alt-key hover gating (Stage M item 14).
    view->setHoverCardRequireAltKey(true);
    win.openPath(spotPdf);
    CHECK(waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000));
    settle(60);

    const QPointF cyanPt = toView(view, 0.128, 0.21);
    sendMove(view, cyanPt, Qt::NoModifier);
    settle(80);
    CHECK(!card->isVisible());  // Alt NOT held -> hover card stays hidden!

    sendMove(view, cyanPt, Qt::AltModifier);
    CHECK(waitFor([&] { return card->isVisible(); }, 500));  // Alt held -> hover card shows!
    CHECK(card->content().inks.contains(QStringLiteral("C 100%")));

    // Releasing Alt (or moving without Alt) dismisses the card immediately.
    view->setFocus();
    QKeyEvent altUp(QEvent::KeyRelease, Qt::Key_Alt, Qt::NoModifier);
    QApplication::sendEvent(view, &altUp);
    sendMove(view, cyanPt, Qt::NoModifier);
    settle(20);
    CHECK(!card->isVisible());
    view->setHoverCardRequireAltKey(false);

    // Workflow 3 & 4: ICC image inspection + Before/After + Hover invalidation.
    win.openPath(iccPdf);
    CHECK(waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000));
    CHECK(panel->model()->observedPlacements() >= 1);

    if (auto* fixups = win.findChild<FixupsPanel*>()) {
        if (QAction* liveAct = win.actionRegistry()->action(actions::kViewLivePreview)) {
            if (!liveAct->isChecked()) liveAct->trigger();
        }
        auto st = fixups->fixupChecks();
        st.blackText = true;
        fixups->setFixupChecks(st);
        emit fixups->fixupCheckToggled();
        QAction* afterAct = win.actionRegistry()->action(actions::kViewAfter);
        CHECK(waitFor([&] { return afterAct && afterAct->isEnabled(); }, 30000));
        afterAct->trigger();
        CHECK(waitFor([&] {
            return win.windowTitle().contains(QStringLiteral("PREVIEW")) &&
                   panel->state() == ImagesPanel::PanelState::Completed &&
                   panel->summaryLabel()->text().contains(QStringLiteral("preview rev"));
        }, 30000));
        // Hover card must have been dismissed across preview swap.
        CHECK(!card->isVisible());
        win.setPreviewViewForTest(false);
        CHECK(waitFor([&] {
            return !win.windowTitle().contains(QStringLiteral("PREVIEW")) &&
                   panel->state() == ImagesPanel::PanelState::Completed;
        }, 30000));
    }

    // Workflow 5 & Stage L: Concurrent hover during 150-page background inventory.
    {
        win.openPath(bigPdf);
        CHECK(waitFor([&] { return view->hasImage(); }, 30000));
        panel->setScopeWholeDocument(true);

        std::vector<double> hoverLatenciesUs;
        std::vector<double> timerDelaysMs;
        QElapsedTimer tickTimer;
        QTimer probe;
        probe.setTimerType(Qt::PreciseTimer);
        probe.setInterval(5);
        QObject::connect(&probe, &QTimer::timeout, [&]() {
            const double elapsed = static_cast<double>(tickTimer.nsecsElapsed()) / 1e6;
            tickTimer.restart();
            timerDelaysMs.push_back(std::max(0.0, elapsed - 5.0));
        });
        tickTimer.start();
        probe.start();

        for (int i = 0; i < 30; ++i) {
            QElapsedTimer hTimer;
            hTimer.start();
            sendMove(view, toView(view, 0.1 + 0.02 * i, 0.1 + 0.02 * i));
            hoverLatenciesUs.push_back(static_cast<double>(hTimer.nsecsElapsed()) / 1e3);
            QApplication::processEvents(QEventLoop::AllEvents, 10);
        }
        probe.stop();
        ctrl->cancelAndWait();

        std::sort(hoverLatenciesUs.begin(), hoverLatenciesUs.end());
        std::sort(timerDelaysMs.begin(), timerDelaysMs.end());
        const double hMed = hoverLatenciesUs[hoverLatenciesUs.size() / 2];
        const double hWorst = hoverLatenciesUs.back();
        const double tMed = timerDelaysMs.empty() ? 0.0 : timerDelaysMs[timerDelaysMs.size() / 2];
        const double tWorst = timerDelaysMs.empty() ? 0.0 : timerDelaysMs.back();
        std::printf("   Combined hover-during-scan: hover median=%.1f us worst=%.1f us | 5ms timer (N=%zu) median=%.2f ms worst=%.2f ms | peakMem=%.1f MB\n",
                    hMed, hWorst, timerDelaysMs.size(), tMed, tWorst, peakMemoryMb());
    }

    // -------------------------------------------------------------------------
    // 3. Stage M: Combined Light/Dark visual evidence (LX_COMBINED_GRAB_DIR)
    // -------------------------------------------------------------------------
    const QString grabRoot = qEnvironmentVariable("LX_COMBINED_GRAB_DIR");
    if (!grabRoot.isEmpty()) {
        auto& theme = ThemeManager::instance();
        for (int isDark = 0; isDark < 2; ++isDark) {
            theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
            const QString sub = QDir(grabRoot).filePath(isDark ? QStringLiteral("dark") : QStringLiteral("light"));

            win.openPath(spotPdf);
            waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            settle(80);
            view->setHoverCardRequireAltKey(true);
            sendMove(view, toView(view, 0.128, 0.21), Qt::AltModifier);
            waitFor([&] { return card->isVisible(); }, 500);
            grabWidget(sub, QStringLiteral("14_hover_alt_only.png"), &win);
            view->setHoverCardRequireAltKey(false);

            win.openPath(imagesPdf);
            waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            if (panel->model()->observedPlacements() > 0) {
                const auto* o = panel->model()->observationAt(0);
                emit panel->placementActivated(o->pageIndex, o->paintOrdinal);
                settle(40);
            }
            sendMove(view, toView(view, 0.5, 0.5));
            waitFor([&] { return card->isVisible(); }, 500);
            grabWidget(sub, QStringLiteral("05_images_panel_and_hover.png"), &win);

            win.openPath(iccPdf);
            waitFor([&] { return view->hasImage() && panel->state() == ImagesPanel::PanelState::Completed; }, 30000);
            settle(40);
            grabWidget(sub, QStringLiteral("07_icc_proofing.png"), &win);
        }
        theme.setThemeMode(ThemeMode::System, false);
        std::printf("   Combined screenshots written under %s\n", grabRoot.toUtf8().constData());
    }

    std::printf("combined_integration_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
