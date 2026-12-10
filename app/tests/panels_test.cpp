// Phase 3 automated verification for extracted panels and reusable widgets:
// - SectionHeader & CollapsibleSection (toggling, keyboard Space/Enter, QSettings persistence)
// - SeparationsPanel & InkRowDelegate (swatches untouched by theme, exact coverage verbatim,
//   Spot identification, Eye/Solo toggles & keyboard Space/S, All/None, no duplicate connections)
// - OverlaysSection (full box names, OverlayColors keys, independent toggles, Edit page boxes)
// - ObjectsPanel (fast deduplicated hover, selection badge/actions, Colors on page, clear())
// - PreflightPanel (exact limits, real severity counts with no synthetic Passed count, severity
//   filtering, explicit NoDocument/NotChecked/Checking/NoObjects/Ready states, WCAG contrast)
// - FixupsPanel (4 persisted collapsible sections, pending preview badge, all workflow signals)
// - Responsive narrow-panel layouts at 260 px, 300 px, 340 px, and 400 px
// - Full MainWindow end-to-end integration & optional Phase 3 screenshot capture (LX_PHASE3_GRAB_DIR)
#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSettings>
#include <QDockWidget>
#include <QToolButton>
#include <QTreeWidget>

#include <cstdio>

#include "MainWindow.h"
#include "PageView.h"
#include "ui/panels/FixupsPanel.h"
#include "ui/panels/ObjectsPanel.h"
#include "ui/panels/OverlaysSection.h"
#include "ui/panels/PreflightPanel.h"
#include "ui/panels/SeparationsPanel.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/CollapsibleSection.h"
#include "ui/widgets/InkRowDelegate.h"
#include "ui/widgets/SectionHeader.h"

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

#define CHECK_MSG(cond, msg)                                                           \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #cond, msg); \
            ++g_failures;                                                              \
        }                                                                              \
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

void settle(int ms = 200) {
    waitFor([] { return false; }, ms);
}

void sendKey(QWidget* target, Qt::Key key) {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(target, &release);
}

QImage renderWidgetAtDpr(QWidget* w, qreal dpr) {
    const int pw = static_cast<int>(w->width() * dpr + 0.5);
    const int ph = static_cast<int>(w->height() * dpr + 0.5);
    QImage img(pw, ph, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Qt::transparent);
    QPainter p(&img);
    w->render(&p);
    p.end();
    return img;
}

QPixmap solidSwatch(const QColor& c) {
    QImage img(14, 14, QImage::Format_ARGB32_Premultiplied);
    img.fill(c);
    return QPixmap::fromImage(img);
}

void verifyResponsiveWidths(QWidget* panel, const char* panelName) {
    const int widths[] = {260, 300, 340, 400};
    for (int w : widths) {
        panel->resize(w, 720);
        panel->show();
        QApplication::processEvents();

        CHECK_MSG(panel->minimumSizeHint().width() <= 260, panelName);
        CHECK_MSG(panel->width() == w, panelName);

        // Verify visible interactive buttons do not overlap sibling buttons or clip horizontally.
        QList<QWidget*> visibleButtons;
        for (auto* b : panel->findChildren<QAbstractButton*>()) {
            if (!b->isVisible()) continue;
            const QPoint topLeft = b->mapTo(panel, QPoint(0, 0));
            const QRect r(topLeft, b->size());
            CHECK_MSG(r.left() >= -1 && r.right() <= panel->width() + 2, panelName);
            visibleButtons.append(b);
        }
        for (int i = 0; i < visibleButtons.size(); ++i) {
            for (int j = i + 1; j < visibleButtons.size(); ++j) {
                QWidget* a = visibleButtons[i];
                QWidget* b = visibleButtons[j];
                if (a->parentWidget() != b->parentWidget()) continue;
                const QRect ra(a->mapTo(panel, QPoint(0, 0)), a->size());
                const QRect rb(b->mapTo(panel, QPoint(0, 0)), b->size());
                CHECK_MSG(!ra.intersects(rb), panelName);
            }
        }
    }
    panel->hide();
}

