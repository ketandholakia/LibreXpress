#include "InkComponentModel.h"
#include "CmykDisplay.h"
#include "ui/widgets/InkComponentInspector.h"
#include "ui/widgets/SegmentedControl.h"
#include "ui/theme/ThemeManager.h"
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLabel>
#include <QScrollBar>
#include <QSettings>
#include <QTreeWidget>
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);} }while(0)
using namespace pdffix;
using namespace librexpress::ui;
namespace {
void settle(int ms=30) { QElapsedTimer t;t.start();while(t.elapsed()<ms) QApplication::processEvents(); }
ObjColor color(ObservedSpaceClass kind, std::vector<float> values,
               std::vector<std::string> names={}) {
    ObjColor c; c.present=true; c.comps=std::move(values);
    auto m=std::make_shared<ObservedColorSpace>();
    m->classification=kind; m->identity=1; m->componentCount=static_cast<int>(c.comps.size());
    m->complete=true; m->names=std::move(names); m->description=observedSpaceName(kind);
    c.observedSpace=m; return c;
}
InkSelectionInspection inspect(std::vector<ObjColor> colors, const InkInspectionInventory& inv) {
    PageObjects page;page.pageIndex=0;
    PropertyContext ctx{1,0,1,0,0}; PropertySelection sel{ctx,{}};
    for(auto& c:colors) {
        PageObject o; o.id=static_cast<int>(page.objects.size()); o.fill=c;
        o.stroke=color(ObservedSpaceClass::DeviceCMYK,{0,0,0,1});
        o.fillOverprintKnown=o.strokeOverprintKnown=o.opmKnown=true;
        o.fillOverprint=true; o.opm=1; page.objects.push_back(o);sel.ids.push_back(o.id);
    }
    InkSelectionInspection out; CHECK(inspectInkComponents(page,ctx,sel,inv,true,&out));return out;
}
}
int main(int argc,char** argv) {
    qputenv("QT_QPA_PLATFORM","offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR"))
        qputenv("QT_QPA_FONTDIR","C:/Windows/Fonts");
