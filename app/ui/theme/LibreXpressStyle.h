#pragma once

#include <QProxyStyle>

#include "ui/theme/DesignTokens.h"

namespace librexpress::ui {

/**
 * QProxyStyle layer over Qt Fusion providing consistent desktop widget metrics,
 * accessible focus rings, crisp HiDPI checkbox/radio indicators, and clean
 * disabled-text behavior without duplicating QSS rules.
 */
class LibreXpressStyle : public QProxyStyle {
    Q_OBJECT
public:
    explicit LibreXpressStyle(const DesignTokens& tokens = lightTokens());

    void setTokens(const DesignTokens& tokens);
    const DesignTokens& tokens() const { return tokens_; }

    int pixelMetric(PixelMetric metric, const QStyleOption* option = nullptr,
                    const QWidget* widget = nullptr) const override;
    QSize sizeFromContents(ContentsType type, const QStyleOption* option,
                           const QSize& contentsSize,
                           const QWidget* widget = nullptr) const override;
    int styleHint(StyleHint hint, const QStyleOption* option = nullptr,
                  const QWidget* widget = nullptr,
                  QStyleHintReturn* returnData = nullptr) const override;
    void drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                       QPainter* painter, const QWidget* widget = nullptr) const override;
    void drawComplexControl(ComplexControl control, const QStyleOptionComplex* option,
                            QPainter* painter, const QWidget* widget = nullptr) const override;

private:
    DesignTokens tokens_;
};

}  // namespace librexpress::ui
