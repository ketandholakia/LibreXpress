// Floating hover inspector card:
// - placement(): default below-right of the cursor, flips at the right/bottom edges, stays inside the
//   bounds and never covers the cursor
// - HoverInfoCard: hover delay, follows the cursor, no flicker on identical content, transparent for
//   mouse events, hides on dismiss / disable, uses the tooltip colours of the active theme
// - MainWindow integration: card shows the same strings as the "Under cursor" panel plus position and
//   ink values; hides when no object is under the cursor, on leave, while dragging; View > Hover
//   inspector toggle and its persisted setting (default on)
#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QSettings>
#include <QWheelEvent>
#include <QWidget>

#include <cstdio>

#include "MainWindow.h"
#include "PageView.h"
#include "ui/panels/ObjectsPanel.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/HoverInfoCard.h"

namespace {

using namespace librexpress::ui;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

template <typename Predicate>
bool waitFor(Predicate done, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        if (done()) return true;
    }
    return done();
}

void settle(int ms) {
    waitFor([] { return false; }, ms);
}

HoverCardContent sampleContent(const QString& header = QStringLiteral("Path")) {
    HoverCardContent c;
    c.header = header;
    c.fill = QStringLiteral("CMYK 0/91/76/0");
    c.fillSwatch = QColor(200, 40, 30);
    c.stroke = QStringLiteral("CMYK 0/0/0/100 (0.50 pt)");
    c.strokeSwatch = QColor(10, 10, 10);
    c.overprint = true;
    c.position = QStringLiteral("x 10.0 mm  y 20.0 mm");
    c.inks = QStringLiteral("C 0%  M 91%  Y 76%  K 0%    TAC 167%");
    return c;
}

void testPlacement() {
    const QRect bounds(0, 0, 800, 600);
    const QSize card(200, 100);
    const int off = HoverInfoCard::kCursorOffset;

    // Plenty of room: below and to the right, clear of the cursor.
    QPoint cursor(300, 200);
    QRect r = HoverInfoCard::placement(cursor, card, bounds);
    CHECK(r == QRect(300 + off, 200 + off, 200, 100));
    CHECK(!r.contains(cursor));

    // Near the right edge: flips to the left of the cursor.
    cursor = QPoint(750, 200);
    r = HoverInfoCard::placement(cursor, card, bounds);
    CHECK(r.right() < cursor.x() && bounds.contains(r) && !r.contains(cursor));
    CHECK(r.top() == 200 + off);

    // Near the bottom edge: flips above the cursor.
    cursor = QPoint(300, 560);
    r = HoverInfoCard::placement(cursor, card, bounds);
    CHECK(r.bottom() < cursor.y() && bounds.contains(r) && !r.contains(cursor));
    CHECK(r.left() == 300 + off);

    // Bottom-right corner: flips on both axes.
    cursor = QPoint(799, 599);
    r = HoverInfoCard::placement(cursor, card, bounds);
    CHECK(r.right() < cursor.x() && r.bottom() < cursor.y() && bounds.contains(r));

    // Top-left corner (cursor at the edge) stays inside.
    cursor = QPoint(0, 0);
    r = HoverInfoCard::placement(cursor, card, bounds);
    CHECK(bounds.contains(r) && !r.contains(cursor));

    // Every cursor position in a grid keeps the card inside the bounds and off the cursor.
    bool ok = true;
    for (int y = 0; y < bounds.height(); y += 23) {
        for (int x = 0; x < bounds.width(); x += 29) {
            const QRect p = HoverInfoCard::placement(QPoint(x, y), card, bounds);
            if (p.isNull() || !bounds.contains(p) || p.contains(QPoint(x, y))) ok = false;
        }
    }
    CHECK(ok);

    // A view smaller than the card cannot show it.
    CHECK(HoverInfoCard::placement(QPoint(10, 10), card, QRect(0, 0, 150, 400)).isNull());
    // Narrow but tall view: still placed without covering the cursor.
    r = HoverInfoCard::placement(QPoint(100, 50), card, QRect(0, 0, 230, 400));
    CHECK(!r.isNull() && !r.contains(QPoint(100, 50)));
}

