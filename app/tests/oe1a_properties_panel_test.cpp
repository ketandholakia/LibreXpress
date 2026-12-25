// OE-1A automated verification for the read-only Properties dock panel.
//
// Covers:
// - Empty / single / mixed / unknown / not-applicable panel states.
// - Unit conversion (mm / pt / in), theme changes, accessibility metadata.
// - Narrow and floating layouts, collapsible sections.
// - Mandatory canvas-stability regression: selecting, adding, removing,
//   clearing, repeating and switching vector/text/image selections must not
//   change the PageView geometry, zoom or visible image rectangle, must not
//   show/open/raise the Properties dock, and must not change the active
//   sidebar tab. Verified in Zoom, Fit Page and Fit Width, with the panel
//   hidden, visible and tabified-inactive.
// - Inspect / Default / Fix-ups / Focus presets, Focus snapshot restore,
//   floating-layout persistence, missing/legacy workspace fallback.
// - Page navigation, Before/After preview, failed open and hover independence.
//
// These are offscreen synthetic captures. They are not real-desktop, DPI or
// assistive-technology qualification.

#include "MainWindow.h"
#include "ObjectModel.h"
#include "ObjectProperties.h"
#include "PageView.h"
#include "PdfSeparationEngine.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/panels/ObjectPropertiesPanel.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/CollapsibleSection.h"
#include "ui/widgets/InkComponentInspector.h"
#include "ui/workspace/WorkspaceManager.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#define CHECK(x)                                                           \
    do {                                                                   \
        if (!(x)) {                                                        \
            std::fprintf(stderr, "FAIL %d %s\n", __LINE__, #x);           \
            std::exit(1);                                                  \
        }                                                                  \
    } while (0)
#define CHECK_MSG(x, msg)                                                  \
    do {                                                                   \
        if (!(x)) {                                                        \
            std::fprintf(stderr, "FAIL %d %s: %s\n", __LINE__, #x, msg);  \
            std::exit(1);                                                  \
        }                                                                  \
    } while (0)

using namespace librexpress::ui;

namespace {

const QString kFixtureDir = QStringLiteral(PDFFIX_TESTDATA_DIR);
const QString kVectorFixture =
    kFixtureDir + QStringLiteral("/../spikes/evidence/oe1_object_properties/fixtures/oe1_op_rotated.pdf");
const QString kImageFixture = kFixtureDir + QStringLiteral("/phase7_images.pdf");
const QString kTextFixture = kFixtureDir + QStringLiteral("/phase3_black_overlap.pdf");
const QString kSpotFixture = kFixtureDir + QStringLiteral("/cmyk_spot_test.pdf");

void settle(int ms = 120) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 20);
}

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

QString stateOf(pdffix::PropertyState state) {
    switch (state) {
    case pdffix::PropertyState::Known: return QStringLiteral("Known");
    case pdffix::PropertyState::Mixed: return QStringLiteral("Mixed");
    case pdffix::PropertyState::Unknown: return QStringLiteral("Unknown");
    case pdffix::PropertyState::NotApplicable: return QStringLiteral("NotApplicable");
    }
    return QString();
}

void setCmyk(pdffix::Property<pdffix::ObjColor>& property, bool present, float c, float m, float y,
             float k) {
    property.state = pdffix::PropertyState::Known;
    property.value = {};
    property.value.present = present;
    property.value.kind = pdffix::ColorSpaceKind::Cmyk;
    property.value.csName = "DeviceCMYK";
    property.value.comps = {c, m, y, k};
}

pdffix::ObjectPropertySummary vectorSummary() {
    pdffix::ObjectPropertySummary s;
    s.count = 1;
    s.types = {pdffix::ObjKind::Path};
    s.x0 = 10.f;
    s.y0 = 20.f;
    s.x1 = 40.f;
    s.y1 = 55.f;
    setCmyk(s.fill, true, 0.f, 0.f, 0.f, 1.f);
    setCmyk(s.stroke, true, 0.f, 1.f, 0.f, 0.f);
    s.strokeWidthPt = {pdffix::PropertyState::Known, 2.f};
    s.fillOverprint = {pdffix::PropertyState::Known, true};
    s.strokeOverprint = {pdffix::PropertyState::Known, false};
    s.sharedOpm = {pdffix::PropertyState::Known, 1};
    s.opacity = {pdffix::PropertyState::Known, 0.5f};
    s.blendMode = {pdffix::PropertyState::Unknown, {}};
    return s;
}

pdffix::ObjectPropertySummary imageSummary() {
    pdffix::ObjectPropertySummary s;
    s.count = 1;
    s.types = {pdffix::ObjKind::Image};
    s.x0 = 12.f;
    s.y0 = 14.f;
    s.x1 = 112.f;
    s.y1 = 84.f;
    s.fill.state = pdffix::PropertyState::NotApplicable;
    s.stroke.state = pdffix::PropertyState::NotApplicable;
    s.strokeWidthPt.state = pdffix::PropertyState::NotApplicable;
    s.fillOverprint.state = pdffix::PropertyState::NotApplicable;
    s.strokeOverprint.state = pdffix::PropertyState::NotApplicable;
    s.sharedOpm = {pdffix::PropertyState::Known, 1};
    s.opacity = {pdffix::PropertyState::Known, 1.f};
    s.imageWidthPx = {pdffix::PropertyState::Known, 640};
    s.imageHeightPx = {pdffix::PropertyState::Known, 480};
    s.imagePpiX = {pdffix::PropertyState::Known, 300.f};
    s.imagePpiY = {pdffix::PropertyState::Known, 280.f};
    s.imageColorspace = {pdffix::PropertyState::Known, "ICCBased CMYK"};
    s.imageBitsPerComponent = {pdffix::PropertyState::Known, 8};
    return s;
}

struct ViewSnapshot {
    QRect geometry;
    QPoint globalOrigin;
    QRectF displayedPage;
    double zoom = 0.0;
    QRectF visible;
    bool propertiesVisible = false;
    bool propertiesTabActive = false;
    bool objectsVisible = false;
    QStringList activeTabs;
};

ViewSnapshot snapshot(MainWindow& window, QDockWidget* properties, QDockWidget* objects) {
    ViewSnapshot s;
    PageView* view = window.pageViewForTest();
    s.geometry = view->geometry();
    s.globalOrigin = view->mapToGlobal(QPoint(0, 0));
    s.displayedPage = view->pageWidgetRect();
    s.zoom = view->zoom();
    s.visible = view->visibleImageRect();
    s.propertiesVisible = properties && properties->isVisible();
    s.propertiesTabActive = properties && !properties->isHidden();
    s.objectsVisible = objects && objects->isVisible();
    for (auto* tabs : window.findChildren<QTabBar*>()) {
        if (tabs->isVisible())
            s.activeTabs << tabs->tabText(tabs->currentIndex());
    }
    return s;
}

bool sameFloat(double a, double b) { return std::fabs(a - b) < 1e-9; }
bool sameRect(const QRectF& a, const QRectF& b) {
    return sameFloat(a.x(), b.x()) && sameFloat(a.y(), b.y()) && sameFloat(a.width(), b.width()) &&
           sameFloat(a.height(), b.height());
}

bool sameCanvas(const ViewSnapshot& a, const ViewSnapshot& b) {
    return a.geometry == b.geometry && a.globalOrigin == b.globalOrigin &&
           sameRect(a.displayedPage, b.displayedPage) &&
           sameFloat(a.zoom, b.zoom) && sameRect(a.visible, b.visible);
}

// Waits until the dock/canvas layout has actually settled, so a preset's
// deferred QMainWindow layout activation is not mistaken for a selection
// side effect. Selection checks still compare settled state before and after.
ViewSnapshot stableSnapshot(MainWindow& window, QDockWidget* properties, QDockWidget* objects) {
    ViewSnapshot previous = snapshot(window, properties, objects);
    int identical = 0;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 2000 && identical < 3) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        const ViewSnapshot current = snapshot(window, properties, objects);
        if (sameCanvas(previous, current))
            ++identical;
        else
            identical = 0;
        previous = current;
    }
    return previous;
}