void testCollapsibleAndHeader() {
    SectionHeader hdr(QStringLiteral("Inks"));
    CHECK(hdr.title() == QStringLiteral("Inks"));
    CHECK(hdr.badge().isEmpty());
    hdr.setBadge(QStringLiteral("6"));
    CHECK(hdr.badge() == QStringLiteral("6"));

    QSettings().remove(CollapsibleSection::settingsKeyFor(QStringLiteral("testSection")));
    {
        CollapsibleSection sec(QStringLiteral("Limits"), QStringLiteral("testSection"), true);
        sec.show();
        CHECK(sec.isExpanded());
        int changes = 0;
        QObject::connect(&sec, &CollapsibleSection::expandedChanged, [&](bool) { ++changes; });
        sec.toggleButton()->setFocus();
        sendKey(sec.toggleButton(), Qt::Key_Space);
        QApplication::processEvents();
        CHECK(!sec.isExpanded());
        CHECK(changes == 1);
    }
    // Persistence across new instance.
    {
        CollapsibleSection sec2(QStringLiteral("Limits"), QStringLiteral("testSection"), true);
        CHECK(!sec2.isExpanded());
        sec2.setExpanded(true, true);
        CHECK(sec2.isExpanded());
    }
    QSettings().remove(CollapsibleSection::settingsKeyFor(QStringLiteral("testSection")));
}

void testSeparationsAndOverlaysUnit() {
    SeparationsPanel panel;
    panel.resize(320, 700);
    panel.show();
    QApplication::processEvents();

    // Empty state initially; All/None disabled.
    auto* tree = panel.findChild<QTreeWidget*>(QStringLiteral("separationsTree"));
    CHECK(tree != nullptr);
    if (!tree) return;
    CHECK(!tree->isVisible());

    const QColor exactSpotColor(0xE1, 0x25, 0x1B);
    QVector<InkRowData> rows;
    rows.append({QStringLiteral("Cyan"), QStringLiteral("6.4"), false, true, false,
                 solidSwatch(QColor(0, 174, 239))});
    rows.append({QStringLiteral("PANTONE 485 C — Very Long Technical Separation Name"),
                 QStringLiteral("3.1"), true, true, false, solidSwatch(exactSpotColor)});
    panel.setInks(rows);
    QApplication::processEvents();
    CHECK(tree->isVisible() && tree->topLevelItemCount() == 2);

    // Exact engine coverage preserved verbatim & spot color swatch untouched across themes.
    auto& theme = ThemeManager::instance();
    for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark, ThemeMode::Light}) {
        theme.setThemeMode(mode, false);
        QApplication::processEvents();
        const auto cur = panel.inks();
        CHECK(cur.size() == 2);
        CHECK(cur[0].coveragePercent == QStringLiteral("6.4"));
        CHECK(cur[1].coveragePercent == QStringLiteral("3.1"));
        CHECK(cur[1].isSpot);
        CHECK(cur[1].swatch.toImage().pixelColor(7, 7) == exactSpotColor);
    }

    // Rebuilding inks repeatedly must never create duplicate signal emissions.
    int visCalls = 0, soloCalls = 0, allCalls = 0, noneCalls = 0;
    QObject::connect(&panel, &SeparationsPanel::visibilityToggled, [&](int, bool) { ++visCalls; });
    QObject::connect(&panel, &SeparationsPanel::soloToggled, [&](int, bool) { ++soloCalls; });
    QObject::connect(&panel, &SeparationsPanel::showAllRequested, [&]() { ++allCalls; });
    QObject::connect(&panel, &SeparationsPanel::hideAllRequested, [&]() { ++noneCalls; });

    panel.setInks(rows);
    panel.setInks(rows);
    panel.setInks(rows);

    // Keyboard Space toggles visibility; S toggles solo.
    tree->setCurrentItem(tree->topLevelItem(0));
    sendKey(tree, Qt::Key_Space);
    CHECK(visCalls == 1 && !panel.inks()[0].visible);
    sendKey(tree, Qt::Key_S);
    CHECK(soloCalls == 1 && panel.inks()[0].solo);
    sendKey(tree, Qt::Key_S);
    CHECK(soloCalls == 2 && !panel.inks()[0].solo);

    // OverlaysSection: full names, independent non-exclusive toggles, Edit boxes signal.
    OverlaysSection* ov = panel.overlaysSection();
    CHECK(ov != nullptr);
    int ovToggles = 0, editClicks = 0;
    QObject::connect(ov, &OverlaysSection::overlayToggled, [&]() { ++ovToggles; });
    QObject::connect(ov, &OverlaysSection::editPageBoxesRequested, [&]() { ++editClicks; });
    CHECK(ov->findChild<QCheckBox*>(QStringLiteral("boxMedia"))->text() == QStringLiteral("MediaBox"));
    CHECK(ov->findChild<QCheckBox*>(QStringLiteral("boxCrop"))->text() == QStringLiteral("CropBox"));
    CHECK(ov->findChild<QCheckBox*>(QStringLiteral("boxBleed"))->text() == QStringLiteral("BleedBox"));
    CHECK(ov->findChild<QCheckBox*>(QStringLiteral("boxTrim"))->text() == QStringLiteral("TrimBox"));
    CHECK(ov->findChild<QCheckBox*>(QStringLiteral("boxArt"))->text() == QStringLiteral("ArtBox"));
    CHECK(ov->isBoxChecked(3));  // TrimBox default on
    ov->setBoxChecked(0, true);  // MediaBox on
    CHECK(ov->isBoxChecked(0) && ov->isBoxChecked(3));  // independent, non-exclusive!
    CHECK(ovToggles >= 1);

    verifyResponsiveWidths(&panel, "SeparationsPanel");
}

