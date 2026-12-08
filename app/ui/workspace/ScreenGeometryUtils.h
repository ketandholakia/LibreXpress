#pragma once

#include <QList>
#include <QRect>

class QScreen;

namespace librexpress::ui::screen_geometry {

/** Union of the available geometries of all screens (empty rect when none). */
QRect availableUnion(const QList<QScreen*>& screens);

/** True when at least `minVisibleFraction` of `frame` intersects any screen's available geometry. */
bool isVisibleOnAnyScreen(const QRect& frame, const QList<QScreen*>& screens,
                          qreal minVisibleFraction = 0.2);

/**
 * Clamps `requested` so a meaningful part of it is visible:
 * - if it already satisfies isVisibleOnAnyScreen, it is returned unchanged
 *   (negative coordinates on valid left/bottom monitors are preserved);
 * - otherwise it is moved (then size-clamped) onto `fallbackAvailable`.
 */
QRect sanitizedGeometry(const QRect& requested, const QList<QScreen*>& screens,
                        const QRect& fallbackAvailable);

}  // namespace librexpress::ui::screen_geometry