// Selection and removal must never change the canvas or dock activation.
void checkSelectionPreservesCanvas(MainWindow& window, QDockWidget* properties, QDockWidget* objects,
                                   const std::vector<int>& select, const QString& context) {
    const ViewSnapshot before = stableSnapshot(window, properties, objects);
    window.selectObjectIdsForTest(select);
    const ViewSnapshot after = stableSnapshot(window, properties, objects);
    const QString canvasDetail =
        QStringLiteral("before geom %1,%2 %3x%4 zoom %5 visible %6,%7 %8x%9 -> "
                       "after geom %10,%11 %12x%13 zoom %14 visible %15,%16 %17x%18")
            .arg(before.geometry.x()).arg(before.geometry.y())
            .arg(before.geometry.width()).arg(before.geometry.height())
            .arg(before.zoom)
            .arg(before.visible.x()).arg(before.visible.y())
            .arg(before.visible.width()).arg(before.visible.height())
            .arg(after.geometry.x()).arg(after.geometry.y())
            .arg(after.geometry.width()).arg(after.geometry.height())
            .arg(after.zoom)
            .arg(after.visible.x()).arg(after.visible.y())
            .arg(after.visible.width()).arg(after.visible.height());
    CHECK_MSG(sameCanvas(before, after),
              qPrintable(context + QStringLiteral(" changed canvas geometry/zoom/visible rect: ") +
                         canvasDetail));
    CHECK_MSG(before.propertiesVisible == after.propertiesVisible,
              qPrintable(context + QStringLiteral(" toggled Properties visibility")));
    CHECK_MSG(before.propertiesTabActive == after.propertiesTabActive,
              qPrintable(context + QStringLiteral(" changed Properties dock activation")));
    CHECK_MSG(before.objectsVisible == after.objectsVisible,
              qPrintable(context + QStringLiteral(" changed sidebar activation")));
    CHECK_MSG(before.activeTabs == after.activeTabs,
              qPrintable(context + QStringLiteral(" changed active dock tab")));
}

std::vector<int> idsOfKind(const MainWindow& window, pdffix::ObjKind kind, int limit = 1) {
    std::vector<int> ids;
    const pdffix::PageObjects& page = window.objectsForTest();
    for (size_t i = 0; i < page.objects.size() && static_cast<int>(ids.size()) < limit; ++i) {
        if (page.objects[i].kind == kind) ids.push_back(static_cast<int>(i));
    }
    return ids;
}

bool openAndWait(MainWindow& window, const QString& path, int timeoutMs = 30000) {
    CHECK(waitFor([&] { return !window.engineBusyForTest(); }, timeoutMs));
    window.openPath(path);
    return waitFor(
        [&] {
            return !window.engineBusyForTest() &&
                   window.pageViewForTest()->hasImage() &&
                   !window.objectsForTest().objects.empty() &&
                   window.windowTitle().contains(QFileInfo(path).fileName());
        },
        timeoutMs);
}

