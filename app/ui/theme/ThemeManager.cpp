#include "ui/theme/ThemeManager.h"

#include "ui/theme/LibreXpressStyle.h"

#include <QApplication>
#include <QFile>
#include <QGuiApplication>
#include <QSettings>
#include <QStyle>
#include <QStyleHints>
#include <QWidget>

#include <utility>

namespace librexpress::ui {

namespace {

QString colorHex(const QColor& c) { return c.name(QColor::HexRgb); }

}  // namespace

ThemeManager::ThemeManager(QObject* parent) : QObject(parent) {}

ThemeManager& ThemeManager::instance() {
    static ThemeManager manager;
    return manager;
}

LibreXpressStyle* ThemeManager::style() const { return style_.data(); }

void ThemeManager::initialize(QApplication* app) {
    app_ = app;
    if (app_) {
        if (!style_) {
            style_ = new LibreXpressStyle(tokens_);
            app_->setStyle(style_);
        }
        if (!styleHintsConnected_) {
            if (QStyleHints* hints = QGuiApplication::styleHints()) {
                connect(hints, &QStyleHints::colorSchemeChanged, this,
                        &ThemeManager::handleSystemColorSchemeChanged);
                styleHintsConnected_ = true;
            }
        }
    }
    QSettings settings;
    reloadFromSettings(settings);
}

void ThemeManager::reloadFromSettings(const QSettings& settings) {
    bool themeOk = false;
    const ThemeMode loadedTheme =
        themeModeFromString(settings.value(QString::fromLatin1(kThemeKey)).toString(), &themeOk);
    themeMode_ = themeOk ? loadedTheme : ThemeMode::System;

    bool canvasOk = false;
    const CanvasBackgroundMode loadedCanvas = canvasModeFromString(
        settings.value(QString::fromLatin1(kCanvasModeKey)).toString(), &canvasOk);
    canvasMode_ = canvasOk ? loadedCanvas : CanvasBackgroundMode::NeutralGray;

    const QColor loadedCustom(settings.value(QString::fromLatin1(kCanvasCustomKey)).toString());
    customCanvasColor_ = loadedCustom.isValid() ? loadedCustom : kCanvasNeutralGray;

    applyResolvedTheme(true);
    emit canvasBackgroundChanged(resolvedCanvasColor(), canvasMode_);
}

void ThemeManager::setThemeMode(ThemeMode mode, bool persist) {
    const bool modeChanged = (themeMode_ != mode);
    themeMode_ = mode;
    if (persist) {
        QSettings settings;
        settings.setValue(QString::fromLatin1(kThemeKey), themeModeToString(mode));
    }
    applyResolvedTheme(modeChanged);
}

QColor ThemeManager::resolvedCanvasColor() const {
    return resolveCanvasColor(canvasMode_, customCanvasColor_, tokens_);
}

void ThemeManager::setCanvasMode(CanvasBackgroundMode mode, bool persist) {
    canvasMode_ = mode;
    if (persist) {
        QSettings settings;
        settings.setValue(QString::fromLatin1(kCanvasModeKey), canvasModeToString(mode));
    }
    emit canvasBackgroundChanged(resolvedCanvasColor(), canvasMode_);
}

void ThemeManager::setCustomCanvasColor(const QColor& color, bool persist) {
    if (!color.isValid()) return;
    customCanvasColor_ = color;
    canvasMode_ = CanvasBackgroundMode::Custom;
    if (persist) {
        QSettings settings;
        settings.setValue(QString::fromLatin1(kCanvasModeKey),
                          canvasModeToString(CanvasBackgroundMode::Custom));
        settings.setValue(QString::fromLatin1(kCanvasCustomKey), colorHex(color));
    }
    emit canvasBackgroundChanged(resolvedCanvasColor(), canvasMode_);
}

void ThemeManager::setSystemColorSchemeOverride(std::optional<Qt::ColorScheme> scheme) {
    systemSchemeOverride_ = scheme;
    if (themeMode_ == ThemeMode::System) {
        applyResolvedTheme(false);
    }
}

void ThemeManager::handleSystemColorSchemeChanged(Qt::ColorScheme scheme) {
    if (systemSchemeOverride_.has_value()) return;
    if (themeMode_ != ThemeMode::System) return;
    const ResolvedTheme next = resolveTheme(ThemeMode::System, scheme);
    if (next == resolvedTheme_) return;
    resolvedTheme_ = next;
    tokens_ = tokensFor(resolvedTheme_);
    if (app_) {
        if (style_) style_->setTokens(tokens_);
        app_->setPalette(buildPalette(tokens_));
        app_->setStyleSheet(renderQss(loadQssTemplate(), tokens_));
        for (QWidget* w : app_->topLevelWidgets()) {
            if (w) w->update();
        }
    }
    emit themeChanged(resolvedTheme_, themeMode_);
    if (canvasMode_ == CanvasBackgroundMode::FollowTheme) {
        emit canvasBackgroundChanged(resolvedCanvasColor(), canvasMode_);
    }
}

Qt::ColorScheme ThemeManager::currentSystemColorScheme() const {
    if (systemSchemeOverride_.has_value()) return *systemSchemeOverride_;
    if (const QStyleHints* hints = QGuiApplication::styleHints()) return hints->colorScheme();
    return Qt::ColorScheme::Unknown;
}

void ThemeManager::applyResolvedTheme(bool forceEmit) {
    const ResolvedTheme next = resolveTheme(themeMode_, currentSystemColorScheme());
    const bool resolvedChanged = (next != resolvedTheme_);
    resolvedTheme_ = next;
    tokens_ = tokensFor(resolvedTheme_);

    if (app_) {
        if (style_) style_->setTokens(tokens_);
        app_->setPalette(buildPalette(tokens_));
        app_->setStyleSheet(renderQss(loadQssTemplate(), tokens_));
        for (QWidget* w : app_->topLevelWidgets()) {
            if (!w) continue;
            w->style()->unpolish(w);
            w->style()->polish(w);
            w->update();
        }
    }

    if (resolvedChanged || forceEmit) {
        emit themeChanged(resolvedTheme_, themeMode_);
    }
    if (resolvedChanged && canvasMode_ == CanvasBackgroundMode::FollowTheme) {
        emit canvasBackgroundChanged(resolvedCanvasColor(), canvasMode_);
    }
}

ResolvedTheme ThemeManager::resolveTheme(ThemeMode mode, Qt::ColorScheme systemScheme) {
    switch (mode) {
        case ThemeMode::Light:
            return ResolvedTheme::Light;
        case ThemeMode::Dark:
            return ResolvedTheme::Dark;
        case ThemeMode::System:
            return systemScheme == Qt::ColorScheme::Dark ? ResolvedTheme::Dark
                                                         : ResolvedTheme::Light;
    }
    return ResolvedTheme::Light;
}

QColor ThemeManager::resolveCanvasColor(CanvasBackgroundMode mode, const QColor& customColor,
                                        const DesignTokens& tokens) {
    switch (mode) {
        case CanvasBackgroundMode::NeutralGray:
            return kCanvasNeutralGray;
        case CanvasBackgroundMode::DarkGray:
            return kCanvasDarkGray;
        case CanvasBackgroundMode::LightGray:
            return kCanvasLightGray;
        case CanvasBackgroundMode::White:
            return kCanvasWhite;
        case CanvasBackgroundMode::Custom:
            return customColor.isValid() ? customColor : kCanvasNeutralGray;
        case CanvasBackgroundMode::FollowTheme:
            return tokens.canvasBg;
    }
    return kCanvasNeutralGray;
}

QPalette ThemeManager::buildPalette(const DesignTokens& t) {
    QPalette pal;

    const auto setAll = [&](QPalette::ColorRole role, const QColor& active,
                            const QColor& disabled) {
        pal.setColor(QPalette::Active, role, active);
        pal.setColor(QPalette::Inactive, role, active);
        pal.setColor(QPalette::Disabled, role, disabled);
    };

    setAll(QPalette::Window, t.window, t.window);
    setAll(QPalette::WindowText, t.text, t.textDisabled);
    setAll(QPalette::Base, t.surface, t.disabledBg);
    setAll(QPalette::AlternateBase, t.surfaceAlt, t.disabledBg);
    setAll(QPalette::ToolTipBase, t.tooltipBg, t.tooltipBg);
    setAll(QPalette::ToolTipText, t.tooltipText, t.tooltipText);
    setAll(QPalette::Text, t.text, t.textDisabled);
    setAll(QPalette::Button, t.surface, t.disabledBg);
    setAll(QPalette::ButtonText, t.text, t.textDisabled);
    setAll(QPalette::BrightText, t.accentText, t.textDisabled);
    setAll(QPalette::Highlight, t.selectionBg, t.disabledBg);
    setAll(QPalette::HighlightedText, t.selectionText, t.textDisabled);
    setAll(QPalette::Link, t.accent, t.textDisabled);
    setAll(QPalette::LinkVisited, t.accentPressed, t.textDisabled);
    setAll(QPalette::PlaceholderText, t.textMuted, t.textDisabled);
    setAll(QPalette::Light, t.surface, t.disabledBg);
    setAll(QPalette::Midlight, t.surfaceAlt, t.disabledBg);
    setAll(QPalette::Mid, t.border, t.disabledBorder);
    setAll(QPalette::Dark, t.borderStrong, t.disabledBorder);
    setAll(QPalette::Shadow, t.borderStrong, t.disabledBorder);

    return pal;
}

QString ThemeManager::loadQssTemplate() {
    QFile file(QStringLiteral(":/librexpress/theme/theme.qss.in"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return QString::fromUtf8(file.readAll());
}

QString ThemeManager::renderQss(const QString& qssTemplate, const DesignTokens& t) {
    QString out = qssTemplate;
    const std::pair<const char*, QString> replacements[] = {
        {"@window@", colorHex(t.window)},
        {"@surface@", colorHex(t.surface)},
        {"@surfaceAlt@", colorHex(t.surfaceAlt)},
        {"@canvasBg@", colorHex(t.canvasBg)},
        {"@tooltipBg@", colorHex(t.tooltipBg)},
        {"@disabledBg@", colorHex(t.disabledBg)},
        {"@border@", colorHex(t.border)},
        {"@borderStrong@", colorHex(t.borderStrong)},
        {"@separator@", colorHex(t.separator)},
        {"@tooltipBorder@", colorHex(t.tooltipBorder)},
        {"@disabledBorder@", colorHex(t.disabledBorder)},
        {"@text@", colorHex(t.text)},
        {"@textMuted@", colorHex(t.textMuted)},
        {"@textDisabled@", colorHex(t.textDisabled)},
        {"@tooltipText@", colorHex(t.tooltipText)},
        {"@accent@", colorHex(t.accent)},
        {"@accentHover@", colorHex(t.accentHover)},
        {"@accentPressed@", colorHex(t.accentPressed)},
        {"@accentText@", colorHex(t.accentText)},
        {"@hoverBg@", colorHex(t.hoverBg)},
        {"@pressedBg@", colorHex(t.pressedBg)},
        {"@selectionBg@", colorHex(t.selectionBg)},
        {"@selectionText@", colorHex(t.selectionText)},
        {"@focusRing@", colorHex(t.focusRing)},
        {"@success@", colorHex(t.success)},
        {"@warning@", colorHex(t.warning)},
        {"@error@", colorHex(t.error)},
        {"@info@", colorHex(t.info)},
        {"@previewBannerBg@", colorHex(t.previewBannerBg)},
        {"@previewBannerText@", colorHex(t.previewBannerText)},
        {"@scrollbarTrack@", colorHex(t.scrollbarTrack)},
        {"@scrollbarThumb@", colorHex(t.scrollbarThumb)},
        {"@scrollbarThumbHover@", colorHex(t.scrollbarThumbHover)},
        {"@spaceXs@", QString::number(t.spaceXs)},
        {"@spaceSm@", QString::number(t.spaceSm)},
        {"@spaceMd@", QString::number(t.spaceMd)},
        {"@spaceLg@", QString::number(t.spaceLg)},
        {"@spaceXl@", QString::number(t.spaceXl)},
        {"@radiusSm@", QString::number(t.radiusSm)},
        {"@radiusMd@", QString::number(t.radiusMd)},
        {"@radiusLg@", QString::number(t.radiusLg)},
        {"@scrollbarWidth@", QString::number(t.scrollbarWidth)},
        {"@controlHeight@", QString::number(t.controlHeight)},
        {"@fontSizeSm@", QString::number(t.fontSizeSm)},
        {"@fontSizeBase@", QString::number(t.fontSizeBase)},
    };
    for (const auto& [key, val] : replacements) {
        out.replace(QLatin1String(key), val);
    }
    return out;
}

QString ThemeManager::themeModeToString(ThemeMode mode) {
    switch (mode) {
        case ThemeMode::Light:
            return QStringLiteral("light");
        case ThemeMode::Dark:
            return QStringLiteral("dark");
        case ThemeMode::System:
            return QStringLiteral("system");
    }
    return QStringLiteral("system");
}

ThemeMode ThemeManager::themeModeFromString(const QString& text, bool* ok) {
    const QString norm = text.trimmed().toLower();
    if (norm == QLatin1String("light")) {
        if (ok) *ok = true;
        return ThemeMode::Light;
    }
    if (norm == QLatin1String("dark")) {
        if (ok) *ok = true;
        return ThemeMode::Dark;
    }
    if (norm == QLatin1String("system")) {
        if (ok) *ok = true;
        return ThemeMode::System;
    }
    if (ok) *ok = false;
    return ThemeMode::System;
}

QString ThemeManager::canvasModeToString(CanvasBackgroundMode mode) {
    switch (mode) {
        case CanvasBackgroundMode::NeutralGray:
            return QStringLiteral("neutral");
        case CanvasBackgroundMode::DarkGray:
            return QStringLiteral("dark");
        case CanvasBackgroundMode::LightGray:
            return QStringLiteral("light");
        case CanvasBackgroundMode::White:
            return QStringLiteral("white");
        case CanvasBackgroundMode::Custom:
            return QStringLiteral("custom");
        case CanvasBackgroundMode::FollowTheme:
            return QStringLiteral("theme");
    }
    return QStringLiteral("neutral");
}

CanvasBackgroundMode ThemeManager::canvasModeFromString(const QString& text, bool* ok) {
    const QString norm = text.trimmed().toLower();
    if (norm == QLatin1String("neutral")) {
        if (ok) *ok = true;
        return CanvasBackgroundMode::NeutralGray;
    }
    if (norm == QLatin1String("dark")) {
        if (ok) *ok = true;
        return CanvasBackgroundMode::DarkGray;
    }
    if (norm == QLatin1String("light")) {
        if (ok) *ok = true;
        return CanvasBackgroundMode::LightGray;
    }
    if (norm == QLatin1String("white")) {
        if (ok) *ok = true;
        return CanvasBackgroundMode::White;
    }
    if (norm == QLatin1String("custom")) {
        if (ok) *ok = true;
        return CanvasBackgroundMode::Custom;
    }
    if (norm == QLatin1String("theme")) {
        if (ok) *ok = true;
        return CanvasBackgroundMode::FollowTheme;
    }
    if (ok) *ok = false;
    return CanvasBackgroundMode::NeutralGray;
}

}  // namespace librexpress::ui
