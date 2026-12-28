#pragma once

#include <QImage>
#include <QSize>
#include <QString>

namespace librexpress {

/** Logical (device independent) size of the splash image at scale 1 (16:9). */
QSize splashLogicalSize();

/** The scale (at most 1) at which the splash fits comfortably inside `available` logical pixels. */
qreal splashScaleFor(const QSize& available);

/**
 * Builds everything on the splash that does not change during startup: background, printer's
 * marks, decoration, the logo, the headline, the empty progress track and the footer.
 *
 * `devicePixelRatio` (>= 1) scales the pixel size so the image stays sharp on high-DPI screens;
 * the returned image carries it. `scale` shrinks the logical size for small screens. Returns a
 * null image if the embedded logo cannot be loaded. Needs a QGuiApplication (it draws text).
 */
QImage buildSplashBackground(const QString& version, qreal devicePixelRatio = 1.0, qreal scale = 1.0);

/** `background` plus the current startup step, the filled part of the bar and the percentage. */
QImage drawSplashProgress(const QImage& background, const QString& detail, int percent);

}  // namespace librexpress
