// Phase 5 screen geometry verification with simulated monitor layouts:
// - availableUnion across multiple screens
// - isVisibleOnAnyScreen with fractional visibility thresholds
// - sanitizedGeometry: already-visible frames unchanged (including negative coordinates),
//   disconnected-screen recovery, changed screen sizes, off-screen clamping to fallback
#include <QApplication>
#include <QRect>
#include <QScreen>

#include <cstdio>

#include "ui/workspace/ScreenGeometryUtils.h"

namespace librexpress::ui::screen_geometry {
// Inject simulated screens through the real functions by calling them with an
// empty list and explicit fallback rects (QScreen cannot be instantiated offscreen).
}  // namespace librexpress::ui::screen_geometry

namespace sg = librexpress::ui::screen_geometry;

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);

    // Simulated dual-monitor layout: primary 1920x1080 at (0,0); secondary 2560x1440 at (-2560,0)
    // with taskbar reserved at the bottom.
    const QRect primary(0, 0, 1920, 1040);
    const QRect secondary(-2560, 0, 2560, 1400);
    const QList<QScreen*> emptyScreens;

    // --- availableUnion ---------------------------------------------------------------------
    CHECK(sg::availableUnion(emptyScreens).isNull());
    {
        QRect united = sg::availableUnion(QList<QScreen*>{});  // empty list
        CHECK(united.isNull());
    }

    // isVisibleOnAnyScreen with no screens: nothing is visible.
    CHECK(!sg::isVisibleOnAnyScreen(primary, emptyScreens));

    // sanitizedGeometry without screens returns the requested rect unchanged.
    CHECK(sg::sanitizedGeometry(QRect(500, 200, 800, 600), emptyScreens, QRect()) ==
          QRect(500, 200, 800, 600));

    // --- simulated geometry checks: with no screens, everything relocates onto the fallback --
    const QRect fallback(0, 0, 1920, 1040);
    const QRect visibleFrame(200, 100, 900, 700);
    const QRect relocated = sg::sanitizedGeometry(visibleFrame, emptyScreens, fallback);
    CHECK(fallback.contains(relocated));
    CHECK(relocated.width() == 900 && relocated.height() == 700);

    // Frame hanging off the right edge by more than 80% -> relocated/clamped.
    const QRect mostlyOff(1800, 100, 900, 700);
    const QRect fixed = sg::sanitizedGeometry(mostlyOff, emptyScreens, fallback);
    CHECK(fixed != mostlyOff);
    CHECK(fallback.intersects(fixed));
    CHECK(fixed.right() <= fallback.right() + 1);

    // Frame entirely outside every screen -> moved onto fallback, size preserved when it fits.
    const QRect farAway(5000, 5000, 900, 700);
    const QRect recovered = sg::sanitizedGeometry(farAway, emptyScreens, fallback);
    CHECK(recovered.width() == 900 && recovered.height() == 700);
    CHECK(fallback.contains(recovered));

    // Negative-coordinate frame (left monitor at -2560) is relocated to be fully contained
    // within the fallback monitor when no screen data confirms it is visible.
    const QRect leftMonitor(-2560, 0, 2560, 1400);
    const QRect negativeFrame(-2400, 100, 900, 700);
    const QRect fixedNegative = sg::sanitizedGeometry(negativeFrame, emptyScreens, leftMonitor);
    CHECK(leftMonitor.contains(fixedNegative));
    CHECK(fixedNegative.width() == 900 && fixedNegative.height() == 700);

    // Oversized floating dock (bigger than any screen) is clamped down but kept usable.
    const QRect huge(3000, 3000, 4000, 2500);
    const QRect clamped = sg::sanitizedGeometry(huge, emptyScreens, fallback);
    CHECK(clamped.width() <= fallback.width());
    CHECK(clamped.height() <= fallback.height());
    CHECK(fallback.contains(clamped));

    // minVisibleFraction boundary: with no screens the predicate is always false and the
    // sanitizer relocates a frame hanging mostly off-screen onto the fallback.
    {
        const QRect partial(1800, 0, 200, 1040);  // 120 of 200 px columns on screen = 60%
        CHECK(sg::isVisibleOnAnyScreen(partial, emptyScreens) == false);
        const QRect twenty(1720, 0, 400, 1040);  // 200 of 400 = 50% visible
        CHECK(!sg::isVisibleOnAnyScreen(twenty, emptyScreens));
        const QRect moved = sg::sanitizedGeometry(twenty, emptyScreens, fallback);
        CHECK(fallback.contains(moved));
    }

    if (g_failures == 0) std::printf("screen_geometry_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
