#include "ui/widgets/HoverInfoCard.h"

#include "ui/theme/DesignTokens.h"
#include "ui/theme/ThemeManager.h"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QVBoxLayout>

#include <algorithm>

namespace librexpress::ui {

namespace {

constexpr int kPadX = 10;
constexpr int kPadY = 8;
constexpr int kRowGap = 3;
constexpr int kSwatchSize = 12;
constexpr int kSwatchGap = 6;
constexpr int kMinWidth = 180;

/** A small rounded colour chip; paints the colour as given, with a hairline border. */
class Swatch : public QWidget {
public:
    explicit Swatch(QWidget* parent) : QWidget(parent) {
        setFixedSize(kSwatchSize, kSwatchSize);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    void setColor(const QColor& c) {
        color_ = c;
        update();
    }
    void setBorder(const QColor& c) {
        border_ = c;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(border_, 1.0));
        p.setBrush(color_.isValid() ? color_ : QColor(0x88, 0x88, 0x88));
        p.drawRoundedRect(QRectF(0.5, 0.5, kSwatchSize - 1.0, kSwatchSize - 1.0), 2.5, 2.5);
    }

private:
    QColor color_;
    QColor border_;
};

QLabel* makeLabel(QWidget* parent) {
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    return label;
}

/** A swatch + text row. */
QWidget* makeColorRow(QWidget* parent, Swatch** swatchOut, QLabel** textOut) {
    auto* row = new QWidget(parent);
    row->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(kSwatchGap);
    auto* swatch = new Swatch(row);
    auto* text = makeLabel(row);
    h->addWidget(swatch, 0, Qt::AlignTop);
    h->addWidget(text, 1);
    *swatchOut = swatch;
    *textOut = text;
    return row;
}

}  // namespace

HoverInfoCard::HoverInfoCard(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("hoverInfoCard"));
    setAttribute(Qt::WA_TransparentForMouseEvents);  // never steal hover, clicks or drags
    setFocusPolicy(Qt::NoFocus);
    setAutoFillBackground(false);
    setAccessibleName(tr("Object inspector"));
    hide();

    layout_ = new QVBoxLayout(this);
    layout_->setContentsMargins(kPadX, kPadY, kPadX, kPadY);
    layout_->setSpacing(kRowGap);

    header_ = makeLabel(this);
    header_->setObjectName(QStringLiteral("hoverCardHeader"));
    QFont bold = header_->font();
    bold.setBold(true);
    header_->setFont(bold);
    layout_->addWidget(header_);

    Swatch* fillSwatch = nullptr;
    Swatch* strokeSwatch = nullptr;
    fillRow_ = makeColorRow(this, &fillSwatch, &fillText_);
    fillRow_->setObjectName(QStringLiteral("hoverCardFill"));
    fillSwatch_ = fillSwatch;
    strokeRow_ = makeColorRow(this, &strokeSwatch, &strokeText_);
    strokeRow_->setObjectName(QStringLiteral("hoverCardStroke"));
    strokeSwatch_ = strokeSwatch;
    layout_->addWidget(fillRow_);
    layout_->addWidget(strokeRow_);

    overprint_ = makeLabel(this);
    overprint_->setObjectName(QStringLiteral("hoverCardOverprint"));
    overprint_->setText(tr("Overprint"));
    layout_->addWidget(overprint_);

    rule_ = new QWidget(this);
    rule_->setFixedHeight(1);
    rule_->setAutoFillBackground(true);
    rule_->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout_->addSpacing(2);
    layout_->addWidget(rule_);
    layout_->addSpacing(2);

    position_ = makeLabel(this);
    position_->setObjectName(QStringLiteral("hoverCardPosition"));
    inks_ = makeLabel(this);
    inks_->setObjectName(QStringLiteral("hoverCardInks"));
    layout_->addWidget(position_);
    layout_->addWidget(inks_);

    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &HoverInfoCard::presentNow);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this]() { applyTheme(); });
    applyTheme();
}

void HoverInfoCard::applyTheme() {
    const DesignTokens& t = ThemeManager::instance().tokens();
    QPalette pal = palette();
    pal.setColor(QPalette::WindowText, t.tooltipText);
    pal.setColor(QPalette::Text, t.tooltipText);
    pal.setColor(QPalette::Window, t.tooltipBorder);
    setPalette(pal);
    // Set explicitly on the children too: the application palette is swapped on a theme change and
    // must not win over the tooltip colours for any label.
    for (QLabel* label : findChildren<QLabel*>()) label->setPalette(pal);
    rule_->setPalette(pal);
    for (Swatch* s : {static_cast<Swatch*>(fillSwatch_), static_cast<Swatch*>(strokeSwatch_)}) {
        s->setBorder(t.tooltipText);
    }
    update();
}

void HoverInfoCard::setCardEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    if (!enabled_) dismiss();
}

void HoverInfoCard::dismiss() {
    timer_.stop();
    haveContent_ = false;
    if (isVisible()) hide();
}

