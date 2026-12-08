#include "ui/icons/IconProvider.h"

#include "ui/theme/ThemeManager.h"

#include <QDir>
#include <QFile>
#include <QIconEngine>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>

namespace librexpress::ui {

namespace {

IconState mapQtIconState(QIcon::Mode mode, QIcon::State state) {
    if (mode == QIcon::Disabled) return IconState::Disabled;
    if (mode == QIcon::Selected || state == QIcon::On) return IconState::Selected;
    if (mode == QIcon::Active) return IconState::Active;
    return IconState::Normal;
}

class ThemedSvgIconEngine : public QIconEngine {
public:
    explicit ThemedSvgIconEngine(QString iconId) : iconId_(std::move(iconId)) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        if (!painter || rect.isEmpty()) return;
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        const int logicalSize = std::max(1, std::min(rect.width(), rect.height()));
        const QPixmap pm =
            IconProvider::instance().pixmap(iconId_, logicalSize, dpr, mapQtIconState(mode, state));
        if (pm.isNull()) return;
        const QRect target(rect.center().x() - logicalSize / 2,
                           rect.center().y() - logicalSize / 2, logicalSize, logicalSize);
        painter->drawPixmap(target, pm);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state,
                         qreal scale) override {
        const int logicalSize = std::max(1, std::min(size.width(), size.height()));
        return IconProvider::instance().pixmap(iconId_, logicalSize, scale,
                                               mapQtIconState(mode, state));
    }

    QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override {
        return {QSize(16, 16), QSize(20, 20), QSize(24, 24)};
    }

    QIconEngine* clone() const override { return new ThemedSvgIconEngine(iconId_); }

    QString key() const override { return QStringLiteral("LibreXpressThemedSvgIconEngine"); }

private:
    QString iconId_;
};

}  // namespace

IconProvider::IconProvider(QObject* parent) : QObject(parent) {
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this](ResolvedTheme, ThemeMode) {
                clearCache();
                emit iconsInvalidated();
            });
}

IconProvider& IconProvider::instance() {
    static IconProvider provider;
    return provider;
}

QString IconProvider::resourcePath(const QString& iconId) {
    return QStringLiteral(":/librexpress/icons/lucide/%1.svg").arg(iconId);
}

bool IconProvider::hasIcon(const QString& iconId) {
    if (iconId.isEmpty()) return false;
    return QFile::exists(resourcePath(iconId));
}

QStringList IconProvider::availableIcons() {
    QDir dir(QStringLiteral(":/librexpress/icons/lucide"));
    const QStringList files = dir.entryList({QStringLiteral("*.svg")}, QDir::Files, QDir::Name);
    QStringList names;
    names.reserve(files.size());
    for (const QString& file : files) {
        names.append(file.chopped(4));  // strip ".svg"
    }
    return names;
}

QColor IconProvider::colorForState(const DesignTokens& tokens, IconState state) {
    switch (state) {
        case IconState::Normal:
            return tokens.text;
        case IconState::Active:
            return tokens.accentHover;
        case IconState::Selected:
            return tokens.accent;
        case IconState::Disabled:
            return tokens.textDisabled;
    }
    return tokens.text;
}

QIcon IconProvider::icon(const QString& iconId) {
    if (iconId.isEmpty() || !hasIcon(iconId)) return {};
    return QIcon(new ThemedSvgIconEngine(iconId));
}

QPixmap IconProvider::pixmap(const QString& iconId, int logicalSizePx, qreal devicePixelRatio,
                             IconState state) {
    return pixmapForTheme(iconId, logicalSizePx, devicePixelRatio, state,
                          ThemeManager::instance().resolvedTheme());
}

QPixmap IconProvider::pixmapForTheme(const QString& iconId, int logicalSizePx,
                                     qreal devicePixelRatio, IconState state,
                                     ResolvedTheme theme) {
    if (iconId.isEmpty() || logicalSizePx <= 0) return {};
    const qreal dpr = std::max<qreal>(1.0, devicePixelRatio);
    const int dprMilli = static_cast<int>(std::lround(dpr * 1000.0));

    const CacheKey key{iconId, static_cast<int>(theme), static_cast<int>(state), logicalSizePx,
                       dprMilli};
    if (const auto it = pixmapCache_.constFind(key); it != pixmapCache_.constEnd()) {
        return it.value();
    }

    const QByteArray rawSvg = loadSvgBytes(iconId);
    if (rawSvg.isEmpty()) return {};

    const DesignTokens tokens = tokensFor(theme);
    const QColor color = colorForState(tokens, state);
    QByteArray recolored = rawSvg;
    recolored.replace("currentColor", color.name(QColor::HexRgb).toLatin1());

    QSvgRenderer renderer(recolored);
    if (!renderer.isValid()) return {};

    const int physPx = std::max(1, static_cast<int>(std::lround(logicalSizePx * dpr)));
    QImage image(physPx, physPx, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        renderer.render(&painter, QRectF(0.0, 0.0, physPx, physPx));
    }
    image.setDevicePixelRatio(dpr);

    QPixmap pm = QPixmap::fromImage(image);
    pm.setDevicePixelRatio(dpr);
    pixmapCache_.insert(key, pm);
    return pm;
}

void IconProvider::clearCache() { pixmapCache_.clear(); }

QByteArray IconProvider::loadSvgBytes(const QString& iconId) {
    if (const auto it = svgCache_.constFind(iconId); it != svgCache_.constEnd()) {
        return it.value();
    }
    QFile file(resourcePath(iconId));
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QByteArray bytes = file.readAll();
    svgCache_.insert(iconId, bytes);
    return bytes;
}

}  // namespace librexpress::ui
