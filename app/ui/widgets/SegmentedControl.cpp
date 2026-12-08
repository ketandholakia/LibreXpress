#include "ui/widgets/SegmentedControl.h"

#include "ui/actions/ActionRegistry.h"
#include "ui/theme/ThemeManager.h"

#include <QAction>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QToolTip>

#include <algorithm>

namespace librexpress::ui {

namespace {

QString cleanLabel(const QAction* action) {
    if (!action) return {};
    QString text = action->iconText();
    if (text.isEmpty()) text = action->text();
    text.replace(QLatin1String("&&"), QLatin1String("\x01"));
    text.remove(QLatin1Char('&'));
    text.replace(QLatin1Char('\x01'), QLatin1Char('&'));
    return text.trimmed();
}

}  // namespace

SegmentedControl::SegmentedControl(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this](ResolvedTheme, ThemeMode) { update(); });
}

int SegmentedControl::addSegment(const QString& label, const QString& toolTip,
                                 const QString& accessibleName) {
    Segment seg;
    seg.label = label;
    seg.toolTip = toolTip;
    seg.accessibleName = accessibleName.isEmpty() ? label : accessibleName;
    seg.enabled = true;
    segments_.append(seg);
    const int idx = segments_.size() - 1;
    if (currentIndex_ < 0 && seg.enabled) {
        currentIndex_ = idx;
        focusedIndex_ = idx;
    }
    updateAccessibleSummary();
    updateGeometry();
    update();
    return idx;
}

int SegmentedControl::addAction(QAction* action) {
    if (!action) return -1;
    Segment seg;
    seg.action = action;
    seg.label = cleanLabel(action);
    seg.toolTip = action->toolTip();
    const QString propName = action->property(ActionRegistry::kPropAccessibleName).toString();
    seg.accessibleName = propName.isEmpty() ? seg.label : propName;
    seg.enabled = action->isEnabled();
    segments_.append(seg);
    const int idx = segments_.size() - 1;

    if (action->isChecked()) {
        currentIndex_ = idx;
        focusedIndex_ = idx;
    } else if (currentIndex_ < 0 && seg.enabled) {
        currentIndex_ = idx;
        focusedIndex_ = idx;
    }

    connect(action, &QAction::changed, this, &SegmentedControl::syncFromActions);
    connect(action, &QAction::toggled, this, &SegmentedControl::syncFromActions);

    updateAccessibleSummary();
    updateGeometry();
    update();
    return idx;
}

void SegmentedControl::setCurrentIndex(int index) {
    if (index < 0 || index >= segments_.size()) return;
    if (!segments_[index].enabled) return;
    activateSegment(index);
}

void SegmentedControl::setSegmentEnabled(int index, bool enabled) {
    if (index < 0 || index >= segments_.size()) return;
    if (segments_[index].action) {
        segments_[index].action->setEnabled(enabled);
        return;
    }
    if (segments_[index].enabled == enabled) return;
    segments_[index].enabled = enabled;
    if (!enabled && focusedIndex_ == index) {
        focusedIndex_ = firstEnabledIndex();
    }
    update();
}

bool SegmentedControl::isSegmentEnabled(int index) const {
    if (index < 0 || index >= segments_.size()) return false;
    return segments_[index].enabled;
}

QString SegmentedControl::segmentLabel(int index) const {
    if (index < 0 || index >= segments_.size()) return {};
    return segments_[index].label;
}

QString SegmentedControl::segmentToolTip(int index) const {
    if (index < 0 || index >= segments_.size()) return {};
    return segments_[index].toolTip;
}

QString SegmentedControl::segmentAccessibleName(int index) const {
    if (index < 0 || index >= segments_.size()) return {};
    return segments_[index].accessibleName;
}

QAction* SegmentedControl::segmentAction(int index) const {
    if (index < 0 || index >= segments_.size()) return nullptr;
    return segments_[index].action.data();
}

void SegmentedControl::setCompact(bool compact) {
    if (compact_ == compact) return;
    compact_ = compact;
    updateGeometry();
    update();
}

QSize SegmentedControl::sizeHint() const {
    const auto& t = ThemeManager::instance().tokens();
    const int hPad = compact_ ? 8 : 11;
    const int minSegW = compact_ ? 44 : 54;
    QFont boldFont = font();
    boldFont.setWeight(QFont::DemiBold);
    const QFontMetrics fm(boldFont);

    int maxSegW = minSegW;
    for (const Segment& seg : segments_) {
        maxSegW = std::max(maxSegW, fm.horizontalAdvance(seg.label) + hPad * 2);
    }
    const int totalW = std::max(minSegW, maxSegW * static_cast<int>(segments_.size()) + 4);
    const int height = compact_ ? std::max(24, t.controlHeight - 2) : t.controlHeight;
    return QSize(totalW, height);
}

QSize SegmentedControl::minimumSizeHint() const { return sizeHint(); }