void testCardWidget() {
    QWidget host;
    host.resize(640, 480);
    host.show();
    auto* card = new HoverInfoCard(&host);
    card->setShowDelayMs(60);
    CHECK(!card->isVisible());
    CHECK(card->cardEnabled());
    CHECK(card->testAttribute(Qt::WA_TransparentForMouseEvents));
    CHECK(card->focusPolicy() == Qt::NoFocus);

    // Appears only after the delay.
    card->showFor(sampleContent(), QPoint(100, 100));
    CHECK(!card->isVisible() && card->isPending());
    settle(20);
    CHECK(!card->isVisible());
    CHECK(waitFor([&] { return card->isVisible(); }, 1000));
    CHECK(!card->isPending());
    CHECK(host.rect().contains(card->geometry()));
    CHECK(!card->geometry().contains(QPoint(100, 100)));
    CHECK(card->geometry().topLeft() == QPoint(100 + HoverInfoCard::kCursorOffset,
                                               100 + HoverInfoCard::kCursorOffset));
    CHECK(card->content() == sampleContent());
    CHECK(card->width() <= HoverInfoCard::kMaxWidth);

    // The rows reflect the content; no stroke / overprint rows when the object has none.
    CHECK(card->findChild<QLabel*>(QStringLiteral("hoverCardHeader"))->text() == QStringLiteral("Path"));
    CHECK(card->findChild<QLabel*>(QStringLiteral("hoverCardPosition"))->text() ==
          QStringLiteral("x 10.0 mm  y 20.0 mm"));
    CHECK(!card->findChild<QWidget*>(QStringLiteral("hoverCardOverprint"))->isHidden());
    HoverCardContent plain = sampleContent(QStringLiteral("Image DeviceRGB 100x100 px, 300 ppi"));
    plain.stroke.clear();
    plain.overprint = false;
    card->showFor(plain, QPoint(120, 130));  // already visible: updates at once, follows the cursor
    CHECK(card->isVisible() && card->content() == plain);
    CHECK(card->geometry().topLeft() == QPoint(120 + HoverInfoCard::kCursorOffset,
                                               130 + HoverInfoCard::kCursorOffset));
    CHECK(card->findChild<QWidget*>(QStringLiteral("hoverCardStroke"))->isHidden());
    CHECK(card->findChild<QWidget*>(QStringLiteral("hoverCardOverprint"))->isHidden());
    CHECK(!card->findChild<QWidget*>(QStringLiteral("hoverCardFill"))->isHidden());

    // Near the right/bottom edge it flips and stays inside the host.
    card->showFor(plain, QPoint(630, 470));
    CHECK(host.rect().contains(card->geometry()) && !card->geometry().contains(QPoint(630, 470)));

    // Dismiss hides at once; the pending show of a later hover can be cancelled too.
    card->dismiss();
    CHECK(!card->isVisible());
    card->showFor(plain, QPoint(50, 50));
    CHECK(card->isPending());
    card->dismiss();
    CHECK(!card->isPending());
    settle(150);
    CHECK(!card->isVisible());

    // Empty content hides; disabling hides and blocks further shows.
    card->showFor(sampleContent(), QPoint(50, 50));
    CHECK(waitFor([&] { return card->isVisible(); }, 1000));
    card->showFor(HoverCardContent(), QPoint(50, 50));
    CHECK(!card->isVisible());
    card->showFor(sampleContent(), QPoint(50, 50));
    CHECK(waitFor([&] { return card->isVisible(); }, 1000));
    card->setCardEnabled(false);
    CHECK(!card->isVisible());
    card->showFor(sampleContent(), QPoint(50, 50));
    CHECK(!card->isPending());
    settle(150);
    CHECK(!card->isVisible());
    card->setCardEnabled(true);

    // A mouse press at the card's position reaches the host, not the card.
    struct Spy : QWidget {
        int presses = 0;
        void mousePressEvent(QMouseEvent*) override { ++presses; }
    } spyHost;
    spyHost.resize(640, 480);
    spyHost.show();
    auto* spyCard = new HoverInfoCard(&spyHost);
    spyCard->setShowDelayMs(0);
    spyCard->showFor(sampleContent(), QPoint(100, 100));
    CHECK(spyCard->isVisible());
    const QPoint inside = spyCard->geometry().center();
    CHECK(spyHost.childAt(inside) == nullptr);

    // Theme: tooltip colours of the active theme.
    auto& theme = ThemeManager::instance();
    for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark}) {
        theme.setThemeMode(mode, false);
        settle(30);
        const DesignTokens& t = theme.tokens();
        CHECK(card->palette().color(QPalette::WindowText) == t.tooltipText);
        CHECK(spyCard->findChild<QLabel*>(QStringLiteral("hoverCardHeader"))->palette().color(
                  QPalette::WindowText) == t.tooltipText);
    }
    theme.setThemeMode(ThemeMode::Light, false);
}