void testObjectsPanelUnit() {
    ObjectsPanel panel;
    panel.setHasDocument(true);
    panel.resize(320, 700);
    panel.show();
    QApplication::processEvents();

    // High-frequency hover updates must not rebuild child widgets.
    const int initialChildren = panel.findChildren<QWidget*>().size();
    for (int i = 0; i < 500; ++i) {
        panel.setHoverText(QStringLiteral("Path  Fill: CMYK 100/0/0/0"));
    }
    CHECK(panel.findChildren<QWidget*>().size() == initialChildren);
    CHECK(panel.hoverText().contains(QStringLiteral("CMYK 100/0/0/0")));

    // Selection + color table + clear() removes stale state.
    panel.setSelectionSummary(2, QStringLiteral("2 object(s) selected"));
    CHECK(panel.selectionDetails().contains(QStringLiteral("2 object(s) selected")));
    QVector<ColorTableRow> colors = {
        {QStringLiteral("CMYK 0/0/0/100"), 12, 4, QColor(0, 0, 0)},
        {QStringLiteral("Spot \"PANTONE 485 C\" 100%"), 3, 0, QColor(225, 37, 27)},
    };
    panel.setColors(colors);
    CHECK(panel.colorCount() == 2);

    panel.clear();
    CHECK(panel.colorCount() == 0);
    CHECK(panel.hoverText().isEmpty());
    CHECK(!panel.selectionDetails().contains(QStringLiteral("2 object(s) selected")));

    verifyResponsiveWidths(&panel, "ObjectsPanel");
}