void HoverInfoCard::showFor(const HoverCardContent& content, const QPoint& cursor) {
    if (!enabled_ || content.isEmpty()) {
        dismiss();
        return;
    }
    cursor_ = cursor;
    pendingContent_ = content;
    haveContent_ = true;
    if (isVisible()) {
        // Already up: follow the cursor, and change the text only when it actually changed.
        if (content != shownContent_) applyContent(content);
        reposition();
    } else {
        // Appears once the cursor has rested on the object for the hover delay.
        if (showDelayMs_ <= 0) presentNow();
        else timer_.start(showDelayMs_);
    }
}

void HoverInfoCard::presentNow() {
    if (!enabled_ || !haveContent_) return;
    applyContent(pendingContent_);
    reposition();
}

void HoverInfoCard::applyContent(const HoverCardContent& c) {
    shownContent_ = c;

    header_->setText(c.header);
    fillRow_->setVisible(!c.fill.isEmpty());
    fillText_->setText(tr("Fill: %1").arg(c.fill));
    static_cast<Swatch*>(fillSwatch_)->setColor(c.fillSwatch);
    strokeRow_->setVisible(!c.stroke.isEmpty());
    strokeText_->setText(tr("Stroke: %1").arg(c.stroke));
    static_cast<Swatch*>(strokeSwatch_)->setColor(c.strokeSwatch);
    overprint_->setVisible(c.overprint);
    position_->setText(c.position);
    position_->setVisible(!c.position.isEmpty());
    inks_->setText(c.inks);
    inks_->setVisible(!c.inks.isEmpty());
    rule_->setVisible(!c.position.isEmpty() || !c.inks.isEmpty());

    // Width: as wide as the longest line wants (up to kMaxWidth), so short cards stay compact.
    const QFontMetrics fm(font());
    const QFontMetrics fmBold(header_->font());
    const int swatchExtra = kSwatchSize + kSwatchGap;
    int want = fmBold.horizontalAdvance(c.header);
    if (!c.fill.isEmpty()) want = std::max(want, fm.horizontalAdvance(fillText_->text()) + swatchExtra);
    if (!c.stroke.isEmpty())
        want = std::max(want, fm.horizontalAdvance(strokeText_->text()) + swatchExtra);
    want = std::max(want, fm.horizontalAdvance(c.position));
    want = std::max(want, fm.horizontalAdvance(c.inks));
    const int width = std::clamp(want + 2 * kPadX + 2, kMinWidth, kMaxWidth);
    setFixedWidth(width);
    layout_->activate();
    setFixedHeight(layout_->totalHeightForWidth(width));

    setAccessibleDescription(QStringList{c.header, c.fill.isEmpty() ? QString() : tr("Fill: %1").arg(c.fill),
                                         c.stroke.isEmpty() ? QString() : tr("Stroke: %1").arg(c.stroke),
                                         c.overprint ? tr("Overprint") : QString(), c.position, c.inks}
                                 .join(QStringLiteral(". ")));
}

void HoverInfoCard::reposition() {
    QWidget* host = parentWidget();
    if (!host) return;
    const QRect r = placement(cursor_, size(), host->rect());
    if (r.isNull()) {
        if (isVisible()) hide();
        return;
    }
    move(r.topLeft());
    if (!isVisible()) {
        show();
    }
    raise();
}

QRect HoverInfoCard::placement(const QPoint& cursor, const QSize& size, const QRect& bounds,
                               int offset) {
    const int w = size.width();
    const int h = size.height();
    if (w <= 0 || h <= 0 || bounds.width() < w || bounds.height() < h) return QRect();

    auto clampX = [&](int x) { return std::clamp(x, bounds.left(), bounds.right() + 1 - w); };
    auto clampY = [&](int y) { return std::clamp(y, bounds.top(), bounds.bottom() + 1 - h); };

    // Default: below and to the right of the cursor; flip to the other side near an edge.
    int x = cursor.x() + offset;
    if (x + w > bounds.right() + 1) x = cursor.x() - offset - w;
    int y = cursor.y() + offset;
    if (y + h > bounds.bottom() + 1) y = cursor.y() - offset - h;

    QRect r(clampX(x), clampY(y), w, h);
    if (!r.contains(cursor)) return r;

    // Clamping pushed the card back over the cursor (a small view): use the free side, if any.
    const int above = cursor.y() - offset - h;
    const int below = cursor.y() + offset;
    if (above >= bounds.top()) return QRect(clampX(x), above, w, h);
    if (below + h <= bounds.bottom() + 1) return QRect(clampX(x), below, w, h);
    const int left = cursor.x() - offset - w;
    const int right = cursor.x() + offset;
    if (left >= bounds.left()) return QRect(left, clampY(y), w, h);
    if (right + w <= bounds.right() + 1) return QRect(right, clampY(y), w, h);
    return QRect();
}

void HoverInfoCard::paintEvent(QPaintEvent*) {
    const DesignTokens& t = ThemeManager::instance().tokens();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(t.tooltipBorder, 1.0));
    p.setBrush(t.tooltipBg);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), t.radiusMd, t.radiusMd);
}

}  // namespace librexpress::ui