#endif
    QApplication app(argc,argv);
    app.setOrganizationName("LibreXpressOE2Test");app.setApplicationName("InkInspector");
    QSettings().clear(); ThemeManager::instance().initialize(&app);
    ThemeManager::instance().setThemeMode(ThemeMode::Light,false);
    const QString evidence=qEnvironmentVariable("LX_OE2_GRAB_DIR");
    if(!evidence.isEmpty())QDir().mkpath(evidence);
    InkComponentInspector w;w.resize(360,780);w.show();settle();
    auto grab=[&](const QString& name) {
        settle();if(!evidence.isEmpty())CHECK(w.grab().save(QDir(evidence).filePath(name+QStringLiteral(".png"))));
    };
    auto* rows=w.findChild<QTreeWidget*>("inkComponentRows");
    auto* all=w.findChild<QCheckBox*>("inkShowAll");
    auto* segments=w.findChild<SegmentedControl*>("inkPaintChannel");
    CHECK(rows && all && segments);
    CHECK(!w.accessibleName().isEmpty() && !all->accessibleName().isEmpty());
    CHECK(segments->segmentCount()==2 && !segments->segmentAccessibleName(0).isEmpty());
    CHECK(rows->editTriggers()==QAbstractItemView::NoEditTriggers);
    CHECK(w.detailsText().contains(QStringLiteral("Select an object")));
    grab("empty_light");
    InkInspectionInventory inv;
    for(int i=0;i<4;++i)inv.inks.push_back({std::vector<std::string>{"Cyan","Magenta","Yellow","Black"}[i],i});
    inv.inks.push_back({"Varnish",-1,true,{1,1,1}});
    inv.inks.push_back({"Opaque White",-1,true,{1,1,1}});
    inv.inks.push_back({"Absent ink",-1,false,{}});
    // Deterministic existing ICC fixture, using production display transform.
    std::string error;
    auto display=CmykDisplayTransform::fromIccFile(std::string(PDFFIX_TESTDATA_DIR)+"/icc/artifex_cmyk_swop.icc",&error);
    CHECK(display);
    auto cmyk=color(ObservedSpaceClass::DeviceCMYK,{1,.15f,0,0});
    auto render=[&](const std::vector<ObjColor>& colors) {
        w.setInspection(inspect(colors,inv),inv,display.get(),300);settle();
    };
    render({cmyk});
    CHECK(rows->topLevelItemCount()==4);
    CHECK(rows->topLevelItem(2)->text(1)==QStringLiteral("0.0%"));
    CHECK(rows->topLevelItem(2)->text(2).contains(QStringLiteral("zero")));
    CHECK(w.detailsText().contains(QStringLiteral("115.0%")));
    grab("devicecmyk_light");
    all->click();settle();
    CHECK(rows->topLevelItemCount()==7);
    CHECK(w.detailsText().contains(QStringLiteral("Absent ink: — (Absent)")));
    CHECK(w.detailsText().contains(QStringLiteral("Current page")));
    grab("zero_vs_absent");
    segments->setFocus();
    QKeyEvent right(QEvent::KeyPress,Qt::Key_Right,Qt::NoModifier);
    QApplication::sendEvent(segments,&right);settle();
    CHECK(segments->currentIndex()==1);
    CHECK(w.detailsText().contains(QStringLiteral("Effective stroke")));
    grab("stroke_mode");
    w.setChannel(0);
    render({color(ObservedSpaceClass::DeviceCMYK,{.9f,.9f,.9f,1})});
    CHECK(w.detailsText().contains(QStringLiteral("Above profile limit")));
    grab("process_sum_warning");
    render({color(ObservedSpaceClass::Separation,{.25f},{"PANTONE 300 C"})});
    CHECK(w.detailsText().contains(QStringLiteral("25.0%")));
    CHECK(!w.detailsText().contains(QStringLiteral("99.0%")));
    grab("separation");
    auto multi=color(ObservedSpaceClass::DeviceN,{.2f,.6f,0},{"Spot A","Spot B","Varnish"});
    render({multi});grab("devicen_multispot");
    auto combined=color(ObservedSpaceClass::DeviceN,{1,.15f,0,0,.25f,1,0},
                       {"Cyan","Magenta","Yellow","Black","PANTONE 300 C","Opaque White","Varnish"});
    render({combined});
    CHECK(w.detailsText().contains(QStringLiteral("115.0%")));
    grab("devicen_process_spot_white_varnish");
    auto mixed=cmyk;mixed.comps[0]=.5f;render({cmyk,mixed});
    CHECK(w.detailsText().contains(QStringLiteral("Mixed")));
    grab("mixed");
    render({color(ObservedSpaceClass::DeviceRGB,{.2f,.3f,.4f})});
    CHECK(w.detailsText().contains(QStringLiteral("process ink tints unavailable")));
    grab("native_rgb_no_ink_inference");
    render({ObjColor{}});
    CHECK(w.detailsText().contains(QStringLiteral("Unknown")));
    grab("unknown_metadata");
    render({color(ObservedSpaceClass::Unsupported,{.5f})});
    grab("unsupported");
    render({color(ObservedSpaceClass::Separation,{1},{std::string(240,'W')+" exact full ink name"})});
    const QString longName=QString::fromStdString(std::string(240,'W')+" exact full ink name");
    const auto longRows=rows->findItems(longName,Qt::MatchExactly,0);
    CHECK(longRows.size()==1 && longRows.front()->toolTip(0).contains(longName));
    for(auto mode:{ThemeMode::Light,ThemeMode::Dark,ThemeMode::System}) {
        ThemeManager::instance().setThemeMode(mode,false);settle();
        render({combined});
        grab(mode==ThemeMode::Dark ? "devicen_dark" : mode==ThemeMode::System ? "devicen_system":"devicen_light");
        for(int width:{260,300,360,400}) {
            w.resize(width,780);settle();
            CHECK(!rows->horizontalScrollBar()->isVisible());
            CHECK(rows->width()<=w.width());
            if(width==260)grab(mode==ThemeMode::Dark ? "narrow_dark":"narrow_light_or_system");
        }
    }
    w.resize(360,780);
    ThemeManager::instance().setThemeMode(ThemeMode::Dark,false);
    w.clear();grab("empty_dark");
    ThemeManager::instance().setThemeMode(ThemeMode::Light,false);
    // Qualified real callbacks, not just synthetic widget snapshots.
    const auto syntheticInventory=inv;
    PdfSeparationEngine engine;
    for(const char* fixture : {"cmyk_fill","spot","multi_spot","process_spot","text","image","image_mask"}) {
        CHECK(engine.loadDocument(std::string(PDFFIX_TESTDATA_DIR)+"/oe2_inks/"+fixture+".pdf",&error));
        PageObjects page; PageSeparation plates;
        CHECK(engine.extractPage(0,800,&plates,&error));
        CHECK(engine.scanObjects(0,&page,&error));
        CHECK(!page.objects.empty());
        inv=inkInventoryFromPage(plates);
        const PropertyContext context{1,0,1,0,0};
        InkSelectionInspection scanned;
        CHECK(inspectInkComponents(page,context,{context,{std::string(fixture)=="spot" ? 1:0}},inv,true,&scanned));
        w.setInspection(scanned,inv,display.get(),300);settle();
        grab(QStringLiteral("scanned_")+QString::fromLatin1(fixture));
        if(std::string(fixture)=="process_spot") {
            ThemeManager::instance().setThemeMode(ThemeMode::Dark,false);
            grab("scanned_process_spot_dark");
            ThemeManager::instance().setThemeMode(ThemeMode::Light,false);
        }
    }
    engine.closeDocument();
    inv=syntheticInventory;
    // Large synthetic cached inventory: no scanner/render task is started.
    for(int i=0;i<1000;++i)inv.inks.push_back({"Technical inventory ink "+std::to_string(i),-1});
    QElapsedTimer timer;timer.start();render({combined});
    std::printf("OE-2 UI 1007-entry synthetic inventory refresh: %lld ms\n",timer.elapsed());
    CHECK(rows->topLevelItemCount()>=1007);
    grab("large_inventory");
    for(int i=0;i<100;++i) { w.setChannel(i%2);w.setShowAll(i%3==0); }
    CHECK(!rows->horizontalScrollBar()->isVisible());
    w.hide();w.setInspection(inspect({combined},inv),inv,display.get(),300);
    CHECK(w.isHidden());w.setChannel(0);w.show();settle();
    CHECK(w.detailsText().contains(QStringLiteral("DeviceN")));
    w.clear();CHECK(rows->topLevelItemCount()==0);
    std::puts("OE-2 inspector UI passed; captures are automated offscreen, not desktop/DPI/AT qualification");
}
