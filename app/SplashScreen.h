#pragma once

#include <QImage>
#include <QSize>

namespace librexpress {

/** Logical (device independent) size of the splash image. */
QSize splashLogicalSize();

/**
 * Builds the splash image: the LibreXpress logo centred on an opaque white card with a thin
 * border, leaving a strip at the bottom for QSplashScreen's status message. The logo PNG has a
 * transparent background and dark lettering, so the card must stay light.
 *
 * `devicePixelRatio` (>= 1) scales the pixel size so the image stays sharp on high-DPI screens;
 * the returned image carries it. Returns a null image if the embedded logo cannot be loaded.
 */
QImage buildSplashImage(qreal devicePixelRatio = 1.0);

}  // namespace librexpress
