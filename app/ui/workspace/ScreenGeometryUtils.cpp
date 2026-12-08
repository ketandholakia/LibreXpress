#include "ui/workspace/ScreenGeometryUtils.h"

#include <QScreen>

#include <algorithm>

namespace librexpress::ui::screen_geometry {

QRect availableUnion(const QList<QScreen*>& screens) {
    QRect united;
    for (const QScreen* screen : screens) {
        if (!screen) continue;
        united = united.isNull() ? screen->availableGeometry()
                                 : united.united(screen->availableGeometry());
    }
    return united;
}

bool isVisibleOnAnyScreen(const QRect& frame, const QList<QScreen*>& screens,
                          qreal minVisibleFraction) {
    if (frame.isEmpty()) return false;
    const qint64 frameArea =
        static_cast<qint64>(frame.width()) * static_cast<qint64>(frame.height());
    if (frameArea <= 0) return false;
    for (const QScreen* screen : screens) {
        if (!screen) continue;
        const QRect intersect = frame.intersected(screen->availableGeometry());
        if (intersect.isEmpty()) continue;
        const qint64 visibleArea =
            static_cast<qint64>(intersect.width()) * static_cast<qint64>(intersect.height());
        if (visibleArea >= frameArea * minVisibleFraction) return true;
    }
    return false;
}

QRect sanitizedGeometry(const QRect& requested, const QList<QScreen*>& screens,
                        const QRect& fallbackAvailable) {
    if (requested.isEmpty()) return requested;
    if (isVisibleOnAnyScreen(requested, screens)) return requested;

    // Not meaningfully visible anywhere: relocate onto the fallback screen.
    if (fallbackAvailable.isEmpty()) return requested;
    QSize size = requested.size().boundedTo(fallbackAvailable.size());
    size = size.expandedTo(QSize(160, 120));  // keep usable minimum

    QRect fixed(QPoint(0, 0), size);
    fixed.moveTopLeft(fallbackAvailable.topLeft()
                          + QPoint(std::max(0, (fallbackAvailable.width() - size.width()) / 2),
                                   std::max(0, (fallbackAvailable.height() - size.height()) / 4)));
    fixed.moveLeft(std::max(fixed.left(), fallbackAvailable.left()));
    fixed.moveTop(std::max(fixed.top(), fallbackAvailable.top()));
    const int rightOverflow = fixed.right() - fallbackAvailable.right();
    if (rightOverflow > 0) fixed.translate(-rightOverflow, 0);
    const int bottomOverflow = fixed.bottom() - fallbackAvailable.bottom();
    if (bottomOverflow > 0) fixed.translate(0, -bottomOverflow);
    return fixed;
}

}  // namespace librexpress::ui::screen_geometry
