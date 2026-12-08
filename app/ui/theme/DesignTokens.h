#pragma once

#include <QColor>
#include <QString>

#include <algorithm>
#include <cmath>

namespace librexpress::ui {

enum class ThemeMode {
    Light,
    Dark,
    System,
};

enum class ResolvedTheme {
    Light,
    Dark,
};

enum class CanvasBackgroundMode {
    NeutralGray,
    DarkGray,
    LightGray,
    White,
    Custom,
    FollowTheme,
};

inline const QColor kCanvasNeutralGray(QStringLiteral("#80848A"));
inline const QColor kCanvasDarkGray(QStringLiteral("#2B2D31"));
inline const QColor kCanvasLightGray(QStringLiteral("#D9DCE1"));
inline const QColor kCanvasWhite(QStringLiteral("#FFFFFF"));

/**
 * Single source of truth for application chrome colors, typography, spacing,
 * radii, icon sizes, and widget metrics.
 *
 * Hard separation rule: tokens style UI chrome only. They must never alter
 * PDF raster pixels, ICC soft proofing, ink swatches, or semantic page overlays.
 *
 * Contrast adjustments vs the starting palette (all normal text >= 4.5:1 WCAG AA):
 *   - Light accent:       #2F6BFF -> #225BE8 (5.63:1 on surface, 4.84:1 on surfaceAlt)
 *   - Light success:      #1E8E4E -> #14753F (5.76:1 on surface, 4.96:1 on surfaceAlt)
 *   - Light warning:      #B7791F -> #8E5800 (5.92:1 on surface, 5.09:1 on surfaceAlt)
 *   - Light bannerBg:     #D97706 -> #B45309 (5.02:1 with #FFFFFF bannerText)
 *   - Dark accent:        #5B8CFF -> #7AA3FF (6.06:1+ on surfaces, 4.71:1+ on selectionBg)
 *   - Dark error:         #F0625D -> #FA827D (5.98:1 on surface, 4.51:1+ on selectionBg)
 *   - Dark success:       #3DBA73 -> #44C77B (6.50:1 on surface, 4.94:1 on selectionBg)
 */
struct DesignTokens {
    ResolvedTheme theme = ResolvedTheme::Light;

    // --- Surfaces ---
    QColor window;
    QColor surface;
    QColor surfaceAlt;
    QColor canvasBg;
    QColor tooltipBg;
    QColor disabledBg;

    // --- Borders & separators ---
    QColor border;
    QColor borderStrong;
    QColor separator;
    QColor tooltipBorder;
    QColor disabledBorder;

    // --- Text ---
    QColor text;
    QColor textMuted;
    QColor textDisabled;
    QColor tooltipText;

    // --- Accent & interactive states ---
    QColor accent;
    QColor accentHover;
    QColor accentPressed;
    QColor accentText;
    QColor hoverBg;
    QColor pressedBg;
    QColor selectionBg;
    QColor selectionText;
    QColor focusRing;

    // --- Semantic status ---
    QColor success;
    QColor warning;
    QColor error;
    QColor info;
    QColor previewBannerBg;
    QColor previewBannerText;

    // --- Scrollbars ---
    QColor scrollbarTrack;
    QColor scrollbarThumb;
    QColor scrollbarThumbHover;

    // --- Typography ---
    QString fontFamily;
    QString monoFontFamily;
    int fontSizeSm = 11;
    int fontSizeBase = 13;
    int fontSizeMd = 14;
    int fontSizeLg = 16;

    // --- Spacing (px) ---
    int spaceXs = 4;
    int spaceSm = 8;
    int spaceMd = 12;
    int spaceLg = 16;
    int spaceXl = 24;

    // --- Border radii (px) ---
    int radiusSm = 4;
    int radiusMd = 6;
    int radiusLg = 10;

    // --- Icon sizes (px) ---
    int iconSm = 16;
    int iconMd = 20;
    int iconLg = 24;