bool SegmentedControl::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        const auto* helpEvent = static_cast<QHelpEvent*>(event);
        const int idx = segmentAt(helpEvent->pos());
        if (idx >= 0 && !segments_[idx].toolTip.isEmpty()) {
            QToolTip::showText(helpEvent->globalPos(), segments_[idx].toolTip, this,
                               segmentRect(idx));
        } else {
            QToolTip::hideText();
            event->ignore();
        }
        return true;
    }
    return QWidget::event(event);
}

void SegmentedControl::paintEvent(QPaintEvent*) {
    const auto& t = ThemeManager::instance().tokens();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF outer = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    painter.setPen(QPen(hasFocus() ? t.focusRing : t.border, hasFocus() ? 1.5 : 1.0));
    painter.setBrush(t.surfaceAlt);
    painter.drawRoundedRect(outer, t.radiusSm, t.radiusSm);

    const int n = segments_.size();
    if (n == 0) return;

    // Subtle dividers between adjacent unselected segments.
    painter.setPen(QPen(t.separator, 1.0));
    for (int i = 1; i < n; ++i) {
        if (i - 1 == currentIndex_ || i == currentIndex_) continue;
        const QRect r = segmentRect(i);
        painter.drawLine(QPointF(r.left() + 0.5, outer.top() + 4.0),
                         QPointF(r.left() + 0.5, outer.bottom() - 4.0));
    }

    for (int i = 0; i < n; ++i) {
        const Segment& seg = segments_[i];
        const QRectF r = QRectF(segmentRect(i)).adjusted(2.0, 2.0, -2.0, -2.0);
        const bool selected = (i == currentIndex_);
        const bool hovered = (i == hoveredIndex_) && seg.enabled;
        const bool pressed = (i == pressedIndex_) && seg.enabled;

        if (selected) {
            QColor fill = !seg.enabled ? t.disabledBg
                          : pressed    ? t.accentPressed
                          : hovered    ? t.accentHover
                                       : t.accent;
            painter.setPen(Qt::NoPen);
            painter.setBrush(fill);
            painter.drawRoundedRect(r, std::max(2, t.radiusSm - 1), std::max(2, t.radiusSm - 1));
        } else if (pressed || hovered) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(pressed ? t.pressedBg : t.hoverBg);
            painter.drawRoundedRect(r, std::max(2, t.radiusSm - 1), std::max(2, t.radiusSm - 1));
        }

        QFont segFont = font();
        segFont.setWeight(selected ? QFont::DemiBold : QFont::Normal);
        painter.setFont(segFont);
        const QColor textColor = !seg.enabled ? t.textDisabled
                                 : selected   ? t.accentText
                                              : t.text;
        painter.setPen(textColor);
        painter.drawText(r, Qt::AlignCenter, seg.label);
    }

    if (hasFocus() && focusedIndex_ >= 0 && focusedIndex_ < n) {
        const QRectF fr = QRectF(segmentRect(focusedIndex_)).adjusted(1.5, 1.5, -1.5, -1.5);
        QPen focusPen(t.focusRing, 1.5);
        focusPen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(focusPen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(fr, std::max(2, t.radiusSm - 1), std::max(2, t.radiusSm - 1));
    }
}

