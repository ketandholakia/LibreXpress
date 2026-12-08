// Tests for the splash image: size, high-DPI scaling, light card, and that the logo is drawn.
// QImage and QPainter work without a QGuiApplication, so this runs headless.
#include <QColor>
#include <QImage>
#include <QRgb>

#include <cstdio>
#include <cstdlib>

#include "../SplashScreen.h"

static int g_failures = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            std::printf("FAIL line %d: %s\n", __LINE__, #cond);                      \
            ++g_failures;                                                            \
        }                                                                            \
    } while (0)

// Number of pixels in the image that are clearly not the light card (the logo's ink).
static int inkPixels(const QImage& image) {
    int ink = 0;
    for (int y = 0; y < image.height(); y += 2)
        for (int x = 0; x < image.width(); x += 2) {
            const QColor c = image.pixelColor(x, y);
            if (c.red() < 200 || c.green() < 200 || c.blue() < 200) ++ink;
        }
    return ink;
}

int main() {
    using namespace librexpress;
    const QSize logical = splashLogicalSize();
    CHECK(logical.width() > 0 && logical.height() > 0);

    const QImage x1 = buildSplashImage(1.0);
    CHECK(!x1.isNull());
    if (const char* dump = std::getenv("SPLASH_DUMP")) x1.save(QString::fromLocal8Bit(dump));
    CHECK(x1.size() == logical);
    CHECK(x1.devicePixelRatio() == 1.0);

    // Opaque light card: no transparent pixel at any corner, and the corners are not dark.
    const QPoint corners[4] = {{1, 1}, {x1.width() - 2, 1}, {1, x1.height() - 2},
                               {x1.width() - 2, x1.height() - 2}};
    for (const QPoint& p : corners) {
        const QColor c = x1.pixelColor(p);
        CHECK(c.alpha() == 255);
        CHECK(c.red() > 230 && c.green() > 230 && c.blue() > 230);
    }

    // The logo is drawn: plenty of non-card pixels, in the centred area and not at the bottom
    // strip that QSplashScreen reserves for its message.
    CHECK(inkPixels(x1) > 2000);
    const QImage bottom = x1.copy(0, x1.height() - 40, x1.width(), 36);
    CHECK(inkPixels(bottom) == 0);

    // Magenta from the logo's X is present (it proves the colored logo, not a placeholder).
    bool magenta = false;
    for (int y = 0; y < x1.height() && !magenta; ++y)
        for (int x = 0; x < x1.width(); ++x) {
            const QColor c = x1.pixelColor(x, y);
            if (c.red() > 200 && c.green() < 60 && c.blue() > 80 && c.blue() < 200) { magenta = true; break; }
        }
    CHECK(magenta);

    // High DPI: pixel size scales, logical size stays, and the card is still opaque.
    const QImage x2 = buildSplashImage(2.0);
    CHECK(!x2.isNull());
    CHECK(x2.size() == logical * 2);
    CHECK(x2.devicePixelRatio() == 2.0);
    CHECK(x2.pixelColor(2, 2).alpha() == 255);
    CHECK(inkPixels(x2) > inkPixels(x1));

    // Ratios below 1 are clamped to 1.
    CHECK(buildSplashImage(0.25).size() == logical);

    if (g_failures == 0) std::puts("splash_test: all passed");
    return g_failures == 0 ? 0 : 1;
}