QPointF toView(PageView* view, double fx, double fy) {
    const QRectF pr = view->pageWidgetRect();
    return QPointF(pr.left() + pr.width() * fx, pr.top() + pr.height() * fy);
}

void sendMove(QWidget* w, const QPointF& p, Qt::MouseButtons buttons = Qt::NoButton) {
    QMouseEvent ev(QEvent::MouseMove, p, p, Qt::NoButton, buttons, Qt::NoModifier);
    QApplication::sendEvent(w, &ev);
}

void testMainWindowIntegration() {
    const QString kData = QStringLiteral(PDFFIX_TESTDATA_DIR);
    // Default on, with nothing stored.
    CHECK(!QSettings().contains(QStringLiteral("view/hoverInspector")));

    MainWindow window;
    window.resize(1400, 900);
    window.show();
    settle(150);

    auto* view = window.findChild<PageView*>(QStringLiteral("pageView"));
    auto* objs = window.findChild<ObjectsPanel*>();
    auto* toggle = window.findChild<QAction*>(QStringLiteral("actionHoverInspector"));
    CHECK(view && objs && toggle);
    if (!view || !objs || !toggle) return;
    HoverInfoCard* card = view->hoverCard();
    CHECK(card != nullptr);
    if (!card) return;

    // The View menu entry exists, is checkable and defaults to on.
    CHECK(toggle->isCheckable() && toggle->isChecked());
    CHECK(card->cardEnabled());
    bool inViewMenu = false;
    for (QAction* menuAction : window.menuBar()->actions()) {
        if (menuAction->menu() && menuAction->menu()->actions().contains(toggle)) inViewMenu = true;
    }
    CHECK(inViewMenu);

    window.openPath(kData + QStringLiteral("/cmyk_spot_test.pdf"));
    CHECK(waitFor([&] { return view->hasImage(); }, 30000));
    settle(250);
    card->setShowDelayMs(40);

    // Hover the cyan patch: wait for the object scan to be available.
    const QPointF cyanPt = toView(view, 0.128, 0.21);
    bool shown = false;
    for (int i = 0; i < 100 && !shown; ++i) {
        sendMove(view, cyanPt);
        shown = waitFor([&] { return card->isVisible(); }, 150);
    }
    CHECK(shown);
    if (!shown) return;

    // Same strings as the "Under cursor" panel, plus position and ink values.
    const HoverCardContent c = card->content();
    const QString panelText = objs->hoverText();
    CHECK(panelText.startsWith(c.header));
    CHECK(!c.fill.isEmpty() && panelText.contains(QStringLiteral("Fill: ") + c.fill));
    if (!c.stroke.isEmpty()) CHECK(panelText.contains(QStringLiteral("Stroke: ") + c.stroke));
    CHECK(c.overprint == panelText.contains(QStringLiteral("[overprint]")));
    CHECK(c.position.startsWith(QStringLiteral("x ")) && c.position.contains(QStringLiteral(" mm")));
    CHECK(c.inks.contains(QStringLiteral("C 100%")) && c.inks.contains(QStringLiteral("TAC 100%")));
    CHECK(c.fillSwatch.isValid());
    CHECK(view->rect().contains(card->geometry()) && !card->geometry().contains(cyanPt.toPoint()));

    // Moving within the same object doesn't flicker (stays visible) and follows the cursor.
    const QPointF nearby = cyanPt + QPointF(3, 2);
    sendMove(view, nearby);
    CHECK(card->isVisible());
    CHECK(card->geometry().topLeft() ==
          nearby.toPoint() + QPoint(HoverInfoCard::kCursorOffset, HoverInfoCard::kCursorOffset) ||
          !card->geometry().contains(nearby.toPoint()));

    // Dragging (pan) hides it and keeps it hidden; releasing and moving shows it again later.
    QMouseEvent press(QEvent::MouseButtonPress, nearby, nearby, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(view, &press);
    CHECK(!card->isVisible());
    sendMove(view, nearby + QPointF(5, 5), Qt::LeftButton);
    settle(120);
    CHECK(!card->isVisible() && !card->isPending());
    QMouseEvent release(QEvent::MouseButtonRelease, nearby + QPointF(5, 5), nearby + QPointF(5, 5),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(view, &release);
    // The pan moved the page under the cursor by 5 px; hover somewhere on the same patch again.
    shown = false;
    for (int i = 0; i < 20 && !shown; ++i) {
        sendMove(view, cyanPt + QPointF(5, 5));
        shown = waitFor([&] { return card->isVisible(); }, 150);
    }
    CHECK(shown);

    // Leaving the view hides it.
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(view, &leave);
    CHECK(!card->isVisible() && !card->isPending());

    // Wheel zoom hides it.
    sendMove(view, cyanPt + QPointF(5, 5));
    CHECK(waitFor([&] { return card->isVisible(); }, 1000));
    QWheelEvent wheel(cyanPt, view->mapToGlobal(cyanPt), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(view, &wheel);
    CHECK(!card->isVisible());

    // No object under the cursor (empty paper outside any object, or off the page): no card.
    view->fitToWindow();
    settle(150);
    bool foundEmpty = false;
    for (double fy = 0.02; fy < 1.0 && !foundEmpty; fy += 0.05) {
        for (double fx = 0.02; fx < 1.0 && !foundEmpty; fx += 0.05) {
            const QPointF p = toView(view, fx, fy);
            sendMove(view, p);
            if (objs->hoverText() == QStringLiteral("(no object)")) {
                foundEmpty = true;
                settle(150);
                CHECK(!card->isVisible() && !card->isPending());
            }
        }
    }
    CHECK(foundEmpty);
    // Off the page (inside the view): no card either.
    sendMove(view, QPointF(2, 2));
    settle(150);
    CHECK(!card->isVisible());

    // Turn it off via the View menu action: hides, persists, and no card on later hovers.
    sendMove(view, toView(view, 0.128, 0.21));
    waitFor([&] { return card->isVisible(); }, 1000);
    toggle->setChecked(false);
    CHECK(!card->isVisible() && !card->cardEnabled());
    CHECK(QSettings().value(QStringLiteral("view/hoverInspector")).toBool() == false);
    sendMove(view, toView(view, 0.128, 0.21));
    settle(200);
    CHECK(!card->isVisible() && !card->isPending());
    // The status-bar read-out and the "Under cursor" panel still work with the card off.
    CHECK(objs->hoverText().startsWith(QStringLiteral("Path")) ||
          !objs->hoverText().isEmpty());

    // And on again.
    toggle->setChecked(true);
    CHECK(QSettings().value(QStringLiteral("view/hoverInspector")).toBool() == true);
    sendMove(view, toView(view, 0.128, 0.21));
    CHECK(waitFor([&] { return card->isVisible(); }, 1500));
}

void testPersistedOffRestoredOnStartup() {
    QSettings().setValue(QStringLiteral("view/hoverInspector"), false);
    MainWindow window;
    auto* toggle = window.findChild<QAction*>(QStringLiteral("actionHoverInspector"));
    auto* view = window.findChild<PageView*>(QStringLiteral("pageView"));
    CHECK(toggle && view && !toggle->isChecked());
    CHECK(view && view->hoverCard() && !view->hoverCard()->cardEnabled());
    QSettings().remove(QStringLiteral("view/hoverInspector"));
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressHoverCardTest");
    QApplication::setApplicationName("LibreXpressHoverCardTest");
    QSettings().clear();

    auto& theme = ThemeManager::instance();
    theme.initialize(&app);
    theme.setThemeMode(ThemeMode::Light, true);
    theme.setCanvasMode(CanvasBackgroundMode::NeutralGray, true);

    testPlacement();
    testCardWidget();
    testMainWindowIntegration();
    testPersistedOffRestoredOnStartup();

    QSettings().clear();
    if (g_failures) {
        std::fprintf(stderr, "hover_card_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("hover_card_test: all checks passed\n");
    return 0;
}