void SegmentedControl::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const int idx = segmentAt(event->pos());
        if (idx >= 0 && segments_[idx].enabled) {
            pressedIndex_ = idx;
            focusedIndex_ = idx;
            update();
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void SegmentedControl::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && pressedIndex_ >= 0) {
        const int idx = segmentAt(event->pos());
        const int pressed = pressedIndex_;
        pressedIndex_ = -1;
        update();
        if (idx == pressed && idx >= 0 && segments_[idx].enabled) {
            activateSegment(idx);
        }
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void SegmentedControl::mouseMoveEvent(QMouseEvent* event) {
    const int idx = segmentAt(event->pos());
    if (idx != hoveredIndex_) {
        hoveredIndex_ = idx;
        setCursor(idx >= 0 && segments_[idx].enabled ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void SegmentedControl::leaveEvent(QEvent* event) {
    if (hoveredIndex_ != -1) {
        hoveredIndex_ = -1;
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(event);
}

void SegmentedControl::keyPressEvent(QKeyEvent* event) {
    if (segments_.isEmpty()) {
        QWidget::keyPressEvent(event);
        return;
    }
    const int base = focusedIndex_ >= 0 ? focusedIndex_ : currentIndex_;
    switch (event->key()) {
        case Qt::Key_Left:
        case Qt::Key_Up: {
            const int target = nextEnabledIndex(base, -1);
            if (target >= 0) {
                focusedIndex_ = target;
                activateSegment(target);
            }
            event->accept();
            return;
        }
        case Qt::Key_Right:
        case Qt::Key_Down: {
            const int target = nextEnabledIndex(base, +1);
            if (target >= 0) {
                focusedIndex_ = target;
                activateSegment(target);
            }
            event->accept();
            return;
        }
        case Qt::Key_Home: {
            const int target = firstEnabledIndex();
            if (target >= 0) {
                focusedIndex_ = target;
                activateSegment(target);
            }
            event->accept();
            return;
        }
        case Qt::Key_End: {
            const int target = lastEnabledIndex();
            if (target >= 0) {
                focusedIndex_ = target;
                activateSegment(target);
            }
            event->accept();
            return;
        }
        case Qt::Key_Space:
        case Qt::Key_Return:
        case Qt::Key_Enter: {
            const int target = (focusedIndex_ >= 0 && segments_[focusedIndex_].enabled)
                                   ? focusedIndex_
                                   : firstEnabledIndex();
            if (target >= 0) {
                focusedIndex_ = target;
                activateSegment(target);
            }
            event->accept();
            return;
        }
        default:
            QWidget::keyPressEvent(event);
            return;
    }
}

void SegmentedControl::focusInEvent(QFocusEvent* event) {
    if (focusedIndex_ < 0 || focusedIndex_ >= segments_.size() || !segments_[focusedIndex_].enabled) {
        focusedIndex_ = (currentIndex_ >= 0 && segments_[currentIndex_].enabled)
                            ? currentIndex_
                            : firstEnabledIndex();
    }
    update();
    QWidget::focusInEvent(event);
}

void SegmentedControl::focusOutEvent(QFocusEvent* event) {
    pressedIndex_ = -1;
    update();
    QWidget::focusOutEvent(event);
}

void SegmentedControl::syncFromActions() {
    if (syncingAction_) return;
    int checkedIdx = -1;
    for (int i = 0; i < segments_.size(); ++i) {
        Segment& seg = segments_[i];
        if (!seg.action) continue;
        seg.label = cleanLabel(seg.action);
        seg.toolTip = seg.action->toolTip();
        seg.enabled = seg.action->isEnabled();
        if (seg.action->isChecked()) {
            checkedIdx = i;
        }
    }
    const bool changed = (checkedIdx >= 0 && checkedIdx != currentIndex_);
    if (checkedIdx >= 0) {
        currentIndex_ = checkedIdx;
        if (focusedIndex_ < 0 || !segments_[focusedIndex_].enabled) {
            focusedIndex_ = checkedIdx;
        }
    }
    updateAccessibleSummary();
    update();
    if (changed) {
        emit currentIndexChanged(currentIndex_);
    }
}

void SegmentedControl::activateSegment(int index) {
    if (index < 0 || index >= segments_.size() || !segments_[index].enabled) return;
    const bool changed = (currentIndex_ != index);
    currentIndex_ = index;
    focusedIndex_ = index;

    if (QAction* act = segments_[index].action) {
        syncingAction_ = true;
        act->trigger();
        syncingAction_ = false;
        // Re-sync in case a slot rejected the transition or updated checked state.
        syncFromActions();
    }

    updateAccessibleSummary();
    update();
    if (changed) {
        emit currentIndexChanged(currentIndex_);
    }
}

int SegmentedControl::segmentAt(const QPoint& pos) const {
    for (int i = 0; i < segments_.size(); ++i) {
        if (segmentRect(i).contains(pos)) return i;
    }
    return -1;
}

QRect SegmentedControl::segmentRect(int index) const {
    const int n = segments_.size();
    if (n <= 0 || index < 0 || index >= n) return {};
    const int innerLeft = 2;
    const int innerW = std::max(0, width() - 4);
    const int x0 = innerLeft + (innerW * index) / n;
    const int x1 = innerLeft + (innerW * (index + 1)) / n;
    return QRect(x0, 1, std::max(0, x1 - x0), std::max(0, height() - 2));
}

int SegmentedControl::nextEnabledIndex(int start, int delta) const {
    if (segments_.isEmpty() || delta == 0) return -1;
    int idx = start;
    for (int step = 0; step < segments_.size(); ++step) {
        idx += delta;
        if (idx < 0 || idx >= segments_.size()) break;
        if (segments_[idx].enabled) return idx;
    }
    return -1;
}

int SegmentedControl::firstEnabledIndex() const {
    for (int i = 0; i < segments_.size(); ++i) {
        if (segments_[i].enabled) return i;
    }
    return -1;
}

int SegmentedControl::lastEnabledIndex() const {
    for (int i = segments_.size() - 1; i >= 0; --i) {
        if (segments_[i].enabled) return i;
    }
    return -1;
}

void SegmentedControl::updateAccessibleSummary() {
    if (accessibleName().isEmpty()) {
        setAccessibleName(tr("Comparison mode"));
    }
    if (currentIndex_ >= 0 && currentIndex_ < segments_.size()) {
        setAccessibleDescription(tr("Selected: %1").arg(segments_[currentIndex_].accessibleName));
    }
}

}  // namespace librexpress::ui