    // --- Widget metrics (px) ---
    int controlHeight = 26;
    int toolbarHeight = 34;
    int menuItemHeight = 26;
    int tabHeight = 28;
    int rowHeight = 24;
    int scrollbarWidth = 12;
    int focusRingWidth = 2;
    int splitterWidth = 1;
};

/** WCAG 2.1 relative luminance for an opaque sRGB color in [0, 1]. */
inline double relativeLuminance(const QColor& c) {
    const auto linearize = [](double channel) {
        return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linearize(c.redF()) +
           0.7152 * linearize(c.greenF()) +
           0.0722 * linearize(c.blueF());
}

/** WCAG 2.1 contrast ratio in [1, 21]. */
inline double contrastRatio(const QColor& fg, const QColor& bg) {
    const double l1 = relativeLuminance(fg);
    const double l2 = relativeLuminance(bg);
    const double lighter = std::max(l1, l2);
    const double darker = std::min(l1, l2);
    return (lighter + 0.05) / (darker + 0.05);
}

/** Picks pure black or white text to guarantee >= 4.5:1 WCAG AA contrast on any RGB background. */
inline QColor contrastingTextFor(const QColor& bg) {
    const QColor darkInk(Qt::black);
    const QColor lightInk(Qt::white);
    return contrastRatio(darkInk, bg) >= contrastRatio(lightInk, bg) ? darkInk : lightInk;
}

inline DesignTokens lightTokens() {
    DesignTokens t;
    t.theme = ResolvedTheme::Light;

    t.window = QColor(QStringLiteral("#F4F5F7"));
    t.surface = QColor(QStringLiteral("#FFFFFF"));
    t.surfaceAlt = QColor(QStringLiteral("#ECEEF1"));
    t.canvasBg = kCanvasLightGray;
    t.tooltipBg = QColor(QStringLiteral("#1B1E23"));
    t.disabledBg = QColor(QStringLiteral("#F0F1F4"));

    t.border = QColor(QStringLiteral("#D5D8DE"));
    t.borderStrong = QColor(QStringLiteral("#B5BCC8"));
    t.separator = QColor(QStringLiteral("#DFE2E7"));
    t.tooltipBorder = QColor(QStringLiteral("#343942"));
    t.disabledBorder = QColor(QStringLiteral("#E2E4E9"));

    t.text = QColor(QStringLiteral("#1B1E23"));
    t.textMuted = QColor(QStringLiteral("#5B616B"));
    t.textDisabled = QColor(QStringLiteral("#8C939F"));
    t.tooltipText = QColor(QStringLiteral("#FFFFFF"));

    t.accent = QColor(QStringLiteral("#225BE8"));
    t.accentHover = QColor(QStringLiteral("#1B4ED0"));
    t.accentPressed = QColor(QStringLiteral("#1642B4"));
    t.accentText = QColor(QStringLiteral("#FFFFFF"));
    t.hoverBg = QColor(QStringLiteral("#EBF0FA"));
    t.pressedBg = QColor(QStringLiteral("#DCE5F7"));
    t.selectionBg = QColor(QStringLiteral("#E3ECFF"));
    t.selectionText = QColor(QStringLiteral("#1B1E23"));
    t.focusRing = t.accent;

    t.success = QColor(QStringLiteral("#14753F"));
    t.warning = QColor(QStringLiteral("#8E5800"));
    t.error = QColor(QStringLiteral("#C62828"));
    t.info = QColor(QStringLiteral("#175FA6"));
    t.previewBannerBg = QColor(QStringLiteral("#B45309"));
    t.previewBannerText = QColor(QStringLiteral("#FFFFFF"));

    t.scrollbarTrack = QColor(QStringLiteral("#ECEEF1"));
    t.scrollbarThumb = QColor(QStringLiteral("#C2C7D0"));
    t.scrollbarThumbHover = QColor(QStringLiteral("#9FA6B2"));

    t.fontFamily = QStringLiteral("Segoe UI, Inter, Noto Sans, sans-serif");
    t.monoFontFamily = QStringLiteral("Consolas, Cascadia Mono, monospace");
    return t;
}

inline DesignTokens darkTokens() {
    DesignTokens t;
    t.theme = ResolvedTheme::Dark;

    t.window = QColor(QStringLiteral("#1E2024"));
    t.surface = QColor(QStringLiteral("#272A30"));
    t.surfaceAlt = QColor(QStringLiteral("#2F333A"));
    t.canvasBg = kCanvasDarkGray;
    t.tooltipBg = QColor(QStringLiteral("#14161A"));
    t.disabledBg = QColor(QStringLiteral("#23262B"));

    t.border = QColor(QStringLiteral("#3B4048"));
    t.borderStrong = QColor(QStringLiteral("#525864"));
    t.separator = QColor(QStringLiteral("#343942"));
    t.tooltipBorder = QColor(QStringLiteral("#4A505C"));
    t.disabledBorder = QColor(QStringLiteral("#31353D"));

    t.text = QColor(QStringLiteral("#E6E8EB"));
    t.textMuted = QColor(QStringLiteral("#9CA3AF"));
    t.textDisabled = QColor(QStringLiteral("#6E7582"));
    t.tooltipText = QColor(QStringLiteral("#E6E8EB"));

    t.accent = QColor(QStringLiteral("#7AA3FF"));
    t.accentHover = QColor(QStringLiteral("#91B4FF"));
    t.accentPressed = QColor(QStringLiteral("#5F8EF5"));
    t.accentText = QColor(QStringLiteral("#0E1320"));
    t.hoverBg = QColor(QStringLiteral("#2E3440"));
    t.pressedBg = QColor(QStringLiteral("#373E4D"));
    t.selectionBg = QColor(QStringLiteral("#24314D"));
    t.selectionText = QColor(QStringLiteral("#F2F5FA"));
    t.focusRing = t.accent;

    t.success = QColor(QStringLiteral("#44C77B"));
    t.warning = QColor(QStringLiteral("#E3A53B"));
    t.error = QColor(QStringLiteral("#FA827D"));
    t.info = QColor(QStringLiteral("#72B2FF"));
    t.previewBannerBg = QColor(QStringLiteral("#F59E0B"));
    t.previewBannerText = QColor(QStringLiteral("#0E1320"));

    t.scrollbarTrack = QColor(QStringLiteral("#23262B"));
    t.scrollbarThumb = QColor(QStringLiteral("#4B515C"));
    t.scrollbarThumbHover = QColor(QStringLiteral("#636B78"));

    t.fontFamily = QStringLiteral("Segoe UI, Inter, Noto Sans, sans-serif");
    t.monoFontFamily = QStringLiteral("Consolas, Cascadia Mono, monospace");
    return t;
}

inline DesignTokens tokensFor(ResolvedTheme theme) {
    return theme == ResolvedTheme::Dark ? darkTokens() : lightTokens();
}

}  // namespace librexpress::ui
