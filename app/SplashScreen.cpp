// The splash is painted in the coordinates of a 1344x756 design and scaled to the target size.
#include "SplashScreen.h"

#include <QFont>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QRadialGradient>
#include <algorithm>

namespace librexpress {

namespace {
constexpr int kWidth = 640;  // logical size at scale 1
constexpr int kHeight = 360;
constexpr qreal kDesignWidth = 1344.0;
constexpr qreal kDesignHeight = 756.0;
constexpr int kFooterFont = 21;  // design units; about 10 px on screen at scale 1

const QColor kCyan(0, 163, 224);
const QColor kMagenta(236, 0, 114);
const QColor kYellow(253, 209, 0);
const QColor kBlack(8, 8, 10);
const QColor kMuted(150, 160, 176);
const QRectF kTrack(395, 631, 555, 21);

QFont splashFont(int pixelSize, QFont::Weight weight = QFont::Normal) {
    QFont font(QStringLiteral("Segoe UI"));
    font.setPixelSize(pixelSize);
    font.setWeight(weight);
    font.setStyleStrategy(QFont::PreferAntialias);
    font.setHintingPreference(QFont::PreferNoHinting);
    return font;
}

void drawText(QPainter& p, const QPointF& baseline, const QString& text, const QFont& font,
              const QColor& color, Qt::Alignment align = Qt::AlignLeft) {
    const qreal width = QFontMetricsF(font).horizontalAdvance(text);
    qreal x = baseline.x();
    if (align & Qt::AlignHCenter) x -= width / 2;
    if (align & Qt::AlignRight) x -= width;
    p.setFont(font);
    p.setPen(color);
    p.drawText(QPointF(x, baseline.y()), text);
}

// The logo PNG is made for light backgrounds. Turns its neutral (black, grey) lettering, frame
// and outlines white, keeping the black that is part of the CMYK artwork.
QImage logoForDarkBackground(const QImage& source) {
    QImage logo = source.convertToFormat(QImage::Format_ARGB32);
    const QPoint targets[] = {{303, 90}, {92, 357}, {518, 357}, {303, 630}};
    const QRect blackStroke(290, 388, 175, 135);  // the K stroke of the X
    const QRect blackRule(1765, 470, 370, 42);    // the K part of the rule under the wordmark
    for (int y = 0; y < logo.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(logo.scanLine(y));
        for (int x = 0; x < logo.width(); ++x) {
            const QRgb c = line[x];
            const int hi = std::max({qRed(c), qGreen(c), qBlue(c)});
            const int lo = std::min({qRed(c), qGreen(c), qBlue(c)});
            if (hi - lo >= 90 || (hi >= 110 && hi - lo >= 40)) continue;  // a colour
            if (blackStroke.contains(x, y) || blackRule.contains(x, y)) continue;
            const bool inTarget = std::any_of(std::begin(targets), std::end(targets), [&](const QPoint& t) {
                const QPoint d = QPoint(x, y) - t;
                return QPoint::dotProduct(d, d) < 30 * 30;
            });
            if (!inTarget) line[x] = qRgba(255, 255, 255, qAlpha(c));
        }
    }
    return logo;
}

void drawGlow(QPainter& p, const QPointF& centre, qreal radius, QColor color) {
    QRadialGradient glow(centre, radius);
    glow.setColorAt(0, color);
    color.setAlpha(0);
    glow.setColorAt(1, color);
    p.fillRect(QRectF(centre.x() - radius, centre.y() - radius, 2 * radius, 2 * radius), glow);
}

// A bundle of thin, slightly offset curves.
void drawWaves(QPainter& p, const QPointF& start, const QPointF& c1, const QPointF& c2,
               const QPointF& end, const QColor& from, const QColor& to) {
    QLinearGradient gradient(start, end);
    gradient.setColorAt(0, from);
    gradient.setColorAt(1, to);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QBrush(gradient), 0.9));
    for (int i = 0; i < 14; ++i) {
        QPainterPath path(start + QPointF(0, i * 6.0));
        path.cubicTo(c1 + QPointF(i * 3.0, i * 9.0), c2 + QPointF(-i * 4.0, i * 1.5),
                     end + QPointF(0, i * 4.5));
        p.drawPath(path);
    }
}

// A translucent sheet of paper with a folded top right corner.
void drawPage(QPainter& p, const QRectF& r, qreal fold) {
    QPainterPath page;
    page.moveTo(r.left() + 10, r.top());
    page.lineTo(r.right() - fold, r.top());
    page.lineTo(r.right(), r.top() + fold);
    page.lineTo(r.right(), r.bottom() - 10);
    page.quadTo(r.bottomRight(), QPointF(r.right() - 10, r.bottom()));
    page.lineTo(r.left() + 10, r.bottom());
    page.quadTo(r.bottomLeft(), QPointF(r.left(), r.bottom() - 10));
    page.lineTo(r.left(), r.top() + 10);
    page.quadTo(r.topLeft(), QPointF(r.left() + 10, r.top()));
    p.setPen(QPen(QColor(255, 255, 255, 60), 1.5));
    p.setBrush(QColor(255, 255, 255, 14));
    p.drawPath(page);
    if (fold > 0)
        p.drawPolyline(QPolygonF({{r.right() - fold, r.top()}, {r.right() - fold, r.top() + fold},
                                  {r.right(), r.top() + fold}}));
}