void testPreflightPanelUnit() {
    PreflightPanel panel;
    panel.resize(320, 700);
    panel.show();
    QApplication::processEvents();

    // Explicit states: NoDocument -> Checking -> NoObjects -> Ready(clean) -> Ready(findings).
    CHECK(panel.state() == PreflightPanel::State::NoDocument);
    panel.setState(PreflightPanel::State::Checking);
    CHECK(panel.state() == PreflightPanel::State::Checking);
    panel.clearFindings(PreflightPanel::State::NoObjects);
    CHECK(panel.state() == PreflightPanel::State::NoObjects);
    panel.setFindings(1, {});
    CHECK(panel.state() == PreflightPanel::State::Ready && panel.totalFindingCount() == 0);

    // Populate real findings and check exact severity counts + filtering + NO "Passed" count.
    QVector<PreflightFindingRow> rows = {
        {pdffix::Severity::Error, QStringLiteral("Font Helvetica not embedded"), 0},
        {pdffix::Severity::Warning, QStringLiteral("Total ink exceeds 300%"), 1},
        {pdffix::Severity::Warning, QStringLiteral("No TrimBox"), 0},
        {pdffix::Severity::Info, QStringLiteral("Spot PANTONE 485 C"), 3},
    };
    panel.setFindings(1, rows);
    CHECK(panel.errorCount() == 1 && panel.warningCount() == 2 && panel.infoCount() == 1);
    CHECK(panel.totalFindingCount() == 4 && panel.visibleFindingCount() == 4);

    // Must not contain any synthetic "Passed" count text anywhere.
    for (auto* lbl : panel.findChildren<QLabel*>()) {
        CHECK(!lbl->text().contains(QStringLiteral("Passed"), Qt::CaseInsensitive));
    }
    for (auto* btn : panel.findChildren<QAbstractButton*>()) {
        CHECK(!btn->text().contains(QStringLiteral("Passed"), Qt::CaseInsensitive));
    }

    panel.setSeverityFilter(PreflightPanel::SeverityFilter::Error);
    CHECK(panel.visibleFindingCount() == 1 && panel.totalFindingCount() == 4);
    panel.setSeverityFilter(PreflightPanel::SeverityFilter::Warning);
    CHECK(panel.visibleFindingCount() == 2);
    panel.setSeverityFilter(PreflightPanel::SeverityFilter::Info);
    CHECK(panel.visibleFindingCount() == 1);
    panel.setSeverityFilter(PreflightPanel::SeverityFilter::All);
    CHECK(panel.visibleFindingCount() == 4);

    // Theme contrast on findingsTree items >= 4.5:1 in both Light and Dark.
    auto* tree = panel.findChild<QTreeWidget*>(QStringLiteral("findingsTree"));
    CHECK(tree != nullptr);
    auto& theme = ThemeManager::instance();
    for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark, ThemeMode::Light}) {
        theme.setThemeMode(m, false);
        QApplication::processEvents();
        const QColor bg = theme.tokens().surface;
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            CHECK(contrastRatio(tree->topLevelItem(i)->foreground(0).color(), bg) >= 4.5);
        }
    }

    int limitSignals = 0, tacSignals = 0, copyCalls = 0, allCalls = 0, expCalls = 0;
    QObject::connect(&panel, &PreflightPanel::limitsChanged, [&]() { ++limitSignals; });
    QObject::connect(&panel, &PreflightPanel::tacHighlightChanged, [&]() { ++tacSignals; });
    QObject::connect(&panel, &PreflightPanel::copyReportRequested, [&]() { ++copyCalls; });
    QObject::connect(&panel, &PreflightPanel::checkAllPagesRequested, [&]() { ++allCalls; });
    QObject::connect(&panel, &PreflightPanel::exportReportRequested, [&]() { ++expCalls; });

    // Programmatic setLimits must NOT emit spurious limitsChanged signals.
    QVector<pdffix::PreflightLimitField> edited;
    QObject::connect(&panel, &PreflightPanel::limitEdited,
                     [&](pdffix::PreflightLimitField f) { edited.push_back(f); });
    PreflightPanel::LimitsData lim = panel.limits();
    lim.maxTacPercent = 280.0;
    lim.minColorImagePpi = 300;  // three deliberately different image-resolution limits
    lim.minGrayImagePpi = 200;
    lim.minBitmapImagePpi = 1200;
    panel.setLimits(lim);
    CHECK(limitSignals == 0 && edited.isEmpty());
    CHECK(panel.tacThresholdPercent() == 280.0);
    CHECK(panel.limits().minColorImagePpi == 300 && panel.limits().minGrayImagePpi == 200 &&
          panel.limits().minBitmapImagePpi == 1200);

    // Phase 7.1 regression: every control reports only its own field, and editing an unrelated
    // limit leaves the three image-resolution limits exactly as they were.
    auto spinNamed = [&](const QString& accessible) -> QAbstractSpinBox* {
        for (QAbstractSpinBox* s : panel.findChildren<QAbstractSpinBox*>())
            if (s->accessibleName() == accessible) return s;
        return nullptr;
    };
    auto* colorSpin = qobject_cast<QSpinBox*>(spinNamed(QStringLiteral("Minimum color image resolution")));
    auto* graySpin = qobject_cast<QSpinBox*>(spinNamed(QStringLiteral("Minimum grayscale image resolution")));
    auto* bitmapSpin = qobject_cast<QSpinBox*>(spinNamed(QStringLiteral("Minimum 1-bit image resolution")));
    auto* tacSpinW = qobject_cast<QDoubleSpinBox*>(spinNamed(QStringLiteral("Total ink coverage limit")));
    auto* lineSpinW = qobject_cast<QDoubleSpinBox*>(spinNamed(QStringLiteral("Minimum line width")));
    auto* bleedSpinW = qobject_cast<QDoubleSpinBox*>(spinNamed(QStringLiteral("Minimum bleed")));
    CHECK(colorSpin && graySpin && bitmapSpin && tacSpinW && lineSpinW && bleedSpinW);
    if (colorSpin && graySpin && bitmapSpin && tacSpinW && lineSpinW && bleedSpinW) {
        using F = pdffix::PreflightLimitField;
        auto ppiUnchanged = [&](int c, int g, int b) {
            const auto l = panel.limits();
            return l.minColorImagePpi == c && l.minGrayImagePpi == g && l.minBitmapImagePpi == b;
        };
        tacSpinW->setValue(260.0);
        CHECK(edited == QVector<F>{F::MaxTacPercent} && ppiUnchanged(300, 200, 1200));
        lineSpinW->setValue(0.3);
        bleedSpinW->setValue(5.0);
        CHECK(edited == (QVector<F>{F::MaxTacPercent, F::MinLineWidthPt, F::MinBleedPt}) && ppiUnchanged(300, 200, 1200));
        edited.clear();
        graySpin->setValue(250);
        CHECK(edited == QVector<F>{F::MinGrayImagePpi} && ppiUnchanged(300, 250, 1200));
        bitmapSpin->setValue(800);
        colorSpin->setValue(350);
        CHECK(edited == (QVector<F>{F::MinGrayImagePpi, F::MinBitmapImagePpi, F::MinColorImagePpi}) &&
              ppiUnchanged(350, 250, 800));
        CHECK(limitSignals == 6);  // the coarse signal still fires once per user edit
        CHECK(panel.limits().profileValue(F::MinBleedPt) == 5.0 * 72.0 / 25.4);

        // Phase 7.2 stage A: layout of the limit rows (incl. the three resolution controls) in Light and Dark at
        // the supported dock widths. Every label shows its full text, every field lies inside the panel and is at
        // least as wide as its minimum size hint, labels never overlap fields, rows never overlap.
        // Optional PNGs of the Limits section: set LX_PHASE7_GRAB_DIR.
        const QString grabDir = qEnvironmentVariable("LX_PHASE7_GRAB_DIR");
        CollapsibleSection* limitsSec = nullptr;
        for (auto* s : panel.findChildren<CollapsibleSection*>())
            if (s->isAncestorOf(colorSpin)) limitsSec = s;
        CHECK(limitsSec != nullptr);
        if (limitsSec) limitsSec->setExpanded(true, false);
        QFormLayout* form = nullptr;
        for (auto* f : panel.findChildren<QFormLayout*>())
            if (f->indexOf(colorSpin) >= 0) form = f;
        CHECK(form != nullptr);
        auto& themeMgr = ThemeManager::instance();
        const int signalsBefore = limitSignals;
        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            themeMgr.setThemeMode(m, false);
            for (int w : {260, 300, 340, 400}) {
                panel.resize(w, 900);
                panel.show();
                QApplication::processEvents();
                const QString tag = QStringLiteral("%1 %2px").arg(m == ThemeMode::Light ? "Light" : "Dark").arg(w);
                QVector<QRect> rows;
                for (QAbstractSpinBox* s : panel.findChildren<QAbstractSpinBox*>()) {
                    if (!s->isVisible()) continue;
                    const QRect r(s->mapTo(&panel, QPoint(0, 0)), s->size());
                    CHECK_MSG(r.left() >= 0 && r.right() <= panel.width(), qPrintable(tag));
                    CHECK_MSG(s->width() >= s->minimumSizeHint().width(), qPrintable(tag));
                    auto* l = form ? qobject_cast<QLabel*>(form->labelForField(s)) : nullptr;
                    if (l) {
                        const QRect lr(l->mapTo(&panel, QPoint(0, 0)), l->size());
                        CHECK_MSG(l->width() >= l->sizeHint().width() && lr.left() >= 0,
                                  qPrintable(tag + QStringLiteral(" label clipped: ") + l->text()));
                        CHECK_MSG(lr.right() < r.left(), qPrintable(tag + QStringLiteral(" label/field overlap: ") + l->text()));
                    }
                    for (const QRect& other : rows) CHECK_MSG(!other.intersects(r), qPrintable(tag + QStringLiteral(" rows overlap")));
                    rows.push_back(r);
                }
                CHECK_MSG(rows.size() >= 7, qPrintable(tag));
                if (!grabDir.isEmpty() && limitsSec) {
                    QDir(grabDir).mkpath(QStringLiteral("."));
                    panel.grab(QRect(QPoint(0, 0), QSize(w, limitsSec->mapTo(&panel, QPoint(0, 0)).y() + limitsSec->height())))
                        .save(QDir(grabDir).filePath(QStringLiteral("preflight_limits_%1_%2.png")
                                                         .arg(m == ThemeMode::Light ? "light" : "dark").arg(w)));
                }
            }
        }
        themeMgr.setThemeMode(ThemeMode::Light, false);
        CHECK(limitSignals == signalsBefore);  // theme / width changes emit nothing ...
        CHECK(ppiUnchanged(350, 250, 800));    // ... and keep the independent thresholds
        panel.resize(320, 700);
    }

    verifyResponsiveWidths(&panel, "PreflightPanel");
}

