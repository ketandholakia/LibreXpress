// Phase 1 automated verification suite:
// - Design token completeness (Light & Dark)
// - QPalette generation
// - WCAG 2.1 contrast ratios (>= 4.5:1 normal text, >= 3.0:1 non-text focus rings)
// - QSS template rendering with zero unresolved @token@ placeholders
// - No inline per-widget setStyleSheet() calls outside ThemeManager
// - Theme & canvas preference persistence and invalid-setting fallback
// - Live theme switching & System color-scheme tracking
// - Bit-for-bit independence of rendered PDF raster & overlays from theme and canvas background
// - Theme switching with an open PDF, preflight severity contrast, and Before/After preview
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QPalette>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QDockWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "AboutDialog.h"
#include "MainWindow.h"
#include "PageView.h"
#include "PdfSeparationEngine.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LibreXpressStyle.h"
#include "ui/theme/OverlayColors.h"
#include "ui/theme/ThemeManager.h"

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

void settle(int ms = 250) {
    waitFor([] { return false; }, ms);
}

uint64_t hashRect(const QImage& image, const QRect& rect) {
    const QRect clamped = rect.intersected(image.rect());
    uint64_t h = 1469598103934665603ull;
    for (int y = clamped.top(); y <= clamped.bottom(); ++y) {
        const uchar* line = image.constScanLine(y);
        for (int x = clamped.left(); x <= clamped.right(); ++x) {
            const uchar* px = line + x * 4;
            for (int c = 0; c < 4; ++c) {
                h ^= px[c];
                h *= 1099511628211ull;
            }
        }
    }
    return h;
}

void checkTokenCompleteness(const DesignTokens& t, const char* name) {
    const QColor colors[] = {
        t.window, t.surface, t.surfaceAlt, t.canvasBg, t.tooltipBg, t.disabledBg,
        t.border, t.borderStrong, t.separator, t.tooltipBorder, t.disabledBorder,
        t.text, t.textMuted, t.textDisabled, t.tooltipText,
        t.accent, t.accentHover, t.accentPressed, t.accentText,
        t.hoverBg, t.pressedBg, t.selectionBg, t.selectionText, t.focusRing,
        t.success, t.warning, t.error, t.info, t.previewBannerBg, t.previewBannerText,
        t.scrollbarTrack, t.scrollbarThumb, t.scrollbarThumbHover,
    };
    for (const QColor& c : colors) {
        CHECK_MSG(c.isValid() && c.alpha() == 255, name);
    }
    CHECK_MSG(!t.fontFamily.isEmpty() && !t.monoFontFamily.isEmpty(), name);
    CHECK_MSG(t.fontSizeSm > 0 && t.fontSizeSm < t.fontSizeBase &&
                  t.fontSizeBase < t.fontSizeMd && t.fontSizeMd < t.fontSizeLg,
              name);
    CHECK_MSG(t.spaceXs > 0 && t.spaceXs < t.spaceSm && t.spaceSm < t.spaceMd &&
                  t.spaceMd < t.spaceLg && t.spaceLg < t.spaceXl,
              name);
    CHECK_MSG(t.radiusSm > 0 && t.radiusSm < t.radiusMd && t.radiusMd < t.radiusLg, name);
    CHECK_MSG(t.iconSm > 0 && t.iconSm < t.iconMd && t.iconMd < t.iconLg, name);
    CHECK_MSG(t.controlHeight >= 24 && t.toolbarHeight >= 28 && t.menuItemHeight >= 22 &&
                  t.tabHeight >= 24 && t.rowHeight >= 20 && t.scrollbarWidth >= 8 &&
                  t.focusRingWidth >= 2 && t.splitterWidth >= 1,
              name);
}

