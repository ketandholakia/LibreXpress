#include "ui/theme/LibreXpressStyle.h"

#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPushButton>
#include <QStyleFactory>
#include <QStyleOption>
#include <QStyleOptionComboBox>
#include <QStyleOptionMenuItem>
#include <QStyleOptionSpinBox>
#include <QTabBar>

#include <algorithm>

namespace librexpress::ui {

namespace {

QStyle* createBaseStyle() {
    if (QStyle* fusion = QStyleFactory::create(QStringLiteral("Fusion"))) return fusion;
    return nullptr;
}

void drawCheckIndicator(const DesignTokens& tokens, const QStyleOption* option, QPainter* painter) {
    const bool enabled = option->state.testFlag(QStyle::State_Enabled);
    const bool checked = option->state.testFlag(QStyle::State_On);
    const bool partial = option->state.testFlag(QStyle::State_NoChange);
    const bool hovered = option->state.testFlag(QStyle::State_MouseOver);
    const bool sunken = option->state.testFlag(QStyle::State_Sunken);

    const int side = std::min(option->rect.width(), option->rect.height());
    const QRectF box(option->rect.center().x() - side / 2.0 + 0.5,
                     option->rect.center().y() - side / 2.0 + 0.5,
                     std::max(10.0, side - 1.0), std::max(10.0, side - 1.0));

    QColor fill = tokens.surface;
    QColor border = tokens.borderStrong;
    QColor mark = tokens.accentText;

    if (!enabled) {
        fill = (checked || partial) ? tokens.disabledBorder : tokens.disabledBg;
        border = tokens.disabledBorder;
        mark = tokens.textDisabled;
    } else if (checked || partial) {
        fill = sunken ? tokens.accentPressed : (hovered ? tokens.accentHover : tokens.accent);
        border = fill;
    } else {
        if (sunken) {
            fill = tokens.pressedBg;
            border = tokens.accent;
        } else if (hovered) {
            fill = tokens.hoverBg;
            border = tokens.accent;
        }
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(border, 1.0));
    painter->setBrush(fill);
    painter->drawRoundedRect(box, 3.0, 3.0);

    if (checked) {
        QPainterPath check;
        check.moveTo(box.left() + box.width() * 0.24, box.top() + box.height() * 0.53);
        check.lineTo(box.left() + box.width() * 0.43, box.top() + box.height() * 0.72);
        check.lineTo(box.left() + box.width() * 0.77, box.top() + box.height() * 0.30);
        QPen pen(mark, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(check);
    } else if (partial) {
        QPen pen(mark, 1.8, Qt::SolidLine, Qt::RoundCap);
        painter->setPen(pen);
        const qreal y = box.center().y();
        painter->drawLine(QPointF(box.left() + box.width() * 0.25, y),
                          QPointF(box.right() - box.width() * 0.25, y));
    }
    painter->restore();
}

void drawRadioIndicator(const DesignTokens& tokens, const QStyleOption* option, QPainter* painter) {
    const bool enabled = option->state.testFlag(QStyle::State_Enabled);
    const bool checked = option->state.testFlag(QStyle::State_On);
    const bool hovered = option->state.testFlag(QStyle::State_MouseOver);
    const bool sunken = option->state.testFlag(QStyle::State_Sunken);

    const int side = std::min(option->rect.width(), option->rect.height());
    const QRectF circle(option->rect.center().x() - side / 2.0 + 0.5,
                        option->rect.center().y() - side / 2.0 + 0.5,
                        std::max(10.0, side - 1.0), std::max(10.0, side - 1.0));

    QColor fill = tokens.surface;
    QColor border = tokens.borderStrong;
    QColor dot = tokens.accentText;

    if (!enabled) {
        fill = tokens.disabledBg;
        border = tokens.disabledBorder;
        dot = tokens.textDisabled;
    } else if (checked) {
        fill = sunken ? tokens.accentPressed : (hovered ? tokens.accentHover : tokens.accent);
        border = fill;
    } else if (sunken) {
        fill = tokens.pressedBg;
        border = tokens.accent;
    } else if (hovered) {
        fill = tokens.hoverBg;
        border = tokens.accent;
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(border, 1.0));
    painter->setBrush(fill);
    painter->drawEllipse(circle);

    if (checked) {
        const qreal inset = circle.width() * 0.29;
        painter->setPen(Qt::NoPen);
        painter->setBrush(dot);
        painter->drawEllipse(circle.adjusted(inset, inset, -inset, -inset));
    }
    painter->restore();
}

void drawChevron(QPainter* painter, const QRectF& rect, bool up, const QColor& color) {
    const qreal cx = rect.center().x();
    const qreal cy = rect.center().y();
    const qreal halfW = std::min(rect.width(), 12.0) * 0.27;
    const qreal halfH = std::min(rect.height(), 10.0) * 0.18;

    QPainterPath path;
    if (up) {
        path.moveTo(cx - halfW, cy + halfH);
        path.lineTo(cx, cy - halfH);
        path.lineTo(cx + halfW, cy + halfH);
    } else {
        path.moveTo(cx - halfW, cy - halfH);
        path.lineTo(cx, cy + halfH);
        path.lineTo(cx + halfW, cy - halfH);
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(path);
    painter->restore();
}

}  // namespace

LibreXpressStyle::LibreXpressStyle(const DesignTokens& tokens)
    : QProxyStyle(createBaseStyle()), tokens_(tokens) {}

void LibreXpressStyle::setTokens(const DesignTokens& tokens) { tokens_ = tokens; }

int LibreXpressStyle::pixelMetric(PixelMetric metric, const QStyleOption* option,
                                  const QWidget* widget) const {
    switch (metric) {
        case PM_ScrollBarExtent:
            return tokens_.scrollbarWidth;
        case PM_ToolBarItemSpacing:
            return tokens_.spaceXs;
        case PM_ToolBarFrameWidth:
            return 2;
        case PM_MenuHMargin:
            return 2;
        case PM_MenuVMargin:
            return 4;
        case PM_TabBarTabVSpace:
            return tokens_.spaceSm;
        case PM_TabBarTabHSpace:
            return tokens_.spaceLg;
        case PM_FocusFrameHMargin:
        case PM_FocusFrameVMargin:
            return tokens_.focusRingWidth;
        case PM_SmallIconSize:
        case PM_ToolBarIconSize:
            return tokens_.iconSm;
        case PM_IndicatorWidth:
        case PM_IndicatorHeight:
        case PM_ExclusiveIndicatorWidth:
        case PM_ExclusiveIndicatorHeight:
            return 15;
        case PM_CheckBoxLabelSpacing:
        case PM_RadioButtonLabelSpacing:
            return tokens_.spaceSm - 2;
        case PM_ButtonMargin:
            return tokens_.spaceXs;
        default:
            return QProxyStyle::pixelMetric(metric, option, widget);
    }
}

QSize LibreXpressStyle::sizeFromContents(ContentsType type, const QStyleOption* option,
                                         const QSize& contentsSize,
                                         const QWidget* widget) const {
    QSize size = QProxyStyle::sizeFromContents(type, option, contentsSize, widget);
    switch (type) {
        case CT_PushButton:
            size.setHeight(std::max(size.height(), tokens_.controlHeight));
            break;
        case CT_ComboBox:
        case CT_SpinBox:
        case CT_LineEdit:
            size.setHeight(std::max(size.height(), tokens_.controlHeight));
            break;
        case CT_TabBarTab:
            size.setHeight(std::max(size.height(), tokens_.tabHeight));
            break;
        case CT_MenuItem: {
            if (const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option)) {
                if (item->menuItemType != QStyleOptionMenuItem::Separator) {
                    size.setHeight(std::max(size.height(), tokens_.menuItemHeight));
                }
            }
            break;
        }
        default:
            break;
    }
    return size;
}

int LibreXpressStyle::styleHint(StyleHint hint, const QStyleOption* option,
                                const QWidget* widget,
                                QStyleHintReturn* returnData) const {
    switch (hint) {
        case SH_EtchDisabledText:
        case SH_DitherDisabledText:
        case SH_ComboBox_Popup:
            return 0;
        case SH_ItemView_ShowDecorationSelected:
        case SH_Menu_SloppySubMenus:
        case SH_UnderlineShortcut:
            return 1;
        case SH_ToolTip_WakeUpDelay:
            return 450;
        default:
            return QProxyStyle::styleHint(hint, option, widget, returnData);
    }
}

void LibreXpressStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                                     QPainter* painter, const QWidget* widget) const {
    if (!option || !painter) {
        QProxyStyle::drawPrimitive(element, option, painter, widget);
        return;
    }
    switch (element) {
        case PE_FrameFocusRect: {
            // Push buttons show focus through their stylesheet border; an extra ring inside the
            // button cut through the label text.
            if (qobject_cast<const QPushButton*>(widget)) return;
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            const bool isTabBar = qobject_cast<const QTabBar*>(widget) != nullptr;
            const qreal penW = isTabBar ? 1.5 : static_cast<qreal>(tokens_.focusRingWidth);
            const qreal inset = penW / 2.0;
            QRectF r = QRectF(option->rect).adjusted(inset, inset, -inset, -inset);
            if (isTabBar) {
                // Keep the focus ring away from the tab label glyphs.
                r = QRectF(option->rect).adjusted(-3.0, -2.0, 3.0, 2.0);
            }
            QPen pen(tokens_.focusRing, penW);
            pen.setJoinStyle(Qt::RoundJoin);
            painter->setPen(pen);
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(r, tokens_.radiusSm, tokens_.radiusSm);
            painter->restore();
            return;
        }
        case PE_IndicatorCheckBox:
        case PE_IndicatorItemViewItemCheck:
            drawCheckIndicator(tokens_, option, painter);
            return;
        case PE_IndicatorRadioButton:
            drawRadioIndicator(tokens_, option, painter);
            return;
        default:
            QProxyStyle::drawPrimitive(element, option, painter, widget);
            return;
    }
}

void LibreXpressStyle::drawComplexControl(ComplexControl control,
                                          const QStyleOptionComplex* option,
                                          QPainter* painter, const QWidget* widget) const {
    if (!option || !painter) {
        QProxyStyle::drawComplexControl(control, option, painter, widget);
        return;
    }

    if (control == CC_SpinBox) {
        const auto* spin = qstyleoption_cast<const QStyleOptionSpinBox*>(option);
        if (!spin) {
            QProxyStyle::drawComplexControl(control, option, painter, widget);
            return;
        }
        const bool enabled = spin->state.testFlag(State_Enabled);
        const bool focused = spin->state.testFlag(State_HasFocus);
        const bool hovered = spin->state.testFlag(State_MouseOver);

        const QColor fill = enabled ? tokens_.surface : tokens_.disabledBg;
        const QColor border = !enabled ? tokens_.disabledBorder
                              : focused ? tokens_.focusRing
                              : hovered ? tokens_.borderStrong
                                        : tokens_.border;

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        const QRectF frame = QRectF(spin->rect).adjusted(0.5, 0.5, -0.5, -0.5);
        painter->setPen(QPen(border, 1.0));
        painter->setBrush(fill);
        painter->drawRoundedRect(frame, tokens_.radiusSm, tokens_.radiusSm);

        const QRect upRect = subControlRect(CC_SpinBox, spin, SC_SpinBoxUp, widget);
        const QRect downRect = subControlRect(CC_SpinBox, spin, SC_SpinBoxDown, widget);
        const bool upEnabled = enabled && spin->stepEnabled.testFlag(QAbstractSpinBox::StepUpEnabled);
        const bool downEnabled = enabled && spin->stepEnabled.testFlag(QAbstractSpinBox::StepDownEnabled);

        if (upRect.isValid() && downRect.isValid()) {
            const qreal dividerX = std::min(upRect.left(), downRect.left()) - 0.5;
            painter->setPen(QPen(enabled ? tokens_.separator : tokens_.disabledBorder, 1.0));
            painter->drawLine(QPointF(dividerX, frame.top() + 2.0), QPointF(dividerX, frame.bottom() - 2.0));
            const qreal midY = (upRect.bottom() + downRect.top()) * 0.5 + 0.5;
            painter->drawLine(QPointF(dividerX, midY), QPointF(frame.right() - 1.0, midY));
        }

        const auto paintStepBtn = [&](const QRect& r, SubControl sc, bool btnEnabled, bool isUp) {
            if (!r.isValid()) return;
            const bool active = btnEnabled && spin->activeSubControls.testFlag(sc);
            const bool sunken = active && spin->state.testFlag(State_Sunken);
            const bool over = active && spin->state.testFlag(State_MouseOver);
            if (sunken || over) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(sunken ? tokens_.pressedBg : tokens_.hoverBg);
                painter->drawRect(r.adjusted(0, 1, -1, -1));
            }
            const QColor arrowColor = btnEnabled ? tokens_.textMuted : tokens_.textDisabled;
            drawChevron(painter, QRectF(r), isUp, arrowColor);
        };
        paintStepBtn(upRect, SC_SpinBoxUp, upEnabled, true);
        paintStepBtn(downRect, SC_SpinBoxDown, downEnabled, false);
        painter->restore();
        return;
    }