void drawRegistrationTarget(QPainter& p, const QPointF& c) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 90), 1.2));
    p.drawEllipse(c, 8, 8);
    p.drawEllipse(c, 3, 3);
    p.drawLine(c - QPointF(13, 0), c + QPointF(13, 0));
    p.drawLine(c - QPointF(0, 13), c + QPointF(0, 13));
}

void drawPrinterMarks(QPainter& p) {
    const QColor line(255, 255, 255, 60);
    p.setPen(QPen(line, 1));
    p.setBrush(Qt::NoBrush);
    // Trim frame, footer rule and corner crop marks.
    p.drawRect(QRectF(53.5, 52.5, 1237, 651));
    for (qreal x : {43.5, 1300.5})
        for (qreal y : {41.5, 714.5}) {
            const qreal dx = x < kDesignWidth / 2 ? -34 : 34;
            const qreal dy = y < kDesignHeight / 2 ? -34 : 34;
            p.drawLine(QPointF(x, y), QPointF(x + dx, y));
            p.drawLine(QPointF(x, y), QPointF(x, y + dy));
        }
    // Centre marks on the four edges.
    for (const QPointF& c : {QPointF(672, 25), QPointF(672, 730), QPointF(26, 378), QPointF(1318, 378),
                             QPointF(168, 172), QPointF(1174, 585)}) {
        p.drawLine(c - QPointF(26, 0), c + QPointF(26, 0));
        p.drawLine(c - QPointF(0, 22), c + QPointF(0, 22));
    }
    for (const QPointF& c : {QPointF(81, 25), QPointF(26, 80), QPointF(26, 676), QPointF(1318, 80),
                             QPointF(1318, 676)})
        drawRegistrationTarget(p, c);
    // Screen-angle stars.
    for (const QPointF& c : {QPointF(24, 25), QPointF(1319, 731)}) {
        p.setPen(QPen(line, 0.8));
        for (int i = 0; i < 36; ++i) {
            p.save();
            p.translate(c);
            p.rotate(i * 10);
            p.drawLine(QPointF(2, 0), QPointF(13, 0));
            p.restore();
        }
    }
    // C, M, Y, K control patches.
    const QColor patches[] = {kCyan, kMagenta, kYellow, kBlack};
    for (int i = 0; i < 4; ++i) p.fillRect(QRectF(1168 + i * 27.5, 16, 22, 22), patches[i]);
}

void drawBackground(QPainter& p) {
    const QRectF all(0, 0, kDesignWidth, kDesignHeight);
    QLinearGradient navy(all.topLeft(), all.bottomRight());
    navy.setColorAt(0, QColor(31, 39, 54));
    navy.setColorAt(0.5, QColor(21, 29, 43));
    navy.setColorAt(1, QColor(27, 32, 46));
    p.fillRect(all, navy);

    drawGlow(p, {60, 560}, 330, QColor(150, 20, 100, 80));
    drawGlow(p, {1290, 90}, 340, QColor(160, 20, 100, 85));
    drawGlow(p, {1150, 420}, 260, QColor(0, 110, 160, 60));
    drawGlow(p, {250, 330}, 250, QColor(0, 110, 160, 45));

    p.setPen(QPen(QColor(255, 255, 255, 16), 1));
    for (qreal x = 103.5; x < 1290; x += 50) p.drawLine(QPointF(x, 53), QPointF(x, 655));
    for (qreal y = 102.5; y < 660; y += 50) p.drawLine(QPointF(54, y), QPointF(1290, y));

    drawWaves(p, {0, 505}, {170, 640}, {230, 330}, {455, 505}, QColor(0, 163, 224, 90),
              QColor(236, 0, 114, 15));
    drawWaves(p, {880, 40}, {1060, 250}, {1150, 40}, {1344, 190}, QColor(236, 0, 114, 15),
              QColor(253, 209, 0, 90));

    drawPage(p, QRectF(138, 327, 130, 224), 0);
    drawPage(p, QRectF(186, 292, 128, 231), 0);
    drawPage(p, QRectF(1021, 196, 169, 244), 48);
    drawPage(p, QRectF(971, 237, 173, 244), 48);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 30));
    p.drawPolygon(QPolygonF({{226, 178}, {226, 232}, {172, 232}}));
    p.drawPolygon(QPolygonF({{1120, 520}, {1172, 520}, {1120, 572}}));
    QPainterPath sparkle(QPointF(1224, 612));
    for (const QPointF& tip : {QPointF(1248, 636), QPointF(1224, 660), QPointF(1200, 636), QPointF(1224, 612)})
        sparkle.quadTo(QPointF(1224, 636), tip);
    p.setBrush(QColor(255, 255, 255, 70));
    p.drawPath(sparkle);
}

