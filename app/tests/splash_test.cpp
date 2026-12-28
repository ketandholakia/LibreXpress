// Tests for the splash image: 16:9 size, high-DPI and small-screen scaling, dark background, the
// recoloured logo and the progress bar. Runs on the offscreen platform (text needs an app object).
#include <QColor>
#include <QGuiApplication>
#include <QImage>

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

// Pixels matching `test` inside a rectangle given in the 1344x756 design coordinates.
template <typename Test>
static int count(const QImage& image, const QRect& design, Test test) {
    const double sx = image.width() / 1344.0, sy = image.height() / 756.0;
    int n = 0;
    for (int y = int(design.top() * sy); y < int(design.bottom() * sy); ++y)
        for (int x = int(design.left() * sx); x < int(design.right() * sx); ++x)
            if (test(image.pixelColor(x, y))) ++n;
    return n;
}

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);
    using namespace librexpress;

    const QSize logical = splashLogicalSize();
    CHECK(logical.width() * 9 == logical.height() * 16);

    const QImage x1 = buildSplashBackground(QStringLiteral("1.2.3"));
    CHECK(!x1.isNull());
    CHECK(x1.size() == logical);
    CHECK(x1.devicePixelRatio() == 1.0);

    // Opaque dark navy at the corners.
    for (const QPoint& p : {QPoint(2, 2), QPoint(x1.width() - 3, x1.height() - 3)}) {
        const QColor c = x1.pixelColor(p);
        CHECK(c.alpha() == 255);
        CHECK(c.blue() < 110 && c.red() < 110 && c.green() < 90);
    }

    const auto white = [](const QColor& c) { return c.red() > 235 && c.green() > 235 && c.blue() > 235; };
    const auto magenta = [](const QColor& c) { return c.red() > 200 && c.green() < 60 && c.blue() > 80; };
    const auto cyan = [](const QColor& c) { return c.red() < 80 && c.green() > 130 && c.blue() > 190; };

    // The wordmark is white with its magenta X.
    const QRect wordmark(460, 285, 610, 100);
    CHECK(count(x1, wordmark, white) > 3000);
    CHECK(count(x1, wordmark, magenta) > 300);
    // The four control patches at the top right.
    CHECK(count(x1, QRect(1170, 18, 18, 18), cyan) > 0);
    CHECK(count(x1, QRect(1197, 18, 18, 18), magenta) > 0);

    // Progress: the bar is empty at 0, part filled at 42, full at 100; out of range is clamped.
    const QRect leftEnd(405, 637, 40, 9), rightEnd(900, 637, 40, 9);
    const QImage none = drawSplashProgress(x1, QStringLiteral("Step"), 0);
    const QImage part = drawSplashProgress(x1, QStringLiteral("Step"), 42);
    const QImage full = drawSplashProgress(x1, QStringLiteral("Step"), 100);
    CHECK(none.size() == x1.size());
    CHECK(count(none, leftEnd, cyan) == 0);
    CHECK(count(part, leftEnd, cyan) > 0);
    CHECK(count(part, rightEnd, magenta) == 0);
    CHECK(count(full, rightEnd, magenta) > 0);
    CHECK(drawSplashProgress(x1, QStringLiteral("Step"), 250) == full);
    CHECK(x1.pixelColor(2, 2) == full.pixelColor(2, 2));

    // High DPI: pixel size scales, logical size stays.
    const QImage x2 = buildSplashBackground(QStringLiteral("1.2.3"), 2.0);
    CHECK(x2.size() == logical * 2);
    CHECK(x2.devicePixelRatio() == 2.0);
    CHECK(count(drawSplashProgress(x2, QString(), 100), rightEnd, magenta) > 0);
    // Ratios below 1 are clamped to 1.
    CHECK(buildSplashBackground(QStringLiteral("1"), 0.25).size() == logical);

    // Small screens shrink the splash; large ones do not enlarge it.
    CHECK(splashScaleFor(QSize(1920, 1040)) == 1.0);
    const double small = splashScaleFor(QSize(960, 520));
    CHECK(small < 1.0 && logical.width() * small <= 960 && logical.height() * small <= 520);
    CHECK(buildSplashBackground(QStringLiteral("1"), 1.0, small).height() <= 520);

    if (const char* dump = std::getenv("SPLASH_DUMP")) part.save(QString::fromLocal8Bit(dump));
    if (g_failures == 0) std::puts("splash_test: all passed");
    return g_failures == 0 ? 0 : 1;
}
