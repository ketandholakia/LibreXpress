#pragma once

#include <QColor>
#include <QObject>
#include <QPalette>
#include <QPointer>
#include <QString>
#include <Qt>

#include <optional>

#include "ui/theme/DesignTokens.h"

class QApplication;
class QSettings;

namespace librexpress::ui {

class LibreXpressStyle;

/**
 * Centralized theme and canvas-background manager.
 *
 * Owns the active ThemeMode (Light / Dark / System), resolves System via
 * QStyleHints::colorScheme(), generates and applies the application QPalette,
 * LibreXpressStyle tokens, and rendered QSS template, and manages the
 * theme-independent canvas surround color.
 */
class ThemeManager : public QObject {
    Q_OBJECT
public:
    static constexpr const char* kThemeKey = "ui/theme";
    static constexpr const char* kCanvasModeKey = "ui/canvasMode";
    static constexpr const char* kCanvasCustomKey = "ui/canvasCustom";

    static ThemeManager& instance();

    /**
     * Installs LibreXpressStyle on `app`, loads persisted preferences from
     * QSettings (falling back safely on missing/invalid values), connects OS
     * color-scheme change notifications, and applies the initial theme.
     * Safe to call again in tests with a fresh QSettings store.
     */
    void initialize(QApplication* app);
    void reloadFromSettings(const QSettings& settings);

    ThemeMode themeMode() const { return themeMode_; }
    ResolvedTheme resolvedTheme() const { return resolvedTheme_; }
    const DesignTokens& tokens() const { return tokens_; }
    LibreXpressStyle* style() const;

    void setThemeMode(ThemeMode mode, bool persist = true);

    CanvasBackgroundMode canvasMode() const { return canvasMode_; }
    QColor customCanvasColor() const { return customCanvasColor_; }
    QColor resolvedCanvasColor() const;

    void setCanvasMode(CanvasBackgroundMode mode, bool persist = true);
    void setCustomCanvasColor(const QColor& color, bool persist = true);

    /**
     * Optional override for QStyleHints::colorScheme() used by automated tests
     * to simulate OS Light/Dark/Unknown transitions deterministically.
     */
    void setSystemColorSchemeOverride(std::optional<Qt::ColorScheme> scheme);
    void handleSystemColorSchemeChanged(Qt::ColorScheme scheme);

    // --- Pure, side-effect-free helpers (also unit-tested directly) ---------
    static ResolvedTheme resolveTheme(ThemeMode mode, Qt::ColorScheme systemScheme);
    static QColor resolveCanvasColor(CanvasBackgroundMode mode, const QColor& customColor,
                                     const DesignTokens& tokens);
    static QPalette buildPalette(const DesignTokens& tokens);
    static QString loadQssTemplate();
    static QString renderQss(const QString& qssTemplate, const DesignTokens& tokens);

    static QString themeModeToString(ThemeMode mode);
    static ThemeMode themeModeFromString(const QString& text, bool* ok = nullptr);
    static QString canvasModeToString(CanvasBackgroundMode mode);
    static CanvasBackgroundMode canvasModeFromString(const QString& text, bool* ok = nullptr);

signals:
    void themeChanged(librexpress::ui::ResolvedTheme resolved, librexpress::ui::ThemeMode mode);
    void canvasBackgroundChanged(const QColor& color, librexpress::ui::CanvasBackgroundMode mode);

private:
    explicit ThemeManager(QObject* parent = nullptr);

    Qt::ColorScheme currentSystemColorScheme() const;
    void applyResolvedTheme(bool forceEmit);

    QApplication* app_ = nullptr;
    QPointer<LibreXpressStyle> style_;
    bool styleHintsConnected_ = false;
    ThemeMode themeMode_ = ThemeMode::System;
    ResolvedTheme resolvedTheme_ = ResolvedTheme::Light;
    DesignTokens tokens_ = lightTokens();
    CanvasBackgroundMode canvasMode_ = CanvasBackgroundMode::NeutralGray;
    QColor customCanvasColor_ = kCanvasNeutralGray;
    std::optional<Qt::ColorScheme> systemSchemeOverride_;
};

}  // namespace librexpress::ui