void checkContrastSuite(const DesignTokens& t, const char* themeName) {
    const auto assertContrast = [&](const char* label, const QColor& fg, const QColor& bg, double minRatio) {
        const double r = contrastRatio(fg, bg);
        if (r < minRatio) {
            char buf[200];
            std::snprintf(buf, sizeof(buf), "%s %s: %.2f:1 < %.1f:1 (%s on %s)", themeName, label, r,
                          minRatio, qPrintable(fg.name()), qPrintable(bg.name()));
            CHECK_MSG(false, buf);
        }
    };

    const std::pair<const char*, QColor> surfaces[] = {
        {"window", t.window},
        {"surface", t.surface},
        {"surfaceAlt", t.surfaceAlt},
        {"hoverBg", t.hoverBg},
        {"selectionBg", t.selectionBg},
    };
    const std::pair<const char*, QColor> fgs[] = {
        {"text", t.text},
        {"textMuted", t.textMuted},
        {"success", t.success},
        {"warning", t.warning},
        {"error", t.error},
        {"info", t.info},
        {"accent", t.accent},
    };
    for (const auto& [fgName, fg] : fgs) {
        for (const auto& [bgName, bg] : surfaces) {
            char label[64];
            std::snprintf(label, sizeof(label), "%s on %s", fgName, bgName);
            assertContrast(label, fg, bg, 4.5);
        }
    }

    assertContrast("accentText on accent", t.accentText, t.accent, 4.5);
    assertContrast("accentText on accentHover", t.accentText, t.accentHover, 4.5);
    assertContrast("accentText on accentPressed", t.accentText, t.accentPressed, 4.5);
    assertContrast("selectionText on selectionBg", t.selectionText, t.selectionBg, 4.5);
    assertContrast("tooltipText on tooltipBg", t.tooltipText, t.tooltipBg, 4.5);
    assertContrast("previewBannerText on previewBannerBg", t.previewBannerText, t.previewBannerBg, 4.5);

    // Non-text focus indicators (WCAG 1.4.11 requires >= 3.0:1).
    assertContrast("focusRing on window", t.focusRing, t.window, 3.0);
    assertContrast("focusRing on surface", t.focusRing, t.surface, 3.0);
    assertContrast("focusRing on surfaceAlt", t.focusRing, t.surfaceAlt, 3.0);
}

void checkPaletteGeneration(const DesignTokens& t, const char* name) {
    const QPalette p = ThemeManager::buildPalette(t);
    CHECK_MSG(p.color(QPalette::Active, QPalette::Window) == t.window, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::WindowText) == t.text, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::Base) == t.surface, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::AlternateBase) == t.surfaceAlt, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::Text) == t.text, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::Button) == t.surface, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::ButtonText) == t.text, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::Highlight) == t.selectionBg, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::HighlightedText) == t.selectionText, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::ToolTipBase) == t.tooltipBg, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::ToolTipText) == t.tooltipText, name);
    CHECK_MSG(p.color(QPalette::Active, QPalette::Link) == t.accent, name);
    CHECK_MSG(p.color(QPalette::Disabled, QPalette::Text) == t.textDisabled, name);
    CHECK_MSG(p.color(QPalette::Disabled, QPalette::Text) != p.color(QPalette::Active, QPalette::Text), name);
}

void checkQssRendering(const DesignTokens& t, const char* name) {
    const QString tmpl = ThemeManager::loadQssTemplate();
    CHECK_MSG(!tmpl.isEmpty(), name);
    const QString rendered = ThemeManager::renderQss(tmpl, t);
    CHECK_MSG(!rendered.isEmpty(), name);

    const QRegularExpression unresolved(QStringLiteral("@[A-Za-z0-9_]+@"));
    const QRegularExpressionMatch m = unresolved.match(rendered);
    if (m.hasMatch()) {
        CHECK_MSG(false, qPrintable(QStringLiteral("%1 unresolved placeholder: %2").arg(name, m.captured(0))));
    }
    CHECK_MSG(rendered.count('{') == rendered.count('}') && rendered.count('{') > 20, name);
    CHECK_MSG(rendered.contains(QStringLiteral("QLabel#previewBanner")), name);
    CHECK_MSG(rendered.contains(QStringLiteral("QLabel#aboutLogoCard")), name);
    CHECK_MSG(rendered.contains(t.window.name(QColor::HexRgb)), name);
    CHECK_MSG(rendered.contains(t.accent.name(QColor::HexRgb)), name);
}

