#include "ui/widgets/InkRowDelegate.h"

#include "ui/icons/IconProvider.h"
#include "ui/theme/ThemeManager.h"

#include <QHelpEvent>
#include <QModelIndex>
#include <QPainter>
#include <QPen>
#include <QStyleOptionViewItem>
#include <QToolTip>
#include <QTreeView>

#include <algorithm>

namespace librexpress::ui {

namespace {

InkRow rowFromIndex(const QModelIndex& index) {
    const QVariant v = index.data(InkRowDelegate::kRowDataRole);
    return v.canConvert<InkRow>() ? v.value<InkRow>() : InkRow{};
}

int rowHeight(const QStyleOptionViewItem& option) {
    const auto& t = ThemeManager::instance().tokens();
    return std::max(option.fontMetrics.height() + 10, t.rowHeight + 4);
}

// Control metrics inside one row. The delegate paints the full row content in
// the first (stretched) column; eye, Solo, coverage bar and percentage text are
// laid out right-to-left so nothing overlaps at any supported panel width.
constexpr int kControlSide = 18;
constexpr int kControlGap = 4;
constexpr int kCoverageTextPad = 8;

int coverageReserveWidth(const QStyleOptionViewItem& option) {
    const QFontMetrics fm(option.font);
    return fm.horizontalAdvance(QStringLiteral("88.8%")) + kCoverageTextPad;
}

QRect soloRect(const QStyleOptionViewItem& option) {
    const int h = rowHeight(option);
    const QRect full = option.rect;
    const int left = full.right() - kControlSide - kControlGap - coverageReserveWidth(option);
    return QRect(left, full.top() + (h - kControlSide) / 2, kControlSide, kControlSide);
}

QRect eyeRect(const QStyleOptionViewItem& option) {
    const int h = rowHeight(option);
    const QRect solo = soloRect(option);
    return QRect(solo.left() - kControlSide - kControlGap,
                 option.rect.top() + (h - kControlSide) / 2, kControlSide, kControlSide);
}

}  // namespace

InkRowDelegate::InkRowDelegate(QObject* parent) : QStyledItemDelegate(parent) {}

void InkRowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                           const QModelIndex& index) const {
    const auto& t = ThemeManager::instance().tokens();
    const InkRow row = rowFromIndex(index);
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
    const bool enabled = option.state.testFlag(QStyle::State_Enabled);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // Row background: theme selection / hover.
    if (selected) {
        painter->fillRect(option.rect, t.selectionBg);
    } else if (hovered) {
        painter->fillRect(option.rect, t.hoverBg);
    }

    const int h = rowHeight(option);
    const QFontMetrics fm(option.font);
    const int textY = option.rect.top() + (h + fm.ascent() - fm.descent()) / 2;

    // --- Geometry (computed up front so nothing overlaps) -------------------
    constexpr int kSwatchSide = 14;
    const QRect swatchRect(option.rect.left() + 6, option.rect.top() + (h - kSwatchSide) / 2,
                           kSwatchSide, kSwatchSide);
    const QRect solo = soloRect(option);
    const QRect eye = eyeRect(option);
    const QString pctText = QStringLiteral("%1%").arg(row.coveragePercent);
    const int pctW = fm.horizontalAdvance(pctText) + kCoverageTextPad;
    const QRect pctRect(option.rect.right() - pctW, textY - fm.ascent(), pctW - kCoverageTextPad,
                        fm.height());
    const int barRight = eye.left() - kControlGap - 2;
    const int barLeftMin = swatchRect.right() + 44;
    const int barW = std::clamp(barRight - barLeftMin, 0, 48);

    // --- Percentage text (rightmost, exact engine value) --------------------
    painter->setFont(option.font);
    painter->setPen(enabled ? (selected ? t.selectionText : t.text) : t.textDisabled);
    painter->drawText(QPoint(pctRect.left(), textY), pctText);

    // --- Compact coverage bar (between the name area and the eye) -----------
    if (barW >= 12) {
        const int barH = 5;
        const QRectF track(barRight - barW, option.rect.top() + (h - barH) / 2 + 3, barW, barH);
        painter->setPen(Qt::NoPen);
        painter->setBrush(t.scrollbarTrack);
        painter->drawRoundedRect(track, 2.5, 2.5);
        bool ok = false;
        const double pct = row.coveragePercent.toDouble(&ok);
        const double clamped = ok ? std::clamp(pct, 0.0, 100.0) : 0.0;
        if (clamped > 0.0) {
            QRectF fill = track;
            fill.setWidth(track.width() * clamped / 100.0);
            painter->setBrush(t.accent);
            painter->drawRoundedRect(fill, 2.5, 2.5);
        }
    }

    // --- Solo button (distinct accent square with "S") ----------------------
    {
        QColor soloBg = t.surface;
        QColor soloBorder = t.border;
        QColor soloText = t.textMuted;
        if (row.solo && enabled) {
            soloBg = t.accent;
            soloBorder = t.accent;
            soloText = t.accentText;
        } else if (enabled && hovered) {
            soloBorder = t.accent;
        }
        if (!enabled) {
            soloBg = t.disabledBg;
            soloBorder = t.disabledBorder;
            soloText = t.textDisabled;
        }
        painter->setPen(QPen(soloBorder, 1.0));
        painter->setBrush(soloBg);
        painter->drawRoundedRect(QRectF(solo).adjusted(0.5, 0.5, -0.5, -0.5), 3.0, 3.0);
        QFont soloFont = option.font;
        soloFont.setPointSizeF(std::max(7.0, soloFont.pointSizeF() - 1.5));
        soloFont.setWeight(QFont::DemiBold);
        painter->setFont(soloFont);
        painter->setPen(soloText);
        painter->drawText(solo, Qt::AlignCenter, QStringLiteral("S"));
    }

    // --- Eye / eye-off visibility button ------------------------------------
    {
        const QString iconId = row.visible ? QStringLiteral("eye") : QStringLiteral("eye-off");
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        const QPixmap pm = IconProvider::instance().pixmap(
            iconId, eye.width(), dpr,
            (!enabled || !row.visible) ? IconState::Disabled : IconState::Normal);
        painter->drawPixmap(eye.topLeft(), pm);
    }

    // --- Swatch (profile-derived color; never recolored by the theme) -------
    if (!row.swatch.isNull()) {
        painter->drawPixmap(swatchRect, row.swatch);
    } else {
        painter->fillRect(swatchRect, t.disabledBg);
    }
    painter->setPen(QPen(t.border, 1.0));
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(swatchRect.adjusted(0, 0, -1, -1));

    // --- Name + optional "Spot" badge (fills the remaining space) -----------
    QColor nameColor = !enabled ? t.textDisabled : (selected ? t.selectionText : t.text);
    if (row.solo && enabled) nameColor = t.accent;
    if (!row.visible && enabled) nameColor = t.textMuted;

    QFont nameFont = option.font;
    nameFont.setWeight(row.solo ? QFont::DemiBold : QFont::Normal);
    painter->setFont(nameFont);
    painter->setPen(nameColor);

    const int x = swatchRect.right() + 6;
    const int nameRight = barW >= 12 ? barRight - barW - kControlGap : eye.left() - kControlGap - 2;
    int nameWidth = std::max(10, nameRight - x);
    if (row.isSpot) {
        const QFont badgeFont = [&] {
            QFont f = option.font;
            f.setPointSizeF(std::max(7.0, f.pointSizeF() - 1.5));
            f.setWeight(QFont::DemiBold);
            return f;
        }();
        const QFontMetrics badgeFm(badgeFont);
        const int badgeW = badgeFm.horizontalAdvance(QStringLiteral("Spot")) + 10;
        if (nameWidth > badgeW + 24) {
            // Reserve badge space at the right of the name area.
            nameWidth -= badgeW + 4;
            const QString elidedName = fm.elidedText(row.name, Qt::ElideRight, nameWidth);
            painter->drawText(QPoint(x, textY), elidedName);
            const QRect badgeRect(x + nameWidth + 4, option.rect.top() + (h - badgeFm.height()) / 2,
                                  badgeW, badgeFm.height());
            painter->setFont(badgeFont);
            painter->setPen(QPen(t.accent, 1.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(badgeRect, t.radiusSm, t.radiusSm);
            painter->setPen(t.accent);
            painter->drawText(badgeRect, Qt::AlignCenter, QStringLiteral("Spot"));
        } else {
            const QString elidedName = fm.elidedText(row.name, Qt::ElideRight, nameWidth);
            painter->drawText(QPoint(x, textY), elidedName);
        }
    } else {
        const QString elidedName = fm.elidedText(row.name, Qt::ElideRight, nameWidth);
        painter->drawText(QPoint(x, textY), elidedName);
    }

    // Focus ring across the whole row for keyboard navigation.
    if (option.state.testFlag(QStyle::State_HasFocus)) {
        QPen focusPen(t.focusRing, 1.5);
        focusPen.setJoinStyle(Qt::RoundJoin);
        painter->setPen(focusPen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(QRectF(option.rect).adjusted(1.0, 1.0, -1.0, -1.0),
                                 t.radiusSm, t.radiusSm);
    }

    painter->restore();
}

QSize InkRowDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const {
    return QSize(option.rect.width(), rowHeight(option));
}

QRect InkRowDelegate::eyeButtonRect(const QStyleOptionViewItem& option, const QModelIndex& index) {
    Q_UNUSED(index);
    return eyeRect(option);
}

QRect InkRowDelegate::soloButtonRect(const QStyleOptionViewItem& option, const QModelIndex& index) {
    Q_UNUSED(index);
    return soloRect(option);
}

}  // namespace librexpress::ui