    if (control == CC_ComboBox) {
        const auto* combo = qstyleoption_cast<const QStyleOptionComboBox*>(option);
        if (!combo) {
            QProxyStyle::drawComplexControl(control, option, painter, widget);
            return;
        }
        const bool enabled = combo->state.testFlag(State_Enabled);
        const bool focused = combo->state.testFlag(State_HasFocus);
        const bool hovered = combo->state.testFlag(State_MouseOver);
        const bool sunken = combo->state.testFlag(State_On) || combo->state.testFlag(State_Sunken);

        const QColor fill = !enabled ? tokens_.disabledBg
                            : sunken ? tokens_.pressedBg
                            : hovered ? tokens_.hoverBg
                                      : tokens_.surface;
        const QColor border = !enabled ? tokens_.disabledBorder
                              : focused ? tokens_.focusRing
                              : hovered ? tokens_.borderStrong
                                        : tokens_.border;

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        const QRectF frame = QRectF(combo->rect).adjusted(0.5, 0.5, -0.5, -0.5);
        painter->setPen(QPen(border, 1.0));
        painter->setBrush(fill);
        painter->drawRoundedRect(frame, tokens_.radiusSm, tokens_.radiusSm);

        const QRect arrowRect = subControlRect(CC_ComboBox, combo, SC_ComboBoxArrow, widget);
        if (arrowRect.isValid()) {
            const qreal dividerX = arrowRect.left() - 0.5;
            painter->setPen(QPen(enabled ? tokens_.separator : tokens_.disabledBorder, 1.0));
            painter->drawLine(QPointF(dividerX, frame.top() + 3.0), QPointF(dividerX, frame.bottom() - 3.0));
            drawChevron(painter, QRectF(arrowRect), false, enabled ? tokens_.textMuted : tokens_.textDisabled);
        }
        painter->restore();
        return;
    }

    QProxyStyle::drawComplexControl(control, option, painter, widget);
}

}  // namespace librexpress::ui
