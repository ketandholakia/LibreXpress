#include "SplashScreen.h"

#include <QColor>
#include <QPainter>
#include <QPen>
#include <QRectF>
#include <algorithm>

namespace librexpress {

namespace {
constexpr int kWidth = 760;
constexpr int kHeight = 300;
constexpr int kLogoWidth = 640;  // logical width of the logo inside the card
constexpr int kTopMargin = 26;
}  // namespace

QSize splashLogicalSize() { return QSize(kWidth, kHeight); }

QImage buildSplashImage(qreal devicePixelRatio) {
    const qreal dpr = std::max<qreal>(1.0, devicePixelRatio);
    QImage logo(QStringLiteral(":/librexpress/LibreXpress_logo.png"));
    if (logo.isNull()) return QImage();

    // Downscale in one smooth step to the final physical size; drawing a 2172 px image straight
    // into a 640 px target would alias.
    const int logoPhysW = int(kLogoWidth * dpr + 0.5);
    const QImage scaled = logo.scaledToWidth(logoPhysW, Qt::SmoothTransformation);

    QImage image(int(kWidth * dpr + 0.5), int(kHeight * dpr + 0.5), QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::white);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const qreal logoLogicalH = scaled.height() / dpr;
    painter.drawImage(QRectF((kWidth - kLogoWidth) / 2.0, kTopMargin, kLogoWidth, logoLogicalH), scaled);
    painter.setPen(QPen(QColor(200, 200, 200), 1));
    painter.drawRect(QRectF(0.5, 0.5, kWidth - 1.0, kHeight - 1.0));
    painter.end();
    return image;
}

}  // namespace librexpress
