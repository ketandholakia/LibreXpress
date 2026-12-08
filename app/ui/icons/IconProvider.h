#pragma once

#include <QColor>
#include <QHash>
#include <QIcon>
#include <QObject>
#include <QPixmap>
#include <QString>
#include <QStringList>

#include "ui/theme/DesignTokens.h"

namespace librexpress::ui {

enum class IconState {
    Normal,
    Active,
    Selected,
    Disabled,
};

/**
 * Centralized SVG icon loader, theme-aware recolorer, and multi-DPI pixmap cache.
 *
 * Loads embedded Lucide SVG resources from Qt's resource system (no runtime network
 * access), recolors `currentColor` from the active DesignTokens, renders crisp HiDPI
 * pixmaps at arbitrary devicePixelRatio (1.0, 1.25, 1.5, 2.0, ...), caches by
 * (iconId, theme, state, logicalSize, dpr), and invalidates cached pixmaps on theme change.
 */
class IconProvider : public QObject {
    Q_OBJECT
public:
    static IconProvider& instance();

    /** Returns a theme-aware, HiDPI-aware QIcon backed by embedded SVG resources. */
    QIcon icon(const QString& iconId);

    /** Renders (or fetches cached) pixmap for the active theme. */
    QPixmap pixmap(const QString& iconId, int logicalSizePx, qreal devicePixelRatio = 1.0,
                   IconState state = IconState::Normal);

    /** Renders (or fetches cached) pixmap for an explicit theme. */
    QPixmap pixmapForTheme(const QString& iconId, int logicalSizePx, qreal devicePixelRatio,
                           IconState state, ResolvedTheme theme);

    static QColor colorForState(const DesignTokens& tokens, IconState state);
    static bool hasIcon(const QString& iconId);
    static QStringList availableIcons();
    static QString resourcePath(const QString& iconId);

    qsizetype cacheSize() const { return pixmapCache_.size(); }
    void clearCache();

signals:
    void iconsInvalidated();

private:
    struct CacheKey {
        QString iconId;
        int theme = 0;
        int state = 0;
        int sizePx = 0;
        int dprMilli = 1000;

        bool operator==(const CacheKey& other) const {
            return theme == other.theme && state == other.state && sizePx == other.sizePx &&
                   dprMilli == other.dprMilli && iconId == other.iconId;
        }
    };

    friend size_t qHash(const CacheKey& key, size_t seed) noexcept {
        return qHashMulti(seed, key.iconId, key.theme, key.state, key.sizePx, key.dprMilli);
    }

    explicit IconProvider(QObject* parent = nullptr);

    QByteArray loadSvgBytes(const QString& iconId);

    QHash<QString, QByteArray> svgCache_;
    QHash<CacheKey, QPixmap> pixmapCache_;
};

}  // namespace librexpress::ui