QPainter& prepare(QPainter& p, const QImage& image) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing |
                     QPainter::SmoothPixmapTransform);
    // The painter already works in logical pixels (the image carries its device pixel ratio).
    const QSizeF logical = QSizeF(image.size()) / image.devicePixelRatio();
    p.scale(logical.width() / kDesignWidth, logical.height() / kDesignHeight);
    return p;
}
}  // namespace

QSize splashLogicalSize() { return QSize(kWidth, kHeight); }

qreal splashScaleFor(const QSize& available) {
    if (available.isEmpty()) return 1.0;
    return std::min({1.0, 0.9 * available.width() / kWidth, 0.9 * available.height() / kHeight});
}

QImage buildSplashBackground(const QString& version, qreal devicePixelRatio, qreal scale) {
    const qreal dpr = std::max<qreal>(1.0, devicePixelRatio);
    const qreal fit = std::clamp<qreal>(scale, 0.25, 1.0);
    const QImage logo(QStringLiteral(":/librexpress/LibreXpress_logo.png"));
    if (logo.isNull()) return QImage();

    QImage image(qRound(kWidth * fit * dpr), qRound(kHeight * fit * dpr),
                 QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::black);

    QPainter painter(&image);
    prepare(painter, image);
    drawBackground(painter);
    drawPrinterMarks(painter);

    // The logo, downscaled in one smooth step to its final physical size to avoid aliasing.
    const qreal logoScale = 829.0 / 2100.0;  // design units per logo pixel
    const QRectF logoRect(243 - 35 * logoScale, 218 - 28 * logoScale, logo.width() * logoScale,
                          logo.height() * logoScale);
    const int physical = qRound(logoRect.width() * image.width() / kDesignWidth);
    painter.drawImage(logoRect, logoForDarkBackground(logo).scaledToWidth(physical, Qt::SmoothTransformation));

    drawText(painter, {672, 581}, QStringLiteral("Loading Prepress Modules…"),
             splashFont(25, QFont::DemiBold), Qt::white, Qt::AlignHCenter);

    painter.setPen(QPen(QColor(255, 255, 255, 80), 1.5));
    painter.setBrush(QColor(255, 255, 255, 28));
    painter.drawRoundedRect(kTrack, kTrack.height() / 2, kTrack.height() / 2);

    painter.setPen(QPen(QColor(255, 255, 255, 50), 1));
    painter.drawLine(QPointF(54, 703.5), QPointF(1290, 703.5));
    drawText(painter, {74, 685}, QStringLiteral("Version %1").arg(version), splashFont(kFooterFont), kMuted);
    drawText(painter, {74, 736},
             QStringLiteral("© LibreXpress Contributors • Open Source Project"), splashFont(kFooterFont), kMuted);
    return image;
}

QImage drawSplashProgress(const QImage& background, const QString& detail, int percent) {
    if (background.isNull()) return background;
    const int done = std::clamp(percent, 0, 100);
    QImage image = background.copy();
    QPainter painter(&image);
    prepare(painter, image);

    drawText(painter, {672, 608}, detail, splashFont(17), kMuted, Qt::AlignHCenter);

    if (done > 0) {
        const QRectF inner = kTrack.adjusted(3, 3, -3, -3);
        const qreal radius = inner.height() / 2;
        const QRectF fill(inner.left(), inner.top(),
                          std::max(inner.height(), inner.width() * done / 100.0), inner.height());
        // Spread over the whole track, so the colour at a position does not move as it fills.
        QLinearGradient gradient(inner.topLeft(), inner.topRight());
        gradient.setColorAt(0.0, kCyan);
        gradient.setColorAt(0.25, kYellow);
        gradient.setColorAt(0.45, kMagenta);
        gradient.setColorAt(1.0, kMagenta);
        painter.setPen(Qt::NoPen);
        painter.setBrush(gradient);
        painter.drawRoundedRect(fill, radius, radius);
        drawGlow(painter, {fill.right() - radius, fill.center().y()}, 14, QColor(255, 255, 255, 170));
    }

    const QString status = done < 100 ? QStringLiteral("Readying workspace… %1%")
                                      : QStringLiteral("Ready %1%");
    drawText(painter, {1268, 736}, status.arg(done), splashFont(kFooterFont), kMuted, Qt::AlignRight);
    return image;
}

}  // namespace librexpress
