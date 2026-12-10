#pragma once

#include <QColor>
#include <QFrame>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>
#include <QTimer>

class QLabel;
class QVBoxLayout;

namespace librexpress::ui {

/** What the floating hover card shows. Plain strings: the card does no PDF logic of its own. */
struct HoverCardContent {
    QString header;       // object kind (+ image colour space / pixel size / ppi)
    QString fill;         // "CMYK 0/91/76/0" ...; empty = the object has no fill
    QString stroke;       // empty = no stroke
    QColor fillSwatch;    // invalid = no swatch
    QColor strokeSwatch;
    bool overprint = false;
    QString position;     // "x 319.1 mm  y 435.6 mm"
    QString inks;         // "C 50%  M 87%  Y 0%  K 0%    TAC 137%"

    bool operator==(const HoverCardContent& o) const {
        return header == o.header && fill == o.fill && stroke == o.stroke &&
               fillSwatch == o.fillSwatch && strokeSwatch == o.strokeSwatch &&
               overprint == o.overprint && position == o.position && inks == o.inks;
    }
    bool operator!=(const HoverCardContent& o) const { return !(*this == o); }
    bool isEmpty() const { return header.isEmpty(); }
};

/**
 * A small tooltip-style card that follows the cursor over the page view and describes the object
 * under it. It is a child of the view (so it can never leave it), is transparent for mouse
 * events (it can't steal hover, clicks or drags) and uses the tooltip colours of the current
 * Light/Dark theme.
 *
 * Behaviour: after the cursor rests on an object for showDelayMs() the card appears; while shown it
 * follows the cursor and updates in place; dismiss() hides it at once.
 */
class HoverInfoCard : public QFrame {
    Q_OBJECT
public:
    static constexpr int kDefaultShowDelayMs = 350;
    /** Gap, in pixels, between the cursor position and the card (the arrow glyph hangs below/right of it). */
    static constexpr int kCursorOffset = 18;
    static constexpr int kMaxWidth = 320;

    explicit HoverInfoCard(QWidget* parent);

    bool cardEnabled() const { return enabled_; }
    /** Disabling hides the card and stops any pending show. */
    void setCardEnabled(bool enabled);

    int showDelayMs() const { return showDelayMs_; }
    void setShowDelayMs(int ms) { showDelayMs_ = ms; }

    /** An object is under the cursor at `cursor` (parent coordinates). Shows after the delay. */
    void showFor(const HoverCardContent& content, const QPoint& cursor);
    /** Hides the card and cancels a pending show. */
    void dismiss();

    bool isPending() const { return timer_.isActive(); }
    const HoverCardContent& content() const { return shownContent_; }

    /**
     * Where a card of `size` goes for a cursor at `cursor` inside `bounds`: below-right of the
     * cursor, flipped to the other side of it near the right/bottom edges, then kept inside `bounds`.
     * Returns a null rect when it cannot be placed without covering the cursor.
     */
    static QRect placement(const QPoint& cursor, const QSize& size, const QRect& bounds,
                           int offset = kCursorOffset);

private:
    void applyContent(const HoverCardContent& content);
    void applyTheme();
    void reposition();
    void presentNow();

    void paintEvent(QPaintEvent* event) override;

    bool enabled_ = true;
    int showDelayMs_ = kDefaultShowDelayMs;
    QTimer timer_;
    QPoint cursor_;
    HoverCardContent pendingContent_;
    HoverCardContent shownContent_;
    bool haveContent_ = false;

    QVBoxLayout* layout_ = nullptr;
    QLabel* header_ = nullptr;
    QWidget* fillRow_ = nullptr;
    QWidget* strokeRow_ = nullptr;
    QWidget* fillSwatch_ = nullptr;
    QWidget* strokeSwatch_ = nullptr;
    QLabel* fillText_ = nullptr;
    QLabel* strokeText_ = nullptr;
    QLabel* overprint_ = nullptr;
    QWidget* rule_ = nullptr;
    QLabel* position_ = nullptr;
    QLabel* inks_ = nullptr;
};

}  // namespace librexpress::ui
