// Phase 2 automated verification for:
// - SegmentedControl mutual exclusivity, disabled handling, keyboard nav, focus, accessibility
// - ActionRegistry uniqueness, metadata, shortcut preservation, zero conflicts, menu/toolbar sharing
// - Toolbar 6-group structure, IconsOnly / IconsAndText / Compact persistence and label retention
// - 1280 px toolbar width fit and stateV2 backward compatibility with mainToolBar objectName
// - Before / After / independent Live Preview functional regression with an open PDF
// - Optional Phase 2 visual evidence capture when LX_PHASE2_GRAB_DIR is set
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>

#include <cstdio>

#include "MainWindow.h"
#include "PageView.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/icons/IconProvider.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/SegmentedControl.h"
#include "ui/widgets/ToolbarGroup.h"
#include "ui/workspace/WorkspaceManager.h"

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

void settle(int ms = 200) {
    waitFor([] { return false; }, ms);
}

void sendKey(QWidget* target, Qt::Key key) {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(target, &release);
}

void clickAt(QWidget* target, const QPoint& pos) {
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(pos), QPointF(pos), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(target, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(pos), QPointF(pos), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(target, &release);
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

void testSegmentedControlStandalone() {
    SegmentedControl seg;
    seg.setAccessibleName(QStringLiteral("View mode"));
    seg.addSegment(QStringLiteral("Before"), QStringLiteral("Original view"), QStringLiteral("Before view"));
    seg.addSegment(QStringLiteral("After"), QStringLiteral("Preview view"), QStringLiteral("After view"));
    seg.addSegment(QStringLiteral("Split"), QStringLiteral("Split view"), QStringLiteral("Split view"));
    seg.resize(seg.sizeHint());
    seg.show();

    CHECK(seg.segmentCount() == 3);
    CHECK(seg.currentIndex() == 0);
    CHECK(seg.focusPolicy() == Qt::StrongFocus);
    CHECK(!seg.accessibleName().isEmpty());
    CHECK(seg.segmentAccessibleName(0) == QStringLiteral("Before view"));
    CHECK(seg.segmentToolTip(1) == QStringLiteral("Preview view"));

    int changes = 0;
    QObject::connect(&seg, &SegmentedControl::currentIndexChanged, [&](int) { ++changes; });

    // Disable middle segment; keyboard Right must skip index 1 and land on index 2.
    seg.setSegmentEnabled(1, false);
    CHECK(!seg.isSegmentEnabled(1));
    sendKey(&seg, Qt::Key_Right);
    CHECK(seg.currentIndex() == 2);
    CHECK(changes == 1);

    // Clicking disabled middle segment must be ignored.
    clickAt(&seg, QPoint(seg.width() / 2, seg.height() / 2));
    CHECK(seg.currentIndex() == 2);

    // Left skips disabled index 1 back to 0.
    sendKey(&seg, Qt::Key_Left);
    CHECK(seg.currentIndex() == 0);

    // Re-enable index 1, Home/End/Space/Right work cleanly.
    seg.setSegmentEnabled(1, true);
    sendKey(&seg, Qt::Key_Right);
    CHECK(seg.currentIndex() == 1);
    sendKey(&seg, Qt::Key_End);
    CHECK(seg.currentIndex() == 2);
    sendKey(&seg, Qt::Key_Home);
    CHECK(seg.currentIndex() == 0);

    // Compact mode shrinks width while keeping labels intact.
    const int normalW = seg.sizeHint().width();
    seg.setCompact(true);
    CHECK(seg.isCompact());
    CHECK(seg.sizeHint().width() <= normalW);
    CHECK(seg.segmentLabel(0) == QStringLiteral("Before"));
    CHECK(seg.segmentLabel(1) == QStringLiteral("After"));
}

void testActionRegistryUniqueness() {
    ActionRegistry reg;
    QAction* a1 = reg.registerAction({
        QStringLiteral("test.one"), QStringLiteral("&One"), QStringLiteral("One"),
        QStringLiteral("folder-open"), QKeySequence(Qt::CTRL | Qt::Key_1),
        QStringLiteral("First action"), QStringLiteral("Action one"),
    });
    CHECK(a1 != nullptr);
    CHECK(reg.count() == 1);
    CHECK(reg.action(QStringLiteral("test.one")) == a1);

    // Duplicate ID and empty ID must be rejected.
    CHECK(reg.registerAction({QStringLiteral("test.one"), QStringLiteral("Dup")}) == nullptr);
    CHECK(reg.registerAction({QString(), QStringLiteral("Empty")}) == nullptr);
    CHECK(reg.count() == 1);

    // Conflicting shortcut detection works.
    QAction* a2 = reg.registerAction({
        QStringLiteral("test.two"), QStringLiteral("&Two"), QStringLiteral("Two"),
        QString(), QKeySequence(Qt::CTRL | Qt::Key_1),
    });
    CHECK(a2 != nullptr);
    CHECK(!reg.conflictingShortcuts().isEmpty());
}

void testStateV2BackwardCompatibility() {
    // Simulate a legacy stateV2 saved when the app used a single "toolsDockV2" Tools dock.
    // The modern app must preserve the stateV2 settings value untouched and safely fall back
    // to the Default workspace with all four independent docks accessible.
    QByteArray legacyState;
    {
        QMainWindow legacy;
        auto* bar = legacy.addToolBar(QStringLiteral("Main"));
        bar->setMovable(false);
        auto* dock = new QDockWidget(QStringLiteral("Tools"), &legacy);
        dock->setObjectName(QStringLiteral("toolsDockV2"));
        legacy.addDockWidget(Qt::LeftDockWidgetArea, dock);
        legacy.resize(1400, 860);
        legacyState = legacy.saveState();
    }
    CHECK(!legacyState.isEmpty());

    QSettings settings;
    settings.setValue("window/stateV2", legacyState);
    // No stateV3: MainWindow must NOT apply the incompatible legacy topology.
    settings.remove(QString::fromLatin1(
        librexpress::ui::WorkspaceManager::kStateV3Key));
    settings.sync();
    CHECK(settings.value("window/stateV2").toByteArray() == legacyState);

    MainWindow win;
    win.resize(1400, 860);
    win.show();
    QApplication::processEvents();
    // Legacy toolsDockV2 is intentionally gone (independent docks replaced it)...
    CHECK(win.findChild<QDockWidget*>(QStringLiteral("toolsDockV2")) == nullptr);
    // ...but the toolbar is still valid and all four tool docks exist and are visible.
    auto* bar = win.findChild<QToolBar*>(QStringLiteral("mainToolBar"));
    CHECK(bar != nullptr);
    if (bar) CHECK(win.toolBarArea(bar) == Qt::TopToolBarArea);
    if (auto* wm = win.workspaceManager()) {
        CHECK(wm->docks().size() == 7);
        bool anyVisible = false;
        for (QDockWidget* d : wm->docks()) {
            anyVisible = anyVisible || (d && d->isVisible());
            CHECK(d != nullptr);
        }
        CHECK(anyVisible);
    }
    // stateV2 must still be present after construction (never deleted).
    CHECK(QSettings().value("window/stateV2").toByteArray() == legacyState);
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressPhase2Test");
    QApplication::setApplicationName("LibreXpressPhase2Test");
    QSettings().clear();

    auto& theme = ThemeManager::instance();
    theme.initialize(&app);
    theme.setThemeMode(ThemeMode::Light, true);
    theme.setCanvasMode(CanvasBackgroundMode::NeutralGray, true);

    testSegmentedControlStandalone();
    testActionRegistryUniqueness();
    testStateV2BackwardCompatibility();

    // === Toolbar display mode enum round-trip & invalid fallback =============================
    for (ToolbarDisplayMode m : {ToolbarDisplayMode::IconsOnly, ToolbarDisplayMode::IconsAndText,
                                 ToolbarDisplayMode::Compact}) {
        bool ok = false;
        CHECK(ToolbarGroup::toolbarModeFromString(ToolbarGroup::toolbarModeToString(m), &ok) == m && ok);
    }
    {
        bool ok = true;
        CHECK(ToolbarGroup::toolbarModeFromString(QStringLiteral("invalid-mode"), &ok) ==
                  ToolbarDisplayMode::IconsAndText &&
              !ok);
    }

    // === Full MainWindow verification =======================================================
    {
        QSettings().setValue(ToolbarGroup::kToolbarModeKey, QStringLiteral("bad-saved-mode"));
        MainWindow window;
        window.resize(1500, 900);
        window.show();
        settle(150);

        // Invalid persisted toolbar mode falls back safely to IconsAndText.
        CHECK(window.toolbarDisplayMode() == ToolbarDisplayMode::IconsAndText);

        // 1. ActionRegistry audit: unique IDs, no conflicting shortcuts, valid icons & metadata.
        const ActionRegistry* reg = window.actionRegistry();
        CHECK(reg != nullptr);
        if (!reg) return 1;
        CHECK(reg->count() >= 25);
        CHECK(reg->conflictingShortcuts().isEmpty());

        for (const QString& id : reg->allIds()) {
            const QAction* act = reg->action(id);
            const ActionSpec* sp = reg->spec(id);
            CHECK_MSG(act != nullptr && sp != nullptr, qPrintable(id));
            if (!act || !sp) continue;
            CHECK_MSG(!act->toolTip().isEmpty(), qPrintable(id));
            CHECK_MSG(!act->property(ActionRegistry::kPropAccessibleName).toString().isEmpty(),
                      qPrintable(id));
            if (!sp->iconName.isEmpty()) {
                CHECK_MSG(IconProvider::hasIcon(sp->iconName), qPrintable(id));
                CHECK_MSG(!act->icon().isNull(), qPrintable(id));
            }
        }

        // Preserve every existing keyboard shortcut.
        CHECK(reg->action(actions::kFileOpen)->shortcut() == QKeySequence::Open);
        CHECK(reg->action(actions::kFileQuit)->shortcut() == QKeySequence::Quit);
        CHECK(reg->action(actions::kViewFit)->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_0));
        CHECK(reg->action(actions::kViewActual)->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_1));
        CHECK(reg->action(actions::kSelectSameFill)->shortcut() ==
              QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F));
        CHECK(reg->action(actions::kSelectSameStroke)->shortcut() ==
              QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
        CHECK(reg->action(actions::kSelectClear)->shortcut() == QKeySequence(Qt::Key_Escape));
        CHECK(reg->action(actions::kEditReplaceColor)->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_R));
        CHECK(reg->action(actions::kEditSaveReplacements)->shortcut() ==
              QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A));
        CHECK(reg->action(actions::kViewToggleBeforeAfter)->shortcut() ==
              QKeySequence(Qt::CTRL | Qt::Key_B));

        // Menu and toolbar share exact same QAction instances (no duplicates).
        auto* bar = window.findChild<QToolBar*>(QStringLiteral("mainToolBar"));
        auto* seg = window.findChild<SegmentedControl*>(QStringLiteral("compareSegmentedControl"));
        CHECK(bar != nullptr && seg != nullptr);
        if (!bar || !seg) return 1;

        QAction* openAct = reg->action(actions::kFileOpen);
        bool openInMenu = false;
        for (QAction* top : window.menuBar()->actions()) {
            if (QMenu* m = top->menu()) {
                if (m->actions().contains(openAct)) openInMenu = true;
            }
        }
        bool openInToolbar = false;
        for (auto* btn : bar->findChildren<QToolButton*>()) {
            if (btn->defaultAction() == openAct) openInToolbar = true;
        }
        CHECK(openInMenu && openInToolbar);

        // All 6 logical toolbar groups exist.
        const char* groupNames[] = {
            "toolbarGroupFile",       "toolbarGroupNavigation", "toolbarGroupSelection",
            "toolbarGroupComparison", "toolbarGroupRaster",     "toolbarGroupProfile",
        };
        for (const char* name : groupNames) {
            CHECK_MSG(window.findChild<ToolbarGroup*>(QLatin1String(name)) != nullptr, name);
        }

        // Comparison group: Before & After mutually exclusive inside SegmentedControl;
        // Live Preview is an independent checkable QToolButton NOT in Before/After's QActionGroup.
        QAction* beforeAct = reg->action(actions::kViewBefore);
        QAction* afterAct = reg->action(actions::kViewAfter);
        QAction* liveAct = reg->action(actions::kViewLivePreview);
        QAction* toggleAct = reg->action(actions::kViewToggleBeforeAfter);
        CHECK(beforeAct && afterAct && liveAct && toggleAct);
        CHECK(seg->segmentCount() == 2);
        CHECK(seg->segmentAction(0) == beforeAct && seg->segmentAction(1) == afterAct);
        CHECK(beforeAct->actionGroup() != nullptr && beforeAct->actionGroup() == afterAct->actionGroup());
        CHECK(liveAct->actionGroup() == nullptr);
        CHECK(seg->currentIndex() == 0 && beforeAct->isChecked() && !afterAct->isEnabled());

        // Toggling Live Preview never disturbs Before/After state.
        const bool wasLive = liveAct->isChecked();
        liveAct->setChecked(!wasLive);
        CHECK(beforeAct->isChecked() && !afterAct->isChecked() && seg->currentIndex() == 0);
        liveAct->setChecked(wasLive);

        // Verify all 3 display modes keep critical labels visible and fit within 1280 px width.
        auto* compareGroup = window.findChild<ToolbarGroup*>(QStringLiteral("toolbarGroupComparison"));
        auto* rasterGroup = window.findChild<ToolbarGroup*>(QStringLiteral("toolbarGroupRaster"));
        auto* profileGroup = window.findChild<ToolbarGroup*>(QStringLiteral("toolbarGroupProfile"));
        auto* fileGroup = window.findChild<ToolbarGroup*>(QStringLiteral("toolbarGroupFile"));
        CHECK(compareGroup && rasterGroup && profileGroup && fileGroup);

        window.resize(1280, 800);
        settle(120);
        for (ToolbarDisplayMode mode : {ToolbarDisplayMode::IconsOnly, ToolbarDisplayMode::IconsAndText,
                                        ToolbarDisplayMode::Compact}) {
            window.setToolbarDisplayMode(mode, true);
            settle(100);
            CHECK(window.toolbarDisplayMode() == mode);
            // Critical labels stay visible in every mode (Amendment 3).
            CHECK(seg->isVisible() && seg->segmentLabel(0) == QStringLiteral("Before") &&
                  seg->segmentLabel(1) == QStringLiteral("After"));
            CHECK(!compareGroup->buttons().isEmpty() &&
                  compareGroup->buttons().first()->toolButtonStyle() == Qt::ToolButtonTextBesideIcon);
            for (auto* lbl : rasterGroup->findChildren<QLabel*>()) CHECK(lbl->isVisible());
            for (auto* lbl : profileGroup->findChildren<QLabel*>()) CHECK(lbl->isVisible());

            // Secondary actions respect display mode.
            auto* openBtn = fileGroup->buttons().first();
            if (mode == ToolbarDisplayMode::IconsAndText) {
                CHECK(openBtn->toolButtonStyle() == Qt::ToolButtonTextBesideIcon);
            } else {
                CHECK(openBtn->toolButtonStyle() == Qt::ToolButtonIconOnly);
            }

            // Usability at 1280 px width: every group fits inside the toolbar without clipping.
            for (const char* name : groupNames) {
                auto* g = window.findChild<ToolbarGroup*>(QLatin1String(name));
                CHECK_MSG(g && g->isVisible() && g->geometry().right() <= bar->width(), name);
            }
        }

        // Persist Compact mode and verify a new MainWindow restores it cleanly.
        window.setToolbarDisplayMode(ToolbarDisplayMode::Compact, true);
        {
            MainWindow second;
            CHECK(second.toolbarDisplayMode() == ToolbarDisplayMode::Compact);
        }
        window.setToolbarDisplayMode(ToolbarDisplayMode::IconsAndText, true);

        // === Before / After / Live Preview regression with a loaded PDF ======================
        window.resize(1500, 900);
        auto* view = window.findChild<PageView*>(QStringLiteral("pageView"));
        auto* inks = window.findChild<QTreeWidget*>(QStringLiteral("separationsTree"));
        auto* rules = window.findChild<QListWidget*>(QStringLiteral("rulesList"));
        auto* convertSpots = reg->action(actions::kEditConvertSpots);
        CHECK(view && inks && rules && convertSpots);

        const QString kData = QStringLiteral(PDFFIX_TESTDATA_DIR);
        window.openPath(kData + QStringLiteral("/cmyk_spot_test.pdf"));
        CHECK(waitFor([&] { return inks->topLevelItemCount() == 6 && view->hasImage(); }, 30000));
        settle(250);

        CHECK(seg->currentIndex() == 0 && !seg->isSegmentEnabled(1));

        // Capture Phase 2 screenshots if requested.
        const QString grabRoot = qEnvironmentVariable("LX_PHASE2_GRAB_DIR");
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

        if (!grabRoot.isEmpty()) {
            // Light & Dark x 3 display modes (PDF loaded, Before selected, Live on, After disabled).
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase2-dark") : QStringLiteral("phase2-light");
                theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
                window.resize(1500, 900);

                window.setToolbarDisplayMode(ToolbarDisplayMode::IconsOnly, false);
                settle(140);
                grabWin(sub, QStringLiteral("toolbar_icons_only.png"));

                window.setToolbarDisplayMode(ToolbarDisplayMode::IconsAndText, false);
                settle(140);
                grabWin(sub, QStringLiteral("toolbar_icons_and_text.png"));

                window.setToolbarDisplayMode(ToolbarDisplayMode::Compact, false);
                settle(140);
                grabWin(sub, QStringLiteral("toolbar_compact.png"));

                // 1280 px width check (widest mode: Icons and text).
                window.setToolbarDisplayMode(ToolbarDisplayMode::IconsAndText, false);
                window.resize(1280, 800);
                settle(140);
                grabWin(sub, QStringLiteral("toolbar_1280px.png"));

                // High-DPI 200% toolbar capture.
                saveShot(sub, QStringLiteral("toolbar_hidpi_200.png"), renderWidgetAtDpr(bar, 2.0));

                // Live Preview OFF vs ON (Before selected, After disabled).
                window.resize(1500, 900);
                liveAct->setChecked(false);
                settle(120);
                grabWin(sub, QStringLiteral("pdf_before_live_off.png"));
                liveAct->setChecked(true);
                settle(120);
                grabWin(sub, QStringLiteral("pdf_before_live_on.png"));

                // Disabled action states screenshot (temporarily disable Selection actions alongside disabled After/pageSpin).
                QAction* sf = reg->action(actions::kSelectSameFill);
                QAction* ss = reg->action(actions::kSelectSameStroke);
                QAction* cl = reg->action(actions::kSelectClear);
                sf->setEnabled(false);
                ss->setEnabled(false);
                cl->setEnabled(false);
                settle(120);
                saveShot(sub, QStringLiteral("disabled_states.png"), bar->grab().toImage());
                sf->setEnabled(true);
                ss->setEnabled(true);
                cl->setEnabled(true);
            }
            theme.setThemeMode(ThemeMode::Light, false);
            window.setToolbarDisplayMode(ToolbarDisplayMode::IconsAndText, false);
            window.resize(1500, 900);
            settle(150);
        }

        // Trigger a pending rule -> After becomes enabled in SegmentedControl.
        convertSpots->trigger();
        CHECK(rules->count() == 1);
        CHECK(afterAct->isEnabled() && seg->isSegmentEnabled(1));

        // Activate After via SegmentedControl keyboard Right arrow.
        seg->setFocus();
        sendKey(seg, Qt::Key_Right);
        CHECK(waitFor([&] { return window.windowTitle().contains("PREVIEW") && inks->topLevelItemCount() == 4; }, 60000));
        CHECK(seg->currentIndex() == 1 && afterAct->isChecked() && !beforeAct->isChecked());
        settle(200);

        if (!grabRoot.isEmpty()) {
            theme.setThemeMode(ThemeMode::Light, false);
            settle(140);
            grabWin(QStringLiteral("phase2-light"), QStringLiteral("pdf_after_live_on.png"));
            theme.setThemeMode(ThemeMode::Dark, false);
            settle(140);
            grabWin(QStringLiteral("phase2-dark"), QStringLiteral("pdf_after_live_on.png"));
            theme.setThemeMode(ThemeMode::Light, false);
            settle(120);
        }

        // Ctrl+B toggle action switches cleanly back to Before, then again to After.
        toggleAct->trigger();
        CHECK(waitFor([&] { return !window.windowTitle().contains("PREVIEW") && inks->topLevelItemCount() == 6; }, 30000));
        CHECK(seg->currentIndex() == 0 && beforeAct->isChecked());

        toggleAct->trigger();
        CHECK(waitFor([&] { return window.windowTitle().contains("PREVIEW") && inks->topLevelItemCount() == 4; }, 60000));
        CHECK(seg->currentIndex() == 1 && afterAct->isChecked());

        // Keyboard Left on SegmentedControl returns to Before.
        sendKey(seg, Qt::Key_Left);
        CHECK(waitFor([&] { return !window.windowTitle().contains("PREVIEW") && inks->topLevelItemCount() == 6; }, 30000));
        CHECK(seg->currentIndex() == 0 && beforeAct->isChecked());

        // Clearing pending rules disables After again.
        for (auto* b : window.findChildren<QPushButton*>()) {
            if (b->text() == "Clear") {
                b->click();
                break;
            }
        }
        CHECK(rules->count() == 0);
        CHECK(!afterAct->isEnabled() && !seg->isSegmentEnabled(1) && seg->currentIndex() == 0);
        settle(300);
    }

    QSettings().clear();
    if (g_failures == 0) std::printf("segmented_control_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