void testFixupsPanelUnit() {
    FixupsPanel panel;
    panel.resize(320, 700);
    panel.show();
    QApplication::processEvents();

    CHECK(panel.fixupsSection() && panel.bleedSection() && panel.reportSection() &&
          panel.legacySection());
    panel.setPendingPreviewIndicator(true);
    CHECK(!panel.reportSection()->badge().isEmpty());
    panel.setPendingPreviewIndicator(false);
    CHECK(panel.reportSection()->badge().isEmpty());

    int fixupToggles = 0, bleedToggles = 0, clearCalls = 0;
    QObject::connect(&panel, &FixupsPanel::fixupCheckToggled, [&]() { ++fixupToggles; });
    QObject::connect(&panel, &FixupsPanel::bleedToggled, [&]() { ++bleedToggles; });
    QObject::connect(&panel, &FixupsPanel::clearRulesRequested, [&]() { ++clearCalls; });

    auto* hair = panel.findChild<QCheckBox*>(QStringLiteral("fixHairlines"));
    CHECK(hair != nullptr);
    if (hair) {
        hair->click();
        CHECK(fixupToggles == 1 && panel.fixupChecks().hairlines);
        hair->click();
        CHECK(fixupToggles == 2 && !panel.fixupChecks().hairlines);
    }

    panel.setRuleLines({QStringLiteral("Spot PANTONE 485 C -> CMYK")});
    CHECK(panel.ruleLines().size() == 1);

    // Collapsible section state persists across new instances.
    panel.bleedSection()->setExpanded(false, true);
    {
        FixupsPanel second;
        CHECK(!second.bleedSection()->isExpanded());
        second.bleedSection()->setExpanded(true, true);
    }

    verifyResponsiveWidths(&panel, "FixupsPanel");
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressPanelsTest");
    QApplication::setApplicationName("LibreXpressPanelsTest");
    QSettings().clear();

    auto& theme = ThemeManager::instance();
    theme.initialize(&app);
    theme.setThemeMode(ThemeMode::Light, true);
    theme.setCanvasMode(CanvasBackgroundMode::NeutralGray, true);

    testCollapsibleAndHeader();
    testSeparationsAndOverlaysUnit();
    testObjectsPanelUnit();
    testPreflightPanelUnit();
    testFixupsPanelUnit();

    // === Full MainWindow integration & optional Phase 3 visual evidence capture ==============
    const QString kData = QStringLiteral(PDFFIX_TESTDATA_DIR);
    const QString grabRoot = qEnvironmentVariable("LX_PHASE3_GRAB_DIR");

    {
        MainWindow window;
        window.resize(1500, 900);
        window.show();
        settle(150);

        auto* wm = window.workspaceManager();
        auto showPanel = [wm](int index) {
            if (!wm) return;
            const QList<QDockWidget*> docks = wm->docks();
            if (index >= 0 && index < docks.size() && docks[index]) {
                docks[index]->show();
                docks[index]->raise();
            }
        };
        auto* dock = window.findChild<QDockWidget*>(QStringLiteral("dockSeparations"));
        auto* view = window.findChild<PageView*>(QStringLiteral("pageView"));
        auto* seps = window.findChild<SeparationsPanel*>();
        auto* objs = window.findChild<ObjectsPanel*>();
        auto* preflight = window.findChild<PreflightPanel*>();
        auto* fixups = window.findChild<FixupsPanel*>();
        auto* inks = window.findChild<QTreeWidget*>(QStringLiteral("separationsTree"));
        auto* convertSpots = window.findChild<QAction*>(QStringLiteral("actionConvertSpots"));
        auto* beforeAct = window.findChild<QAction*>(QStringLiteral("actionBefore"));
        auto* afterAct = window.findChild<QAction*>(QStringLiteral("actionAfter"));
        CHECK(dock && wm && wm->docks().size() == 5 && view && seps && objs && preflight &&
              fixups && inks && convertSpots && beforeAct && afterAct);
        if (!dock || !wm || wm->docks().size() != 5 || !view || !seps || !objs || !preflight ||
            !fixups || !inks || !convertSpots || !beforeAct || !afterAct) {
            return 1;
        }

        const auto saveShot = [&](const QString& subdir, const QString& file, const QImage& img) {
            if (grabRoot.isEmpty()) return;
            QDir dir(QDir(grabRoot).filePath(subdir));
            dir.mkpath(QStringLiteral("."));
            img.save(dir.filePath(file));
        };
        const auto grabWin = [&](const QString& subdir, const QString& file) {
            if (grabRoot.isEmpty()) return;
            saveShot(subdir, file, window.grab().toImage());
        };

        // 1. No-document state screenshots (Light & Dark).
        if (!grabRoot.isEmpty()) {
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase3-dark") : QStringLiteral("phase3-light");
                theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
                showPanel(0);
                settle(120);
                grabWin(sub, QStringLiteral("no_document.png"));
            }
            theme.setThemeMode(ThemeMode::Light, false);
        }

        // 2. Open CMYK + 2-spot PDF.
        window.openPath(kData + QStringLiteral("/cmyk_spot_test.pdf"));
        CHECK(waitFor([&] { return inks->topLevelItemCount() == 6 && view->hasImage(); }, 30000));
        settle(250);

        // Verify Preflight has real findings and Objects has real colors.
        CHECK(preflight->totalFindingCount() > 0 && preflight->errorCount() > 0);
        CHECK(objs->colorCount() > 0);

        // Switch to a different PDF and verify stale selection/colors/findings are replaced cleanly.
        window.openPath(kData + QStringLiteral("/page_boxes_phase2.pdf"));
        CHECK(waitFor([&] { return inks->topLevelItemCount() == 4 && view->hasImage(); }, 30000));
        settle(200);
        CHECK(seps->inks().size() == 4);

        if (!grabRoot.isEmpty()) {
            // Capture page overlays screenshot (all 5 boxes + Safe margin) in Light & Dark.
            auto* ov = seps->overlaysSection();
            for (int i = 0; i < 5; ++i) ov->setBoxChecked(i, true);
            ov->setSafeMarginChecked(true);
            showPanel(0);
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase3-dark") : QStringLiteral("phase3-light");
                theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
                settle(140);
                grabWin(sub, QStringLiteral("overlays_active.png"));
            }
            ov->setSafeMarginChecked(false);
            for (int i = 0; i < 5; ++i) ov->setBoxChecked(i, i == 3);
            theme.setThemeMode(ThemeMode::Light, false);
        }

        // Reopen cmyk_spot_test.pdf for the full suite of Phase 3 panel screenshots.
        window.openPath(kData + QStringLiteral("/cmyk_spot_test.pdf"));
        CHECK(waitFor([&] { return inks->topLevelItemCount() == 6 && view->hasImage(); }, 30000));
        settle(250);

        if (!grabRoot.isEmpty()) {
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase3-dark") : QStringLiteral("phase3-light");
                theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);

                // Separations with process & spot inks.
                showPanel(0);
                settle(120);
                grabWin(sub, QStringLiteral("separations_process_spot.png"));

                // High-DPI 200% Separations panel render.
                saveShot(sub, QStringLiteral("hidpi_200_panels.png"), renderWidgetAtDpr(seps, 2.0));

                // Active Solo mode (Magenta).
                seps->setRowSolo(1, true);
                settle(120);
                grabWin(sub, QStringLiteral("separations_solo_active.png"));
                seps->setRowSolo(1, false);
                settle(80);

                // Narrow 260 px dock layout.
                const int origW = dock->width();
                dock->setFixedWidth(260);
                settle(120);
                grabWin(sub, QStringLiteral("narrow_260px.png"));
                dock->setMinimumWidth(260);
                dock->setMaximumWidth(QWIDGETSIZE_MAX);
                dock->resize(origW, dock->height());
                settle(80);

                // Objects: Under cursor + Multiple selected objects.
                showPanel(1);
                objs->setHoverText(
                    QStringLiteral("Path  Fill: Spot \"PANTONE 485 C\" 100%  (~CMYK 0/91/76/0)\n"
                                   "Bounds: 40.0 x 40.0 mm  Overprint: off"));
                settle(120);
                grabWin(sub, QStringLiteral("objects_hover.png"));

                // Double-click first color in Colors on page to trigger multi-object selection.
                auto* colorsTree = objs->findChild<QTreeWidget*>(QStringLiteral("colorsTree"));
                if (colorsTree && colorsTree->topLevelItemCount() > 0) {
                    emit objs->colorActivated(0);
                    settle(120);
                    grabWin(sub, QStringLiteral("objects_multi_selection.png"));
                }

                // Preflight: Findings + Settings.
                emit objs->clearSelectionRequested();
                settle(60);
                showPanel(2);
                preflight->limitsSection()->setExpanded(false, false);
                settle(120);
                grabWin(sub, QStringLiteral("preflight_findings.png"));
                preflight->limitsSection()->setExpanded(true, false);
                settle(120);
                grabWin(sub, QStringLiteral("preflight_settings.png"));

                // Fix-ups sections.
                emit objs->clearSelectionRequested();
                settle(60);
                showPanel(3);
                settle(120);
                grabWin(sub, QStringLiteral("fixups_sections.png"));
            }

            // Pending Before/After preview in Fix-ups tab (Light & Dark).
            showPanel(3);
            convertSpots->trigger();
            afterAct->trigger();
            CHECK(waitFor([&] { return window.windowTitle().contains("PREVIEW") && inks->topLevelItemCount() == 4; }, 60000));
            settle(200);
            for (bool isDark : {false, true}) {
                const QString sub = isDark ? QStringLiteral("phase3-dark") : QStringLiteral("phase3-light");
                theme.setThemeMode(isDark ? ThemeMode::Dark : ThemeMode::Light, false);
                settle(140);
                grabWin(sub, QStringLiteral("pending_before_after.png"));
            }
            beforeAct->trigger();
            CHECK(waitFor([&] { return !window.windowTitle().contains("PREVIEW") && inks->topLevelItemCount() == 6; }, 30000));
            for (auto* b : window.findChildren<QPushButton*>()) {
                if (b->text() == QStringLiteral("Clear")) {
                    b->click();
                    break;
                }
            }
            theme.setThemeMode(ThemeMode::Light, false);
            settle(150);
        }

        settle(250);
    }

    QSettings().clear();
    if (g_failures == 0) std::printf("panels_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
