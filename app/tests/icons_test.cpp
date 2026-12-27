// Phase 2 automated verification for IconProvider and embedded Lucide SVG assets:
// - Embedded resource availability, XML/SVG validity, currentColor usage
// - Light and Dark theme recoloring across Normal/Active/Selected/Disabled states
// - High-DPI rendering at 100%, 125%, 150%, and 200% scale factors
// - Cache hit reuse and automatic cache invalidation on theme changes
#include <QApplication>
#include <QFile>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QSettings>
#include <QSvgRenderer>

#include <cmath>
#include <cstdio>

#include "ui/icons/IconProvider.h"
#include "ui/theme/DesignTokens.h"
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

int countOpaquePixels(const QImage& img, QColor* sampleColor = nullptr) {
    int count = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c.alpha() > 160) {
                ++count;
                if (sampleColor && !sampleColor->isValid()) {
                    *sampleColor = c;
                }
            }
        }
    }
    return count;
}

uint64_t imageHash(const QImage& img) {
    const QImage rgba = img.convertToFormat(QImage::Format_RGBA8888);
    uint64_t h = 1469598103934665603ull;
    for (int y = 0; y < rgba.height(); ++y) {
        const uchar* line = rgba.constScanLine(y);
        for (qsizetype i = 0; i < rgba.bytesPerLine(); ++i) {
            h ^= line[i];
            h *= 1099511628211ull;
        }
    }
    return h;
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressIconsTest");
    QApplication::setApplicationName("LibreXpressIconsTest");
    QSettings().clear();

    auto& theme = ThemeManager::instance();
    theme.initialize(&app);
    auto& icons = IconProvider::instance();

    // === 1. Embedded Lucide SVG resource availability and validity ==========================
    const QStringList requiredIcons = {
        QStringLiteral("folder-open"),        QStringLiteral("log-out"),
        QStringLiteral("scan"),               QStringLiteral("scan-search"),
        QStringLiteral("maximize"),           QStringLiteral("maximize-2"),
        QStringLiteral("paint-bucket"),       QStringLiteral("pen-tool"),
        QStringLiteral("circle-x"),           QStringLiteral("columns-2"),
        QStringLiteral("zap"),                QStringLiteral("sliders-horizontal"),
        QStringLiteral("palette"),            QStringLiteral("blend"),
        QStringLiteral("type"),               QStringLiteral("save"),
        QStringLiteral("sun"),                QStringLiteral("moon"),
        QStringLiteral("monitor"),            QStringLiteral("info"),
        QStringLiteral("eye"),                QStringLiteral("eye-off"),
        QStringLiteral("layers"),             QStringLiteral("chevron-down"),
        QStringLiteral("chevron-right"),      QStringLiteral("focus"),
        QStringLiteral("circle-alert"),       QStringLiteral("triangle-alert"),
        QStringLiteral("copy"),               QStringLiteral("download"),
        QStringLiteral("trash-2"),            QStringLiteral("file-text"),
        QStringLiteral("zoom-in"),            QStringLiteral("zoom-out"),
        QStringLiteral("move-horizontal"),
        QStringLiteral("crop"),
    };
    const QStringList discovered = IconProvider::availableIcons();
    CHECK(discovered.size() >= requiredIcons.size());
    for (const QString& id : requiredIcons) {
        CHECK_MSG(IconProvider::hasIcon(id), qPrintable(id));
        QFile f(IconProvider::resourcePath(id));
        CHECK_MSG(f.open(QIODevice::ReadOnly), qPrintable(id));
        const QByteArray raw = f.readAll();
        CHECK_MSG(!raw.isEmpty(), qPrintable(id));
        CHECK_MSG(raw.contains("currentColor"), qPrintable(id));
        CHECK_MSG(!raw.toLower().contains("<script"), qPrintable(id));
        QSvgRenderer renderer(raw);
        CHECK_MSG(renderer.isValid(), qPrintable(id));
    }
    CHECK(!IconProvider::hasIcon(QStringLiteral("definitely-not-an-icon")));
    CHECK(icons.icon(QStringLiteral("definitely-not-an-icon")).isNull());

    // Embedded application icon: multi-size ICO loads through the resource system and the
    // ICO codec renders the requested sizes.
    const QIcon appIcon(QStringLiteral(":/librexpress/LibreXpress.ico"));
    CHECK_MSG(!appIcon.isNull(), "embedded application icon");
    CHECK_MSG(!appIcon.availableSizes().isEmpty(), "application icon has raster sizes");
    CHECK_MSG(appIcon.pixmap(256).width() == 256, "application icon renders 256 px");
    CHECK_MSG(appIcon.pixmap(16).width() == 16, "application icon renders 16 px");
    QApplication::setWindowIcon(appIcon);
    CHECK_MSG(!QApplication::windowIcon().isNull(), "window icon round-trip");

    // === 2. Light and Dark theme recoloring across all 4 states =============================
    icons.clearCache();
    CHECK(icons.cacheSize() == 0);
    for (const QString& id : requiredIcons) {
        const QPixmap lightNorm = icons.pixmapForTheme(id, 20, 1.0, IconState::Normal, ResolvedTheme::Light);
        const QPixmap darkNorm = icons.pixmapForTheme(id, 20, 1.0, IconState::Normal, ResolvedTheme::Dark);
        const QPixmap lightAct = icons.pixmapForTheme(id, 20, 1.0, IconState::Active, ResolvedTheme::Light);
        const QPixmap lightSel = icons.pixmapForTheme(id, 20, 1.0, IconState::Selected, ResolvedTheme::Light);
        const QPixmap lightDis = icons.pixmapForTheme(id, 20, 1.0, IconState::Disabled, ResolvedTheme::Light);

        CHECK_MSG(!lightNorm.isNull() && !darkNorm.isNull() && !lightAct.isNull() &&
                      !lightSel.isNull() && !lightDis.isNull(),
                  qPrintable(id));
        const QImage li = lightNorm.toImage();
        const QImage di = darkNorm.toImage();
        const QImage ai = lightAct.toImage();
        const QImage si = lightSel.toImage();
        const QImage dis = lightDis.toImage();

        CHECK_MSG(countOpaquePixels(li) > 10, qPrintable(id));
        CHECK_MSG(countOpaquePixels(di) > 10, qPrintable(id));
        CHECK_MSG(imageHash(li) != imageHash(di), qPrintable(id));
        CHECK_MSG(imageHash(li) != imageHash(ai), qPrintable(id));
        CHECK_MSG(imageHash(li) != imageHash(si), qPrintable(id));
        CHECK_MSG(imageHash(li) != imageHash(dis), qPrintable(id));
    }

    // === 3. High-DPI rendering at 100%, 125%, 150%, 200% ====================================
    const qreal dprs[] = {1.0, 1.25, 1.5, 2.0};
    const int sizes[] = {16, 20, 24};
    for (int sz : sizes) {
        for (qreal dpr : dprs) {
            const QPixmap pm = icons.pixmapForTheme(QStringLiteral("folder-open"), sz, dpr,
                                                    IconState::Normal, ResolvedTheme::Light);
            const int expectedPhys = static_cast<int>(std::lround(sz * dpr));
            CHECK(!pm.isNull());
            CHECK(pm.width() == expectedPhys && pm.height() == expectedPhys);
            CHECK(std::fabs(pm.devicePixelRatio() - dpr) < 0.001);
            CHECK(countOpaquePixels(pm.toImage()) > 10);
        }
    }

    // === 4. Cache reuse & theme-change invalidation + QIcon dynamic recoloring ==============
    icons.clearCache();
    theme.setThemeMode(ThemeMode::Light, false);
    const QIcon openIcon = icons.icon(QStringLiteral("folder-open"));
    CHECK(!openIcon.isNull());

    const QPixmap light1 = openIcon.pixmap(QSize(20, 20), 1.5, QIcon::Normal, QIcon::Off);
    CHECK(light1.width() == 30 && light1.height() == 30);
    const qsizetype sizeAfterFirst = icons.cacheSize();
    CHECK(sizeAfterFirst == 1);

    // Identical request must reuse cache without growing it.
    const QPixmap light2 = openIcon.pixmap(QSize(20, 20), 1.5, QIcon::Normal, QIcon::Off);
    CHECK(icons.cacheSize() == sizeAfterFirst);
    CHECK(imageHash(light1.toImage()) == imageHash(light2.toImage()));

    // Different state or DPR creates distinct cached entry.
    const QPixmap lightDisabled = openIcon.pixmap(QSize(20, 20), 1.5, QIcon::Disabled, QIcon::Off);
    CHECK(icons.cacheSize() == sizeAfterFirst + 1);
    CHECK(imageHash(light1.toImage()) != imageHash(lightDisabled.toImage()));

    // Switching theme must invalidate cache, emit iconsInvalidated, and repaint QIcon in Dark color.
    int invalidatedCount = 0;
    QObject::connect(&icons, &IconProvider::iconsInvalidated, &app, [&]() { ++invalidatedCount; });
    theme.setThemeMode(ThemeMode::Dark, false);
    CHECK(invalidatedCount >= 1);
    CHECK(icons.cacheSize() == 0);

    const QPixmap dark1 = openIcon.pixmap(QSize(20, 20), 1.5, QIcon::Normal, QIcon::Off);
    CHECK(!dark1.isNull());
    CHECK(imageHash(dark1.toImage()) != imageHash(light1.toImage()));

    // Painting via QPainter on a 2x HiDPI QImage uses crisp 2x device pixels.
    QImage canvas(40, 40, QImage::Format_ARGB32_Premultiplied);
    canvas.setDevicePixelRatio(2.0);
    canvas.fill(Qt::transparent);
    {
        QPainter p(&canvas);
        openIcon.paint(&p, QRect(0, 0, 20, 20), Qt::AlignCenter, QIcon::Normal, QIcon::Off);
    }
    CHECK(countOpaquePixels(canvas) > 20);

    QSettings().clear();
    if (g_failures == 0) std::printf("icons_test: all passed (%d icons verified)\n",
                                     static_cast<int>(requiredIcons.size()));
    return g_failures == 0 ? 0 : 1;
}
