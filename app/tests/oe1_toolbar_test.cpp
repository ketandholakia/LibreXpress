#include "MainWindow.h"
#include "PageView.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/ObjectPropertiesBar.h"
#include "ui/workspace/WorkspaceManager.h"
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QLabel>
#include <QSettings>
#include <QSpinBox>
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x); std::exit(1); } } while(0)
using namespace librexpress::ui;
static void settle(int ms = 500) {
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 30);
}
int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreXpressOE1Test");
    QApplication::setApplicationName("LibreXpressOE1Test");
    QSettings().clear();
    ThemeManager::instance().initialize(&app);
    ObjectPropertiesBar bar;
    bar.resize(970, 82); bar.show(); settle(40);
    bar.clear(); CHECK(!bar.isVisible());
    pdffix::ObjectPropertySummary s;
    s.count = 1; s.x0 = 10; s.y0 = 20; s.x1 = 40; s.y1 = 55;
    s.types = {pdffix::ObjKind::Path};
    s.fill.state = pdffix::PropertyState::Known;
    s.fill.value.present = true; s.fill.value.kind = pdffix::ColorSpaceKind::Cmyk;
    s.fill.value.comps = {0,0,0,1};
    s.stroke.state = pdffix::PropertyState::NotApplicable;
    s.strokeWidthPt.state = pdffix::PropertyState::NotApplicable;
    s.fillOverprint = {pdffix::PropertyState::Known, false};
    s.strokeOverprint.state = pdffix::PropertyState::NotApplicable;
    s.sharedOpm = {pdffix::PropertyState::Known, 1};
    bar.setSummary(s, nullptr); settle(50);
    CHECK(bar.isVisible() && bar.summaryText().contains("Path"));
    CHECK(bar.detailText().contains("Fill OP Off") && bar.detailText().contains("OPM 1"));
    const QString out = qEnvironmentVariable("LX_OE1_GRAB_DIR");
    auto save = [&](const QString& title) {
        if (!out.isEmpty()) CHECK(bar.grab().save(QDir(out).filePath(title + ".png")));
    };
    save("light_vector");
    s.types = {pdffix::ObjKind::Text};
    bar.setSummary(s,nullptr); settle(20); save("light_text");
    s.types = {pdffix::ObjKind::Image};
    s.fill.state = pdffix::PropertyState::NotApplicable;
    s.fillOverprint.state = pdffix::PropertyState::NotApplicable;
    s.imagePpiX = {pdffix::PropertyState::Known, 180};
    s.imagePpiY = {pdffix::PropertyState::Known, 160};
    s.imageColorspace = {pdffix::PropertyState::Known, "DeviceCMYK"};
    bar.setSummary(s,nullptr); settle(20); save("light_image");
    s.count = 2; s.types = {pdffix::ObjKind::Path, pdffix::ObjKind::Image};
    s.selectionBounds = true; s.fill.state = pdffix::PropertyState::Mixed;
    s.fillOverprint.state = pdffix::PropertyState::Unknown;
    s.sharedOpm.state = pdffix::PropertyState::Mixed;
    s.imagePpiX.state = pdffix::PropertyState::Mixed;
    s.imagePpiY.state = pdffix::PropertyState::Mixed;
    s.imageColorspace.state = pdffix::PropertyState::Mixed;
    bar.setSummary(s,nullptr); settle(20); save("light_mixed");
    CHECK(bar.summaryText().contains("Selection bounds"));
    CHECK(bar.detailText().contains("Unknown") && bar.detailText().contains("Mixed"));
    bar.resize(490, 96); settle(40);
    CHECK(bar.isCompact()); save("light_narrow");
    auto* units = bar.findChild<QComboBox*>("oe1Units");
    CHECK(units && !units->accessibleName().isEmpty());
    units->setCurrentIndex(1); CHECK(bar.summaryText().contains("X 10.00"));
    ThemeManager::instance().setThemeMode(ThemeMode::Dark);
    settle(50); CHECK(bar.isVisible() && bar.summaryText().contains("2 selected"));
    bar.resize(970, 82); units->setCurrentIndex(0); settle(20);
    s.count = 1; s.types = {pdffix::ObjKind::Path}; s.selectionBounds = false;
    s.fill.state = pdffix::PropertyState::Known;
    s.fillOverprint = {pdffix::PropertyState::Known, false};
    s.imagePpiX.state = pdffix::PropertyState::NotApplicable;
    s.imagePpiY.state = pdffix::PropertyState::NotApplicable;
    s.imageColorspace.state = pdffix::PropertyState::NotApplicable;
    bar.setSummary(s,nullptr); settle(20); save("dark_vector");
    s.types = {pdffix::ObjKind::Text}; bar.setSummary(s,nullptr); settle(20); save("dark_text");
    s.types = {pdffix::ObjKind::Image};
    s.fill.state = pdffix::PropertyState::NotApplicable;
    s.fillOverprint.state = pdffix::PropertyState::NotApplicable;
    s.imagePpiX = {pdffix::PropertyState::Known, 180};
    s.imagePpiY = {pdffix::PropertyState::Known, 160};
    s.imageColorspace = {pdffix::PropertyState::Known, "DeviceCMYK"};
    bar.setSummary(s,nullptr); settle(20); save("dark_image");
    s.count = 2; s.types = {pdffix::ObjKind::Path,pdffix::ObjKind::Image};
    s.selectionBounds = true;
    s.fill.state = pdffix::PropertyState::Mixed;
    s.fillOverprint.state = pdffix::PropertyState::Unknown;
    s.imagePpiX.state = pdffix::PropertyState::Mixed;
    s.imagePpiY.state = pdffix::PropertyState::Mixed;
    s.imageColorspace.state = pdffix::PropertyState::Mixed;
    bar.setSummary(s,nullptr); settle(20); save("dark_mixed");
    ThemeManager::instance().setThemeMode(ThemeMode::System);
    settle(50); CHECK(bar.isVisible());
    QElapsedTimer updates; updates.start();
    for (int i = 0; i < 100; ++i) bar.setSummary(s, nullptr);
    std::printf("OE-1 100 toolbar updates ms=%lld\n",
                static_cast<long long>(updates.elapsed()));

    MainWindow window;
    window.resize(1300, 860); window.show();
    CHECK(!window.objectPropertiesBarForTest()->isVisible());
    const QString fixture = QStringLiteral(PDFFIX_TESTDATA_DIR) +
        "/../spikes/evidence/oe1_object_properties/fixtures/oe1_op_rotated.pdf";
    window.openPath(fixture);
    for (int i = 0; i < 120 && !window.pageViewForTest()->hasImage(); ++i) settle(30);
    CHECK(window.pageViewForTest()->hasImage());
    CHECK(window.imagesPanelForTest() != nullptr);
    window.pageViewForTest()->setHoverCardRequireAltKey(true);
    CHECK(window.pageViewForTest()->hoverCardRequireAltKey());
    // The toolbar belongs to the central widget and cannot obscure PageView.
    CHECK(window.objectPropertiesBarForTest()->parentWidget() == window.centralWidget());
    pdffix::PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(fixture.toUtf8().toStdString(), &error));
    pdffix::PageObjects objects;
    CHECK(engine.scanObjects(0, &objects, &error) && !objects.objects.empty());
    auto* raster = window.findChild<QComboBox*>("rasterWidth");
    CHECK(raster && objects.pageWidthPt > 0);
    const auto& first = objects.objects.front();
    const double pxPerPt = double(raster->currentData().toInt()) / objects.pageWidthPt;
    const QPointF point((first.x0 + first.x1) * .5 * pxPerPt,
                        (first.y0 + first.y1) * .5 * pxPerPt);
    CHECK(QMetaObject::invokeMethod(&window, "onClickedPoint", Qt::DirectConnection,
                                    Q_ARG(QPointF, point), Q_ARG(Qt::KeyboardModifiers, Qt::KeyboardModifiers{})));
    CHECK(window.selectedCountForTest() == 1);
    CHECK(window.objectPropertiesBarForTest()->isVisible());
    settle(50);
    CHECK(window.pageViewForTest()->geometry().top() >=
          window.objectPropertiesBarForTest()->geometry().bottom());
    if (!out.isEmpty())
        CHECK(window.objectPropertiesBarForTest()->grab().save(QDir(out).filePath("actual_rotated_vector_light.png")));
    const QString beforeHover = window.objectPropertiesBarForTest()->summaryText();
    window.workspaceManager()->applyPreset(WorkspacePreset::Focus);
    settle(80);
    CHECK(window.workspaceManager()->inFocusMode());
    CHECK(window.objectPropertiesBarForTest()->isVisible());
    CHECK(window.workspaceManager()->restorePrevious());
    ThemeManager::instance().setThemeMode(ThemeMode::Dark);
    settle(40);
    if (!out.isEmpty())
        CHECK(window.objectPropertiesBarForTest()->grab().save(QDir(out).filePath("actual_rotated_vector_dark.png")));
    ThemeManager::instance().setThemeMode(ThemeMode::Light);
    settle(50);
    CHECK(window.objectPropertiesBarForTest()->isVisible());
    // Hover cannot alter the persistent selection summary.
    QMetaObject::invokeMethod(&window, "onHoverPoint", Qt::DirectConnection,
                              Q_ARG(QPointF, QPointF(-1,-1)));
    CHECK(window.objectPropertiesBarForTest()->summaryText() == beforeHover);
    QMetaObject::invokeMethod(&window, "clearSelection", Qt::DirectConnection);
    CHECK(!window.objectPropertiesBarForTest()->isVisible());
    QMetaObject::invokeMethod(&window, "onHoverPoint", Qt::DirectConnection,
                              Q_ARG(QPointF, point));
    CHECK(!window.objectPropertiesBarForTest()->isVisible());
    window.openPath(QStringLiteral(PDFFIX_TESTDATA_DIR) + "/phase7_images.pdf");
    for (int i = 0; i < 160 && window.currentPageIndexForTest() != 0; ++i) settle(20);
    auto* pageSpin = window.findChild<QSpinBox*>("pageSpin");
    CHECK(pageSpin && pageSpin->maximum() > 1);
    pageSpin->setValue(2);
    CHECK(!window.objectPropertiesBarForTest()->isVisible());
    for (int i = 0; i < 160 && window.currentPageIndexForTest() != 1; ++i) settle(20);
    CHECK(window.currentPageIndexForTest() == 1);
    CHECK(!window.objectPropertiesBarForTest()->isVisible());
    std::puts("OE-1 offscreen toolbar tests passed; screenshots are synthetic automated UI captures");
}