void checkNoInlineStylesheets() {
    const QString appDir = QStringLiteral(PDFFIX_SOURCE_DIR) + QStringLiteral("/app");
    QDirIterator it(appDir, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files,
                    QDirIterator::Subdirectories);
    int checkedFiles = 0;
    while (it.hasNext()) {
        const QString path = it.next();
        const QString norm = QDir::fromNativeSeparators(path);
        if (norm.contains(QStringLiteral("/app/tests/"))) continue;
        if (norm.endsWith(QStringLiteral("/app/ui/theme/ThemeManager.cpp"))) continue;
        QFile f(path);
        CHECK(f.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString content = QString::fromUtf8(f.readAll());
        ++checkedFiles;
        if (content.contains(QStringLiteral("setStyleSheet("))) {
            CHECK_MSG(false, qPrintable(QStringLiteral("Inline setStyleSheet found in ") + norm));
        }
    }
    CHECK(checkedFiles >= 8);
}

void captureDialogFromButton(QWidget* root, const QString& buttonText, const QString& savePath) {
    QAbstractButton* target = nullptr;
    for (auto* b : root->findChildren<QAbstractButton*>()) {
        const QString text = b->text();
        const QString acc = b->accessibleName();
        // Match on the full label, a mnemonic-stripped toolbar caption, or the accessible name
        // (tool buttons in icon modes expose short iconText captions such as "Edit").
        if (text == buttonText || acc == buttonText ||
            (!text.isEmpty() && buttonText.contains(text, Qt::CaseInsensitive)) ||
            (!acc.isEmpty() && buttonText.contains(acc, Qt::CaseInsensitive))) {
            target = b;
            break;
        }
    }
    if (!target || !target->isEnabled()) return;
    QTimer::singleShot(180, root, [savePath]() {
        if (QWidget* modal = QApplication::activeModalWidget()) {
            modal->grab().save(savePath);
            if (auto* dlg = qobject_cast<QDialog*>(modal)) {
                dlg->reject();
            } else {
                modal->close();
            }
        }
    });
    target->click();
    settle(150);
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressThemeTest");
    QApplication::setApplicationName("LibreXpressThemeTest");
    QSettings().clear();

    // === 1. Design tokens, palettes, contrast, QSS, and inline-style lint ====================
    const DesignTokens light = lightTokens();
    const DesignTokens dark = darkTokens();
    checkTokenCompleteness(light, "light");
    checkTokenCompleteness(dark, "dark");
    CHECK(light.theme == ResolvedTheme::Light && dark.theme == ResolvedTheme::Dark);
    CHECK(light.window != dark.window);
    CHECK(light.surface != dark.surface);
    CHECK(light.text != dark.text);
    CHECK(light.accent != dark.accent);

    checkPaletteGeneration(light, "light");
    checkPaletteGeneration(dark, "dark");
    checkContrastSuite(light, "light");
    checkContrastSuite(dark, "dark");

    // Empty-state text contrast against every canvas preset and arbitrary custom colors.
    // Note: any sRGB background has >= 4.58:1 contrast against either black or white.
    for (const QColor& bg : {kCanvasNeutralGray, kCanvasDarkGray, kCanvasLightGray, kCanvasWhite,
                             light.canvasBg, dark.canvasBg, QColor("#000000"), QColor("#FF00FF"),
                             QColor("#00FF00"), QColor("#0000FF"), QColor("#FFFF00"), QColor("#777777")}) {
        const QColor ink = contrastingTextFor(bg);
        CHECK(contrastRatio(ink, bg) >= 4.5);
    }

    checkQssRendering(light, "light");
    checkQssRendering(dark, "dark");
    checkNoInlineStylesheets();

    // === 2. Pure System theme resolution and enum round-trips ================================
    CHECK(ThemeManager::resolveTheme(ThemeMode::Light, Qt::ColorScheme::Dark) == ResolvedTheme::Light);
    CHECK(ThemeManager::resolveTheme(ThemeMode::Dark, Qt::ColorScheme::Light) == ResolvedTheme::Dark);
    CHECK(ThemeManager::resolveTheme(ThemeMode::System, Qt::ColorScheme::Light) == ResolvedTheme::Light);
    CHECK(ThemeManager::resolveTheme(ThemeMode::System, Qt::ColorScheme::Dark) == ResolvedTheme::Dark);
    CHECK(ThemeManager::resolveTheme(ThemeMode::System, Qt::ColorScheme::Unknown) == ResolvedTheme::Light);

    for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark, ThemeMode::System}) {
        bool ok = false;
        CHECK(ThemeManager::themeModeFromString(ThemeManager::themeModeToString(m), &ok) == m && ok);
    }
    for (CanvasBackgroundMode m : {CanvasBackgroundMode::NeutralGray, CanvasBackgroundMode::DarkGray,
                                   CanvasBackgroundMode::LightGray, CanvasBackgroundMode::White,
                                   CanvasBackgroundMode::Custom, CanvasBackgroundMode::FollowTheme}) {
        bool ok = false;
        CHECK(ThemeManager::canvasModeFromString(ThemeManager::canvasModeToString(m), &ok) == m && ok);
    }

    // === 3. ThemeManager initialization, persistence, invalid fallback, System live switch ===
    auto& mgr = ThemeManager::instance();
    mgr.initialize(&app);
    // Note: QApplication::setStyleSheet wraps LibreXpressStyle in Qt's internal QStyleSheetStyle,
    // which delegates metrics and primitives to our installed LibreXpressStyle over Fusion.
    CHECK(mgr.style() != nullptr);
    CHECK(mgr.style() && mgr.style()->baseStyle() != nullptr);
    CHECK(app.style()->pixelMetric(QStyle::PM_ScrollBarExtent) == light.scrollbarWidth);
    CHECK(mgr.themeMode() == ThemeMode::System);
    CHECK(mgr.canvasMode() == CanvasBackgroundMode::NeutralGray);
    CHECK(mgr.resolvedCanvasColor() == kCanvasNeutralGray);

    // Invalid persisted values fall back cleanly.
    {
        QSettings bad;
        bad.setValue(ThemeManager::kThemeKey, QStringLiteral("not-a-real-theme"));
        bad.setValue(ThemeManager::kCanvasModeKey, QStringLiteral("ultraviolet"));
        bad.setValue(ThemeManager::kCanvasCustomKey, QStringLiteral("invalid-hex"));
        bad.sync();
        mgr.reloadFromSettings(bad);
        CHECK(mgr.themeMode() == ThemeMode::System);
        CHECK(mgr.canvasMode() == CanvasBackgroundMode::NeutralGray);
        CHECK(mgr.customCanvasColor() == kCanvasNeutralGray);
    }

    // Persist and reload Light, Dark, System.
    for (ThemeMode mode : {ThemeMode::Dark, ThemeMode::Light, ThemeMode::System}) {
        mgr.setThemeMode(mode, true);
        QSettings verify;
        CHECK(verify.value(ThemeManager::kThemeKey).toString() == ThemeManager::themeModeToString(mode));
        mgr.reloadFromSettings(verify);
        CHECK(mgr.themeMode() == mode);
    }

    // System theme live reaction via OS color-scheme signal & override.
    int themeSignalCount = 0;
    QObject::connect(&mgr, &ThemeManager::themeChanged, &app,
                     [&](ResolvedTheme, ThemeMode) { ++themeSignalCount; });
    mgr.setThemeMode(ThemeMode::System, true);
    mgr.setSystemColorSchemeOverride(Qt::ColorScheme::Light);
    CHECK(mgr.resolvedTheme() == ResolvedTheme::Light);
    const int beforeSysSwitch = themeSignalCount;
    mgr.setSystemColorSchemeOverride(Qt::ColorScheme::Dark);
    CHECK(mgr.resolvedTheme() == ResolvedTheme::Dark);
    CHECK(themeSignalCount > beforeSysSwitch);
    CHECK(app.palette().color(QPalette::Window) == dark.window);
    mgr.setSystemColorSchemeOverride(std::nullopt);
    mgr.handleSystemColorSchemeChanged(Qt::ColorScheme::Light);
    CHECK(mgr.resolvedTheme() == ResolvedTheme::Light);
    mgr.handleSystemColorSchemeChanged(Qt::ColorScheme::Dark);
    CHECK(mgr.resolvedTheme() == ResolvedTheme::Dark);
    // Explicit Light mode must ignore OS scheme changes.
    mgr.setThemeMode(ThemeMode::Light, true);
    mgr.handleSystemColorSchemeChanged(Qt::ColorScheme::Dark);
    CHECK(mgr.resolvedTheme() == ResolvedTheme::Light);

    // Canvas persistence for every mode + custom color + theme independence.
    for (CanvasBackgroundMode mode : {CanvasBackgroundMode::DarkGray, CanvasBackgroundMode::LightGray,
                                      CanvasBackgroundMode::White, CanvasBackgroundMode::FollowTheme,
                                      CanvasBackgroundMode::NeutralGray}) {
        mgr.setCanvasMode(mode, true);
        QSettings verify;
        mgr.reloadFromSettings(verify);
        CHECK(mgr.canvasMode() == mode);
    }
    mgr.setCustomCanvasColor(QColor("#334455"), true);
    {
        QSettings verify;
        mgr.reloadFromSettings(verify);
        CHECK(mgr.canvasMode() == CanvasBackgroundMode::Custom);
        CHECK(mgr.customCanvasColor() == QColor("#334455"));
        CHECK(mgr.resolvedCanvasColor() == QColor("#334455"));
    }
    // FollowTheme tracks theme changes; NeutralGray stays fixed across Light/Dark.
    mgr.setCanvasMode(CanvasBackgroundMode::FollowTheme, true);
    mgr.setThemeMode(ThemeMode::Light, true);
    CHECK(mgr.resolvedCanvasColor() == light.canvasBg);
    mgr.setThemeMode(ThemeMode::Dark, true);
    CHECK(mgr.resolvedCanvasColor() == dark.canvasBg);
    mgr.setCanvasMode(CanvasBackgroundMode::NeutralGray, true);
    mgr.setThemeMode(ThemeMode::Light, true);
    CHECK(mgr.resolvedCanvasColor() == kCanvasNeutralGray);
    mgr.setThemeMode(ThemeMode::Dark, true);
    CHECK(mgr.resolvedCanvasColor() == kCanvasNeutralGray);

    // === 4. Live MainWindow: open PDF, canvas/PDF pixel independence, severity contrast ======
    mgr.setThemeMode(ThemeMode::Light, true);
    mgr.setCanvasMode(CanvasBackgroundMode::NeutralGray, true);
    const QString kData = QStringLiteral(PDFFIX_TESTDATA_DIR);

    {
        MainWindow window;
        window.resize(1500, 900);
        window.show();
        settle(150);

        auto* view = window.findChild<PageView*>(QStringLiteral("pageView"));
        auto* inks = window.findChild<QTreeWidget*>(QStringLiteral("separationsTree"));
        auto* findings = window.findChild<QTreeWidget*>(QStringLiteral("findingsTree"));
        auto* wm = window.workspaceManager();
        auto showPanel = [wm](int index) {
            if (!wm) return;
            const QList<QDockWidget*> docks = wm->docks();
            if (index >= 0 && index < docks.size() && docks[index]) {
                docks[index]->show();
                docks[index]->raise();
            }
        };
        auto* pageSpin = window.findChild<QSpinBox*>(QStringLiteral("pageSpin"));
        auto* themeLight = window.findChild<QAction*>(QStringLiteral("actionThemeLight"));
        auto* themeDark = window.findChild<QAction*>(QStringLiteral("actionThemeDark"));
        auto* themeSystem = window.findChild<QAction*>(QStringLiteral("actionThemeSystem"));
        auto* canvasNeutral = window.findChild<QAction*>(QStringLiteral("actionCanvasNeutral"));
        auto* canvasDark = window.findChild<QAction*>(QStringLiteral("actionCanvasDark"));
        auto* canvasLight = window.findChild<QAction*>(QStringLiteral("actionCanvasLight"));
        auto* canvasWhite = window.findChild<QAction*>(QStringLiteral("actionCanvasWhite"));
        auto* canvasCustom = window.findChild<QAction*>(QStringLiteral("actionCanvasCustom"));
        auto* canvasTheme = window.findChild<QAction*>(QStringLiteral("actionCanvasTheme"));
        auto* convertSpots = window.findChild<QAction*>(QStringLiteral("actionConvertSpots"));
        auto* before = window.findChild<QAction*>(QStringLiteral("actionBefore"));
        auto* after = window.findChild<QAction*>(QStringLiteral("actionAfter"));
        auto* rules = window.findChild<QListWidget*>(QStringLiteral("rulesList"));

        CHECK(view && inks && findings && wm && pageSpin &&
              themeLight && themeDark && themeSystem &&
              canvasNeutral && canvasDark && canvasLight && canvasWhite && canvasCustom && canvasTheme &&
              convertSpots && before && after && rules);
        if (!view || !inks || !findings || !wm || !pageSpin || !themeLight || !themeDark || !themeSystem ||
            !canvasNeutral || !canvasDark || !canvasLight || !canvasWhite || !canvasCustom || !canvasTheme ||
            !convertSpots || !before || !after || !rules) {
            return 1;
        }

        // Accessibility fix verified (Section 7.6): Page spin box has an accessible name.
        CHECK(!pageSpin->accessibleName().isEmpty());
        CHECK(themeLight->isChecked());
        CHECK(canvasNeutral->isChecked());

        const QString grabRoot = qEnvironmentVariable("LX_PHASE1_GRAB_DIR");
        const auto grabIn = [&](const QString& subdir, QWidget* w, const QString& file) {
            if (grabRoot.isEmpty()) return;
            QDir dir(QDir(grabRoot).filePath(subdir));
            dir.mkpath(QStringLiteral("."));
            w->grab().save(dir.filePath(file));
        };

        // Optional Phase 1 empty-state screenshots (Light & Dark).
        if (!grabRoot.isEmpty()) {
            themeLight->trigger();
            settle(150);
            grabIn(QStringLiteral("phase1-light"), &window, QStringLiteral("empty.png"));
            themeDark->trigger();
            settle(150);
            grabIn(QStringLiteral("phase1-dark"), &window, QStringLiteral("empty.png"));
            themeLight->trigger();
            settle(150);
        }

        // Open test PDF.
        window.openPath(kData + QStringLiteral("/cmyk_spot_test.pdf"));
        CHECK(waitFor([&] { return inks->topLevelItemCount() == 6 && view->hasImage(); }, 30000));
        settle(300);

        const QRect pageRect = view->pageWidgetRect().toAlignedRect();
        CHECK(pageRect.width() > 50 && pageRect.height() > 50);
        // Inset by 6 px to sample strictly inside the rendered PDF raster (away from border/shadow).
        const QRect innerPage = pageRect.adjusted(6, 6, -6, -6);
        CHECK(innerPage.width() > 30 && innerPage.height() > 30);
        // Surround sample point strictly outside pageRect (top-left corner of PageView).
        const QPoint surroundPt(4, 4);
        CHECK(!pageRect.contains(surroundPt));

        struct Combo {
            const char* label;
            ThemeMode theme;
            CanvasBackgroundMode canvas;
            QColor custom;
            QColor expectedSurround;
        };
        const Combo combos[] = {
            {"light+neutral", ThemeMode::Light, CanvasBackgroundMode::NeutralGray, {}, kCanvasNeutralGray},
            {"dark+neutral", ThemeMode::Dark, CanvasBackgroundMode::NeutralGray, {}, kCanvasNeutralGray},
            {"light+white", ThemeMode::Light, CanvasBackgroundMode::White, {}, kCanvasWhite},
            {"dark+dark", ThemeMode::Dark, CanvasBackgroundMode::DarkGray, {}, kCanvasDarkGray},
            {"light+light", ThemeMode::Light, CanvasBackgroundMode::LightGray, {}, kCanvasLightGray},
            {"light+custom_magenta", ThemeMode::Light, CanvasBackgroundMode::Custom, QColor("#FF00FF"), QColor("#FF00FF")},
            {"dark+custom_green", ThemeMode::Dark, CanvasBackgroundMode::Custom, QColor("#00FF88"), QColor("#00FF88")},
            {"light+follow_theme", ThemeMode::Light, CanvasBackgroundMode::FollowTheme, {}, light.canvasBg},
            {"dark+follow_theme", ThemeMode::Dark, CanvasBackgroundMode::FollowTheme, {}, dark.canvasBg},
        };

        uint64_t baselinePageHash = 0;
        for (const Combo& c : combos) {
            mgr.setThemeMode(c.theme, false);
            if (c.canvas == CanvasBackgroundMode::Custom) {
                mgr.setCustomCanvasColor(c.custom, false);
            } else {
                mgr.setCanvasMode(c.canvas, false);
            }
            settle(120);
            const QImage shot = view->grab().toImage().convertToFormat(QImage::Format_RGBA8888);
            const QColor observedSurround = shot.pixelColor(surroundPt);
            CHECK_MSG(observedSurround == c.expectedSurround, c.label);

            const uint64_t pageHash = hashRect(shot, innerPage);
            if (baselinePageHash == 0) {
                baselinePageHash = pageHash;
            } else {
                CHECK_MSG(pageHash == baselinePageHash, c.label);
            }
        }

        // Verify View -> Theme menu actions switch live and recolor preflight findings cleanly.
        CHECK(findings->topLevelItemCount() > 0);
        themeLight->trigger();
        settle(120);
        CHECK(mgr.resolvedTheme() == ResolvedTheme::Light);
        CHECK(themeLight->isChecked() && !themeDark->isChecked());
        for (int i = 0; i < findings->topLevelItemCount(); ++i) {
            const QColor fg = findings->topLevelItem(i)->foreground(0).color();
            CHECK(contrastRatio(fg, light.surface) >= 4.5);
        }

        themeDark->trigger();
        settle(120);
        CHECK(mgr.resolvedTheme() == ResolvedTheme::Dark);
        CHECK(themeDark->isChecked() && !themeLight->isChecked());
        for (int i = 0; i < findings->topLevelItemCount(); ++i) {
            const QColor fg = findings->topLevelItem(i)->foreground(0).color();
            CHECK(contrastRatio(fg, dark.surface) >= 4.5);
        }

        // Verify existing Before/After preview works under Dark theme.
        convertSpots->trigger();
        CHECK(rules->count() == 1 && after->isEnabled());
        after->trigger();
        CHECK(waitFor([&] { return window.windowTitle().contains("PREVIEW") && inks->topLevelItemCount() == 4; }, 60000));
        settle(200);

        if (!grabRoot.isEmpty()) {
            // Capture Light & Dark screenshots of After preview, all 4 panels, and dialogs.
            mgr.setCanvasMode(CanvasBackgroundMode::NeutralGray, false);
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase1-dark") : QStringLiteral("phase1-light");
                if (isDark) themeDark->trigger();
                else themeLight->trigger();
                settle(180);
                showPanel(0);
                settle(100);
                grabIn(sub, &window, QStringLiteral("after_preview.png"));
            }
        }

        before->trigger();
        CHECK(waitFor([&] { return !window.windowTitle().contains("PREVIEW") && inks->topLevelItemCount() == 6; }, 30000));
        for (auto* b : window.findChildren<QPushButton*>()) {
            if (b->text() == "Clear") {
                b->click();
                break;
            }
        }
        CHECK(rules->count() == 0);
        settle(200);

        // Optional Phase 1 screenshots: all 4 tabs + About + Profile editor.
        if (!grabRoot.isEmpty()) {
            mgr.setCanvasMode(CanvasBackgroundMode::NeutralGray, false);
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase1-dark") : QStringLiteral("phase1-light");
                if (isDark) themeDark->trigger();
                else themeLight->trigger();
                settle(180);

                showPanel(0);
                settle(100);
                grabIn(sub, &window, QStringLiteral("panel_separations.png"));

                showPanel(1);
                settle(100);
                grabIn(sub, &window, QStringLiteral("panel_objects.png"));

                showPanel(2);
                settle(100);
                grabIn(sub, &window, QStringLiteral("panel_preflight.png"));

                showPanel(3);
                settle(100);
                grabIn(sub, &window, QStringLiteral("panel_fixups.png"));

                // About dialog.
                librexpress::AboutDialog about(QString::fromLatin1(pdffix::PdfSeparationEngine::mupdfVersion()), &window);
                about.show();
                settle(120);
                grabIn(sub, &about, QStringLiteral("dialog_about.png"));
                about.close();

                // Profile editor dialog.
                QDir dir(QDir(grabRoot).filePath(sub));
                captureDialogFromButton(&window, QStringLiteral("Edit profile..."),
                                        dir.filePath(QStringLiteral("dialog_profile_editor.png")));
            }
            showPanel(0);
        }

        // The About dialog names the version set in CMakeLists.txt.
        {
            librexpress::AboutDialog about(QString(), &window);
            const auto browsers = about.findChildren<QTextBrowser*>();
            CHECK(std::any_of(browsers.begin(), browsers.end(), [](const QTextBrowser* b) {
                return b->toPlainText().startsWith(QStringLiteral("LibreXpress " LIBREXPRESS_VERSION "\n"));
            }));
        }

        // Verify overlay semantic colors stay independent of theme.
        window.openPath(kData + QStringLiteral("/page_boxes_phase2.pdf"));
        CHECK(waitFor([&] {
            for (const auto& o : view->overlays())
                if (o.label == QStringLiteral("Trim")) return true;
            return false;
        }, 30000));
        settle(150);

        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            mgr.setThemeMode(m, false);
            settle(120);
            bool foundTrim = false;
            for (const auto& o : view->overlays()) {
                if (o.label == QStringLiteral("Trim")) {
                    foundTrim = true;
                    CHECK(o.color == overlay_colors::kTrimBox);
                }
            }
            CHECK(foundTrim);
        }

        if (!grabRoot.isEmpty()) {
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase1-dark") : QStringLiteral("phase1-light");
                if (isDark) themeDark->trigger();
                else themeLight->trigger();
                settle(150);
                QDir dir(QDir(grabRoot).filePath(sub));
                captureDialogFromButton(&window, QStringLiteral("Edit page boxes..."),
                                        dir.filePath(QStringLiteral("dialog_page_boxes.png")));
            }
        }

        settle(300);
    }

    QSettings().clear();
    if (g_failures == 0) std::printf("theme_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