// Runs select / add / remove / clear / repeat against the current view and
// asserts the canvas and dock activation never move.
void runSelectionSequence(MainWindow& window, QDockWidget* properties, QDockWidget* objects,
                          const std::vector<int>& anchor, const std::vector<int>& other,
                          const QString& context) {
    CHECK(!anchor.empty());
    std::vector<int> pair = anchor;
    for (int id : other) {
        if (std::find(pair.begin(), pair.end(), id) == pair.end()) pair.push_back(id);
    }
    checkSelectionPreservesCanvas(window, properties, objects, anchor,
                                  context + QStringLiteral(" single"));
    if (!other.empty())
        checkSelectionPreservesCanvas(window, properties, objects, pair,
                                      context + QStringLiteral(" add"));
    if (!other.empty())
        checkSelectionPreservesCanvas(window, properties, objects, other,
                                      context + QStringLiteral(" remove"));
    checkSelectionPreservesCanvas(window, properties, objects, {}, context + QStringLiteral(" clear"));
    checkSelectionPreservesCanvas(window, properties, objects, anchor,
                                  context + QStringLiteral(" repeat 1"));
    checkSelectionPreservesCanvas(window, properties, objects, anchor,
                                  context + QStringLiteral(" repeat 2"));
}

void runFullSelectionMatrix(MainWindow& window, QDockWidget* properties, QDockWidget* objects,
                            const std::vector<int>& anchor, const std::vector<int>& other,
                            const QString& kind) {
    auto* view = window.pageViewForTest();
    for (int state = 0; state < 3; ++state) {
        window.workspaceManager()->applyPreset(state == 2 ? WorkspacePreset::Inspect
                                                         : WorkspacePreset::Default);
        if (state == 1) {
            properties->show();
            properties->raise();
        }
        if (state == 2) objects->raise();
        settle(200);
        const QString stateName = state == 0 ? QStringLiteral("hidden")
                                  : state == 1 ? QStringLiteral("visible")
                                               : QStringLiteral("tabified-inactive");
        for (int mode = 0; mode < 3; ++mode) {
            if (mode == 0) view->fitToWindow();
            if (mode == 1) view->fitToWidth();
            if (mode == 2) view->setZoom(1.8);
            settle(120);
            runSelectionSequence(window, properties, objects, anchor, other,
                                 kind + QLatin1Char(' ') + stateName +
                                     QStringLiteral(" mode %1").arg(mode));
            auto* panel = window.objectPropertiesPanelForTest();
            auto* inspector = panel->inkInspector();
            CHECK(inspector);
            auto* section = panel->findChild<CollapsibleSection*>(QStringLiteral("oe1aInkInspectorSlot"));
            CHECK(section);
            const auto before = stableSnapshot(window, properties, objects);
            inspector->setChannel(1);
            inspector->setShowAll(true);
            section->setExpanded(false, false);
            const auto collapsed = stableSnapshot(window, properties, objects);
            CHECK(sameCanvas(before, collapsed));
            CHECK(before.activeTabs == collapsed.activeTabs);
            CHECK(before.propertiesVisible == collapsed.propertiesVisible);
            section->setExpanded(true, false);
            inspector->setChannel(0);
            inspector->setShowAll(false);
            const auto expanded = stableSnapshot(window, properties, objects);
            CHECK(sameCanvas(before, expanded));
            CHECK(before.activeTabs == expanded.activeTabs);
            CHECK(before.propertiesVisible == expanded.propertiesVisible);
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressOE1ATest");
    QApplication::setApplicationName("LibreXpressOE1ATest");
    QSettings().clear();
    ThemeManager::instance().initialize(&app);
    ThemeManager::instance().setThemeMode(ThemeMode::Light, false);

    const QString grabRoot = qEnvironmentVariable("LX_OE1A_GRAB_DIR");
    if (!grabRoot.isEmpty()) QDir().mkpath(grabRoot);
    const auto saveWidget = [&](QWidget* widget, const QString& name) {
        if (grabRoot.isEmpty()) return;
        CHECK(widget != nullptr);
        if (widget) CHECK(widget->grab().save(QDir(grabRoot).filePath(name)));
    };

    // =====================================================================
    // 1. Panel states, units, accessibility, narrow/float/theme/collapse
    // =====================================================================
    {
        ObjectPropertiesPanel panel;
        panel.resize(360, 720);
        panel.show();
        settle(60);

        CHECK(!panel.hasSelection());
        CHECK(panel.emptyText() == QStringLiteral("Select an object to inspect its properties."));
        CHECK(panel.emptyText().contains(QStringLiteral("Select an object")));
        auto* empty = panel.findChild<QLabel*>(QStringLiteral("oe1aEmpty"));
        auto* scroll = panel.findChild<QScrollArea*>(QStringLiteral("oe1aScroll"));
        auto* clearButton = panel.findChild<QToolButton*>(QStringLiteral("oe1aClearSelection"));
        auto* units = panel.findChild<QComboBox*>(QStringLiteral("oe1aUnits"));
        CHECK(empty && empty->isVisible());
        CHECK(scroll && !scroll->isVisible());
        CHECK(clearButton && !clearButton->isVisible());
        CHECK(units && units->count() == 3);
        CHECK(units->itemText(0) == QStringLiteral("mm") &&
              units->itemText(1) == QStringLiteral("pt") &&
              units->itemText(2) == QStringLiteral("in"));
        CHECK(!panel.accessibleName().isEmpty() && !panel.accessibleDescription().isEmpty());
        CHECK(!units->accessibleName().isEmpty());
        CHECK(!clearButton->accessibleName().isEmpty());
        CHECK(!empty->accessibleName().isEmpty());
        CHECK(panel.inkInspectorSlot() && panel.inkInspectorSlot()->isHidden());
        saveWidget(&panel, QStringLiteral("light_empty.png"));

        pdffix::ObjectPropertySummary s = vectorSummary();
        panel.setSummary(s, nullptr);
        settle(40);
        CHECK(panel.hasSelection());
        CHECK(!empty->isVisible() && scroll->isVisible() && clearButton->isVisible());
        CHECK(panel.summaryText().contains(QStringLiteral("1 selected")));
        CHECK(panel.summaryText().contains(QStringLiteral("Vector path")));
        CHECK(panel.detailsText().contains(QStringLiteral("C 0.00%")));
        CHECK(panel.detailsText().contains(QStringLiteral("M 100.00%")));
        CHECK(panel.detailsText().contains(QStringLiteral("On")));
        CHECK(panel.detailsText().contains(QStringLiteral("Off")));
        CHECK(panel.detailsText().contains(QStringLiteral("50.0%")));
        CHECK(panel.detailsText().contains(QStringLiteral("Unknown")));
        CHECK(panel.detailsText().contains(QStringLiteral("Paint bounds")));
        saveWidget(&panel, QStringLiteral("light_vector.png"));
        auto text = s;
        text.types = {pdffix::ObjKind::Text};
        panel.setSummary(text, nullptr);
        settle(20);
        CHECK(panel.summaryText().contains(QStringLiteral("Text")));
        saveWidget(&panel, QStringLiteral("light_text.png"));
        panel.setSummary(s, nullptr);
        settle(20);

        // Units: default mm, then exact point/inch conversions.
        CHECK(panel.unitIndex() == 0);
        CHECK(panel.detailsText().contains(QStringLiteral("3.53 mm")));
        panel.setUnitIndex(1);
        settle(20);
        CHECK(panel.unitIndex() == 1);
        CHECK(panel.detailsText().contains(QStringLiteral("10.00 pt")));
        CHECK(panel.detailsText().contains(QStringLiteral("30.00 pt")));
        CHECK(panel.detailsText().contains(QStringLiteral("2.00 pt")));
        panel.setUnitIndex(2);
        settle(20);
        CHECK(panel.detailsText().contains(QStringLiteral("0.14 in")));
        panel.setUnitIndex(0);

        // Mixed / unknown / not-applicable must stay distinct, never inferred.
        pdffix::ObjectPropertySummary mixed = s;
        mixed.count = 2;
        mixed.types = {pdffix::ObjKind::Path, pdffix::ObjKind::Text};
        mixed.selectionBounds = true;
        mixed.fill.state = pdffix::PropertyState::Mixed;
        mixed.stroke.state = pdffix::PropertyState::Unknown;
        mixed.strokeWidthPt.state = pdffix::PropertyState::Mixed;
        mixed.fillOverprint.state = pdffix::PropertyState::Unknown;
        mixed.strokeOverprint.state = pdffix::PropertyState::NotApplicable;
        mixed.sharedOpm.state = pdffix::PropertyState::Mixed;
        mixed.imageWidthPx.state = pdffix::PropertyState::NotApplicable;
        mixed.imageHeightPx.state = pdffix::PropertyState::NotApplicable;
        mixed.imagePpiX.state = pdffix::PropertyState::NotApplicable;
        mixed.imagePpiY.state = pdffix::PropertyState::NotApplicable;
        mixed.imageColorspace.state = pdffix::PropertyState::NotApplicable;
        mixed.imageBitsPerComponent.state = pdffix::PropertyState::NotApplicable;
        panel.setSummary(mixed, nullptr);
        settle(20);
        CHECK(panel.summaryText().contains(QStringLiteral("2 selected")));
        CHECK(panel.detailsText().contains(QStringLiteral("Combined selection")));
        CHECK(panel.detailsText().contains(QStringLiteral("Mixed")));
        CHECK(panel.detailsText().contains(QStringLiteral("Unknown")));
        CHECK(panel.detailsText().contains(QStringLiteral("Not applicable")));
        CHECK(!panel.findChild<QWidget*>(QStringLiteral("oe1aSectionImage"))->isVisible());
        saveWidget(&panel, QStringLiteral("light_mixed.png"));

        // Image metadata is informational only and uses the existing scan.
        pdffix::ObjectPropertySummary image = imageSummary();
        panel.setSummary(image, nullptr);
        settle(20);
        CHECK(panel.summaryText().contains(QStringLiteral("Image")));
        CHECK(panel.detailsText().contains(QStringLiteral("640")));
        CHECK(panel.detailsText().contains(QStringLiteral("480")));
        CHECK(panel.detailsText().contains(QStringLiteral("300.0 ppi")));
        CHECK(panel.detailsText().contains(QStringLiteral("280.0 ppi")));
        CHECK(panel.detailsText().contains(QStringLiteral("ICCBased CMYK")));
        CHECK(panel.detailsText().contains(QStringLiteral("8 bit")));
        CHECK(panel.findChild<QWidget*>(QStringLiteral("oe1aSectionImage"))->isVisible());
        saveWidget(&panel, QStringLiteral("light_image.png"));

        // No selection must never fabricate values.
        panel.clear();
        CHECK(!panel.hasSelection());
        CHECK(panel.emptyText() == QStringLiteral("Select an object to inspect its properties."));

        // Narrow widths must never expose a horizontal scrollbar or disable editors.
        for (int width : {260, 300, 360, 400}) {
            panel.resize(width, 680);
            panel.setSummary(s, nullptr);
            settle(30);
            CHECK(scroll->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff);
            CHECK(!scroll->horizontalScrollBar()->isVisible());
            CHECK(units->isEnabled());
            CHECK(clearButton->isEnabled());
            if (width == 260) saveWidget(&panel, QStringLiteral("light_narrow.png"));
        }

        // Collapsible sections keep keyboard focus and hide body content.
        auto* geometry = panel.findChild<CollapsibleSection*>(QStringLiteral("oe1aSectionGeometry"));
        CHECK(geometry);
        if (geometry) {
            CHECK(geometry->isExpanded());
            geometry->setExpanded(false, false);
            settle(20);
            CHECK(!geometry->isExpanded());
            CHECK(!geometry->contentWidget()->isVisible());
            geometry->setExpanded(true, false);
            settle(20);
            CHECK(geometry->isExpanded() && geometry->contentWidget()->isVisible());
            CHECK(geometry->toggleButton() && !geometry->toggleButton()->accessibleName().isEmpty());
        }

        // Light / Dark / System live theme updates keep the panel valid.
        panel.resize(360, 720);
        const QColor lightSurface = panel.palette().color(QPalette::Window);
        ThemeManager::instance().setThemeMode(ThemeMode::Dark, false);
        settle(40);
        CHECK(panel.hasSelection());
        CHECK(panel.palette().color(QPalette::Window) != lightSurface);
        CHECK(!panel.summaryText().isEmpty());
        pdffix::ObjectPropertySummary dark = vectorSummary();
        panel.setSummary(dark, nullptr);
        settle(20);
        saveWidget(&panel, QStringLiteral("dark_vector.png"));
        dark.types = {pdffix::ObjKind::Text};
        panel.setSummary(dark, nullptr);
        settle(20);
        saveWidget(&panel, QStringLiteral("dark_text.png"));
        panel.setSummary(imageSummary(), nullptr);
        settle(20);
        saveWidget(&panel, QStringLiteral("dark_image.png"));
        panel.setSummary(mixed, nullptr);
        settle(20);
        saveWidget(&panel, QStringLiteral("dark_mixed.png"));
        panel.setSummary(dark, nullptr);
        settle(20);
        ThemeManager::instance().setThemeMode(ThemeMode::System, false);
        settle(40);
        CHECK(panel.hasSelection());
        ThemeManager::instance().setThemeMode(ThemeMode::Light, false);
        settle(40);

        // Floating dock keeps the same panel instance and updates data.
        QDockWidget host(QStringLiteral("Properties"));
        host.setObjectName(QStringLiteral("oe1aFloatingHost"));
        auto* floatingPanel = new ObjectPropertiesPanel(&host);
        host.setWidget(floatingPanel);
        host.resize(320, 640);
        host.setFloating(true);
        host.show();
        settle(50);
        CHECK(host.isFloating() && floatingPanel->isVisible());
        floatingPanel->setSummary(image, nullptr);
        settle(20);
        CHECK(floatingPanel->hasSelection());
        CHECK(floatingPanel->summaryText().contains(QStringLiteral("Image")));
        saveWidget(&host, QStringLiteral("light_floating.png"));
        host.hide();
    }

    // =====================================================================
    // 2. MainWindow: structure, canvas stability, presets, persistence
    // =====================================================================
    MainWindow window;
    window.resize(1500, 900);
    window.show();
    settle(180);

    auto* propertiesDock = window.findChild<QDockWidget*>(QStringLiteral("dockProperties"));
    auto* objectsDock = window.findChild<QDockWidget*>(QStringLiteral("dockObjects"));
    auto* panel = window.objectPropertiesPanelForTest();
    PageView* view = window.pageViewForTest();
    CHECK(propertiesDock && objectsDock && panel && view);
    if (!propertiesDock || !objectsDock || !panel || !view) return 1;
    CHECK(propertiesDock->widget() == panel);
    CHECK(!propertiesDock->windowTitle().isEmpty());
    CHECK(propertiesDock->isHidden());

    // The old top bar is gone; the canvas host only contains the PageView.
    CHECK(window.findChild<QWidget*>(QStringLiteral("objectPropertiesBar")) == nullptr);
    CHECK(window.centralWidget() && window.centralWidget()->objectName() == QStringLiteral("canvasHost"));
    auto* canvasLayout = qobject_cast<QVBoxLayout*>(window.centralWidget()->layout());
    CHECK(canvasLayout && canvasLayout->count() == 1);
    CHECK(view->parentWidget() == window.centralWidget());
    saveWidget(&window, QStringLiteral("workspace_default_hidden.png"));

    // Panel action is registered, checkable, in the panel menu, and unique.
    const ActionRegistry* registry = window.actionRegistry();
    QAction* panelAction = registry ? registry->action(QLatin1String(actions::kPanelsProperties)) : nullptr;
    CHECK(panelAction && panelAction->isCheckable());
    CHECK(registry && registry->conflictingShortcuts().isEmpty());
    QMenu* panelsMenu = window.findChild<QMenu*>(QStringLiteral("panelsMenu"));
    CHECK(panelsMenu && panelsMenu->actions().contains(panelAction));
    CHECK(!panel->accessibleName().isEmpty() && !panel->accessibleDescription().isEmpty());

    // Open the deterministic rotated-CropBox/UserUnit fixture.
    CHECK_MSG(openAndWait(window, kVectorFixture), "vector fixture did not open/scan");
    settle(150);
    CHECK(window.selectedCountForTest() == 0);
    CHECK(!panel->hasSelection());

    // Alt hover independence: hover never mutates the persistent selection.
    view->setHoverCardRequireAltKey(true);
    CHECK(view->hoverCardRequireAltKey());
    window.selectObjectIdsForTest(idsOfKind(window, pdffix::ObjKind::Path));
    settle(40);
    const std::vector<int> pathIds = idsOfKind(window, pdffix::ObjKind::Path, 3);
    CHECK(pathIds.size() >= 2);
    runFullSelectionMatrix(window, propertiesDock, objectsDock, {pathIds.front()},
                           {pathIds.at(1)}, QStringLiteral("vector"));
    window.workspaceManager()->applyPreset(WorkspacePreset::Default);
    settle(200);
    window.selectObjectIdsForTest(pathIds);
    settle(40);
    const QString hoverBefore = panel->summaryText();
    const ViewSnapshot hoverCanvas = snapshot(window, propertiesDock, objectsDock);
    QMetaObject::invokeMethod(&window, "onHoverPoint", Qt::DirectConnection,
                              Q_ARG(QPointF, QPointF(-1, -1)));
    settle(20);
    CHECK(panel->summaryText() == hoverBefore);
    CHECK(sameCanvas(hoverCanvas, snapshot(window, propertiesDock, objectsDock)));

    // --- panel hidden: Default should keep it hidden while data updates -----
    CHECK(propertiesDock->isHidden());
    CHECK(panel->hasSelection());
    for (const char* mode : {"Fit Page", "Fit Width", "Zoom 250%"}) {
        const QString tag = QString::fromLatin1(mode);
        if (tag == QStringLiteral("Fit Page")) {
            view->fitToWindow();
        } else if (tag == QStringLiteral("Fit Width")) {
            view->fitToWidth();
        } else {
            view->setZoom(2.5);
        }
        settle(60);
        runSelectionSequence(window, propertiesDock, objectsDock, pathIds, {pathIds.front()},
                             tag + QStringLiteral(" hidden"));
        CHECK(propertiesDock->isHidden());
    }

    // --- panel visible: user opens it, then selection never moves canvas ----
    panelAction->trigger();
    settle(120);
    CHECK(propertiesDock->isVisible());
    CHECK(panel->hasSelection());
    saveWidget(&window, QStringLiteral("properties_visible.png"));
    view->fitToWindow();
    settle(80);
    // Capture a true "no selection -> selection" transition, not a re-selection.
    window.selectObjectIdsForTest({});
    settle(60);
    const ViewSnapshot visibleCanvasBefore = stableSnapshot(window, propertiesDock, objectsDock);
    saveWidget(view, QStringLiteral("canvas_before_selection.png"));
    window.selectObjectIdsForTest(pathIds);
    const ViewSnapshot visibleCanvasAfter = stableSnapshot(window, propertiesDock, objectsDock);
    CHECK(sameCanvas(visibleCanvasBefore, visibleCanvasAfter));
    saveWidget(view, QStringLiteral("canvas_after_selection.png"));
    saveWidget(view, QStringLiteral("canvas_before_inspector_update.png"));
    panel->inkInspector()->setChannel(1);
    panel->inkInspector()->setShowAll(true);
    CHECK(sameCanvas(visibleCanvasAfter, stableSnapshot(window, propertiesDock, objectsDock)));
    saveWidget(view, QStringLiteral("canvas_after_inspector_update.png"));
    panel->inkInspector()->setChannel(0);
    panel->inkInspector()->setShowAll(false);
    std::printf("canvas-stability: %dx%d view, zoom %.3f, visible %.1fx%.1f px at %.1f,%.1f "
                "unchanged by selection; displayed page (%.1f,%.1f %.1fx%.1f), global origin (%d,%d)\n",
                visibleCanvasBefore.geometry.width(), visibleCanvasBefore.geometry.height(),
                visibleCanvasBefore.zoom, visibleCanvasBefore.visible.width(),
                visibleCanvasBefore.visible.height(), visibleCanvasBefore.visible.x(),
                visibleCanvasBefore.visible.y(), visibleCanvasBefore.displayedPage.x(),
                visibleCanvasBefore.displayedPage.y(), visibleCanvasBefore.displayedPage.width(),
                visibleCanvasBefore.displayedPage.height(), visibleCanvasBefore.globalOrigin.x(),
                visibleCanvasBefore.globalOrigin.y());
    for (const char* mode : {"Fit Page", "Fit Width", "Zoom 180%"}) {
        const QString tag = QString::fromLatin1(mode);
        if (tag == QStringLiteral("Fit Page")) {
            view->fitToWindow();
        } else if (tag == QStringLiteral("Fit Width")) {
            view->fitToWidth();
        } else {
            view->setZoom(1.8);
        }
        settle(60);
        runSelectionSequence(window, propertiesDock, objectsDock, pathIds, {pathIds.at(1)},
                             tag + QStringLiteral(" visible"));
        CHECK(propertiesDock->isVisible());
    }

    // --- tabified-inactive: Inspect preset with Objects as the active tab --
    window.workspaceManager()->applyPreset(WorkspacePreset::Inspect);
    settle(160);
    CHECK(!propertiesDock->isHidden());
    CHECK(objectsDock->isVisible());
    CHECK(window.tabifiedDockWidgets(objectsDock).contains(propertiesDock));
    saveWidget(&window, QStringLiteral("inspect_tabified.png"));
    // Properties is tabified but inactive; selecting never raises it.
    const ViewSnapshot inspectBase = snapshot(window, propertiesDock, objectsDock);
    runSelectionSequence(window, propertiesDock, objectsDock, pathIds, {pathIds.at(2)},
                         QStringLiteral("Inspect tabified-inactive"));
    const ViewSnapshot inspectAfter = snapshot(window, propertiesDock, objectsDock);
    CHECK(inspectAfter.objectsVisible);
    CHECK(inspectAfter.propertiesVisible == inspectBase.propertiesVisible);
    CHECK(panel->hasSelection());
    CHECK(objectsDock->isVisible());
    CHECK(!propertiesDock->isHidden());

    // --- Focus hides every dock but keeps the panel data, then restores -----
    const QString focusBefore = panel->summaryText();
    window.workspaceManager()->applyPreset(WorkspacePreset::Focus);
    settle(140);
    CHECK(window.workspaceManager()->inFocusMode());
    CHECK(propertiesDock->isHidden() && objectsDock->isHidden());
    CHECK(panel->hasSelection());
    CHECK(panel->summaryText() == focusBefore);
    saveWidget(panel, QStringLiteral("focus_properties_data.png"));
    saveWidget(&window, QStringLiteral("focus_all_docks_hidden.png"));
    runSelectionSequence(window, propertiesDock, objectsDock, pathIds, {},
                         QStringLiteral("Focus"));
    CHECK(propertiesDock->isHidden());
    CHECK(window.workspaceManager()->restorePrevious());
    settle(160);
    CHECK(!propertiesDock->isHidden());
    CHECK(objectsDock->isVisible());

    // --- image selection from an existing scan, then page navigation --------
    window.workspaceManager()->applyPreset(WorkspacePreset::Default);
    settle(120);
    CHECK_MSG(openAndWait(window, kImageFixture), "image fixture did not open/scan");
    settle(150);
    const std::vector<int> imageIds = idsOfKind(window, pdffix::ObjKind::Image, 2);
    CHECK(!imageIds.empty());
    panelAction->trigger();
    settle(100);
    CHECK(propertiesDock->isVisible());
    runSelectionSequence(window, propertiesDock, objectsDock, imageIds,
                         imageIds.size() > 1 ? std::vector<int>{imageIds.at(1)} : std::vector<int>{},
                         QStringLiteral("image"));
    CHECK(panel->hasSelection());
    CHECK(panel->summaryText().contains(QStringLiteral("Image")));
    runFullSelectionMatrix(window, propertiesDock, objectsDock, {imageIds.front()},
                           imageIds.size() > 1 ? std::vector<int>{imageIds.at(1)}
                                               : std::vector<int>{},
                           QStringLiteral("image"));

    auto* pageSpin = window.findChild<QSpinBox*>(QStringLiteral("pageSpin"));
    CHECK(pageSpin && pageSpin->maximum() > 1);
    window.selectObjectIdsForTest(imageIds);
    settle(40);
    CHECK(panel->hasSelection());
    pageSpin->setValue(2);
    settle(20);
    // The old scan's properties are cleared immediately, before the new render.
    CHECK(!panel->hasSelection());
    CHECK(waitFor([&] { return window.currentPageIndexForTest() == 1; }, 30000));
    settle(150);
    CHECK(!panel->hasSelection());

    // --- text selection: panel distinguishes text and canvas is stable ------
    window.workspaceManager()->applyPreset(WorkspacePreset::Default);
    settle(100);
    CHECK_MSG(openAndWait(window, kTextFixture), "text fixture did not open/scan");
    settle(150);
    const std::vector<int> textIds = idsOfKind(window, pdffix::ObjKind::Text);
    CHECK_MSG(!textIds.empty(), "text fixture produced no text objects");
    const std::vector<int> textPaths = idsOfKind(window, pdffix::ObjKind::Path);
    const std::vector<int> textOther = textPaths.empty() ? std::vector<int>{} : std::vector<int>{textPaths.front()};
    const bool panelWasVisible = propertiesDock->isVisible();
    if (!panelWasVisible) {
        panelAction->trigger();
        settle(100);
    }
    runSelectionSequence(window, propertiesDock, objectsDock, textIds, textOther,
                         QStringLiteral("text"));
    CHECK(panel->hasSelection());
    CHECK(panel->summaryText().contains(QStringLiteral("Text")));
    runFullSelectionMatrix(window, propertiesDock, objectsDock, textIds, textOther,
                           QStringLiteral("text"));
    propertiesDock->show();
    propertiesDock->raise();
    settle(120);

    // --- failed open: the current document and its selection stay intact ----
    {
        CHECK(waitFor([&] { return !window.engineBusyForTest(); }, 30000));
        window.selectObjectIdsForTest({textIds.front()});
        settle(60);
        CHECK(panel->hasSelection());
        const QString summaryBefore = panel->summaryText();
        const QString titleBefore = window.windowTitle();
        // A failed open returns through a modal warning; close it from the timer.
        QTimer::singleShot(40, [] {
            for (QWidget* w : QApplication::topLevelWidgets()) {
                if (auto* box = qobject_cast<QMessageBox*>(w)) box->close();
            }
        });
        window.openPath(kFixtureDir + QStringLiteral("/oe1a_does_not_exist.pdf"));
        settle(80);
        CHECK(panel->hasSelection());
        CHECK(panel->summaryText() == summaryBefore);
        CHECK(window.windowTitle() == titleBefore);
        CHECK(propertiesDock->isVisible());  // a failure never hides a user-opened dock
    }

    // --- Before/After preview invalidates the selection data ---------------
    {
        CHECK_MSG(openAndWait(window, kSpotFixture), "spot fixture did not open/scan");
        settle(150);
        const std::vector<int> spotIds = idsOfKind(window, pdffix::ObjKind::Path);
        CHECK(!spotIds.empty());
        window.selectObjectIdsForTest(spotIds);
        settle(60);
        CHECK(panel->hasSelection());
        saveWidget(view, QStringLiteral("preview_before_selection.png"));

        auto* convertSpots = window.findChild<QAction*>(QStringLiteral("actionConvertSpots"));
        auto* afterAction = window.findChild<QAction*>(QStringLiteral("actionAfter"));
        auto* beforeAction = window.findChild<QAction*>(QStringLiteral("actionBefore"));
        CHECK(convertSpots && afterAction && beforeAction);
        convertSpots->trigger();
        CHECK(waitFor([&] { return afterAction->isEnabled(); }, 30000));
        afterAction->trigger();
        CHECK(waitFor([&] { return window.windowTitle().contains(QStringLiteral("PREVIEW")); }, 60000));
        // The title changes before the page re-renders; the finished render resets the selection.
        CHECK(waitFor([&] { return !window.engineBusyForTest(); }, 30000));
        settle(250);
        saveWidget(view, QStringLiteral("preview_after.png"));
        beforeAction->trigger();
        CHECK(waitFor(
            [&] { return !window.windowTitle().contains(QStringLiteral("PREVIEW")); }, 30000));
        CHECK(waitFor([&] { return !window.engineBusyForTest(); }, 30000));
        settle(250);

        // The preview is loaded and the original is showing. Switching views
        // must clear the old summary synchronously, before any async rescan.
        window.selectObjectIdsForTest(spotIds);
        settle(80);
        CHECK(panel->hasSelection());
        const QString originalSummary = panel->summaryText();
        window.setPreviewViewForTest(true);
        CHECK(!panel->hasSelection());
        CHECK(panel->summaryText() != originalSummary);
        CHECK(waitFor([&] { return !window.engineBusyForTest(); }, 30000));
        settle(300);
        window.selectObjectIdsForTest(spotIds);
        settle(80);
        window.setPreviewViewForTest(false);
        CHECK(!panel->hasSelection());
        CHECK(waitFor([&] { return !window.engineBusyForTest(); }, 30000));
        settle(250);
    }

    // --- floating layout persistence and Focus snapshot restore ------------
    {
        CHECK(waitFor([&] { return !window.engineBusyForTest(); }, 30000));
        window.selectObjectIdsForTest(idsOfKind(window, pdffix::ObjKind::Path));
        CHECK(panel->hasSelection());
        window.workspaceManager()->applyPreset(WorkspacePreset::Default);
        settle(120);
        propertiesDock->setFloating(true);
        propertiesDock->show();
        propertiesDock->raise();
        settle(100);
        CHECK(propertiesDock->isFloating());
        saveWidget(&window, QStringLiteral("properties_floating.png"));
        saveWidget(propertiesDock, QStringLiteral("properties_floating_dock.png"));
        CHECK(window.workspaceManager()->saveCurrentLayout());

        window.workspaceManager()->applyPreset(WorkspacePreset::Default);
        settle(100);
        CHECK(propertiesDock->isHidden());
        CHECK(window.workspaceManager()->restorePersisted());
        settle(120);
        CHECK(propertiesDock->isVisible());
        CHECK(propertiesDock->widget() == panel);

        propertiesDock->setFloating(false);
        window.addDockWidget(Qt::LeftDockWidgetArea, propertiesDock);
        settle(80);

        // Missing/legacy workspace state: safe Default fallback, Properties hidden.
        QSettings().remove(QString::fromLatin1(WorkspaceManager::kStateV3Key));
        QSettings().remove(QString::fromLatin1(WorkspaceManager::kSchemaVersionKey));
        QString restoreError;
        CHECK(!window.workspaceManager()->restorePersisted(&restoreError));
        settle(120);
        CHECK(propertiesDock->isHidden());
        CHECK(window.workspaceManager()->activePreset() == WorkspacePreset::Default);
        CHECK(window.workspaceManager()->docks().size() == 8);

        // Focus snapshot with Properties visible restores it exactly.
        panelAction->trigger();
        settle(100);
        CHECK(propertiesDock->isVisible());
        window.workspaceManager()->applyPreset(WorkspacePreset::Focus);
        settle(100);
        CHECK(propertiesDock->isHidden());
        CHECK(window.workspaceManager()->restorePrevious());
        settle(100);
        CHECK(propertiesDock->isVisible());
    }

    // A fresh window still hides Properties by default.
    {
        QSettings().clear();
        window.workspaceManager()->resetLayout();
        settle(80);
        CHECK(propertiesDock->isHidden());
    }

    std::puts("OE-1A offscreen Properties panel tests passed; "
              "screenshots are synthetic automated UI captures, not real-desktop/DPI/AT qualification");
    return 0;
}
