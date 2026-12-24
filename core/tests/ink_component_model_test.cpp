#include "InkComponentModel.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace pdffix;
namespace {
PropertyContext ctx{1, 2, 3, 0, 0};
ObjColor color(ObservedSpaceClass kind, std::vector<float> values,
               std::vector<std::string> names = {}, uint64_t identity = 1) {
    ObjColor c; c.present = true; c.comps = std::move(values);
    auto s = std::make_shared<ObservedColorSpace>();
    s->classification = kind; s->identity = identity; s->complete = true;
    s->componentCount = static_cast<int>(c.comps.size());
    s->description = observedSpaceName(kind); s->names = std::move(names);
    c.observedSpace = s;
    // Poison converted values: model must never consume these as ink tints.
    c.hasCmyk = true; for (auto& v : c.cmyk) v = .99f;
    c.hasRgb = true; c.rgb = {1,0,1};
    return c;
}
PageObject object(ObjColor fill) {
    PageObject o; o.fill = std::move(fill); o.fillOverprintKnown = true;
    o.fillOverprint = true; o.opmKnown = true; o.opm = 1; return o;
}
InkSelectionInspection inspect(PageObjects& p, std::vector<int> ids,
                               const InkInspectionInventory& inv = {}, bool all = true) {
    for (size_t i = 0; i < p.objects.size(); ++i) p.objects[i].id = static_cast<int>(i);
    InkSelectionInspection s;
    CHECK(inspectInkComponents(p, ctx, {ctx, ids}, inv, all, &s)); return s;
}
const InkComponent& row(const InkChannelInspection& c, const std::string& name) {
    for (const auto& r : c.components) if (r.name == name) return r;
    std::fprintf(stderr,"missing row %s\n",name.c_str()); std::exit(1);
}
}
int main() {
    PageObjects p; p.pageIndex = 0;
    p.objects = {object(color(ObservedSpaceClass::DeviceCMYK,{1,.25f,0,1}))};
    InkInspectionInventory inv;
    for (int i=0;i<4;++i) inv.inks.push_back({std::vector<std::string>{"Cyan","Magenta","Yellow","Black"}[i],i});
    inv.inks.push_back({"Varnish",-1});
    auto s = inspect(p,{0},inv);
    CHECK(row(s.fill,"Yellow").state == InkValueState::Zero);
    CHECK(row(s.fill,"Varnish").state == InkValueState::Absent);
    CHECK(s.fill.processSum.state == PropertyState::Known && s.fill.processSum.value == 225);
    CHECK(s.fill.overprint.value && s.fill.opm.value == 1);
    CHECK(s.stroke.overprint.state == PropertyState::NotApplicable);
    p.objects[0].fillOverprintKnown = false;
    s = inspect(p,{0},inv);
    CHECK(s.fill.overprint.state == PropertyState::Unknown);
    p.objects[0].fillOverprintKnown = true;
    CHECK(s.fill.components[1].value == .25);
    p.objects.push_back(p.objects[0]);
    s = inspect(p,{0,1},inv);
    CHECK(row(s.fill,"Magenta").state == InkValueState::Known);
    p.objects[1].fill.comps[1] = .5;
    s = inspect(p,{0,1},inv);
    CHECK(row(s.fill,"Magenta").state == InkValueState::Mixed);
    CHECK(s.fill.processSum.state == PropertyState::Mixed);
    p.objects[1].fill.comps[1] = std::numeric_limits<float>::quiet_NaN();
    s = inspect(p,{0,1},inv);
    CHECK(row(s.fill,"Magenta").state == InkValueState::Unknown);
    p.objects[0].fill = color(ObservedSpaceClass::Separation,{0},{"Varnish"},3);
    p.objects.resize(1);
    s = inspect(p,{0},inv);
    CHECK(row(s.fill,"Varnish").state == InkValueState::Zero);
    CHECK(row(s.fill,"Cyan").state == InkValueState::Absent);
    CHECK(s.fill.processSum.state != PropertyState::Known);
    CHECK(s.fill.components.back().value != .99);
    p.objects[0].fill = color(ObservedSpaceClass::Separation,{.25f},{"Cyan"},3);
    s = inspect(p,{0},inv);
    CHECK(row(s.fill,"Cyan").kind == InkComponentKind::Process);
    CHECK(row(s.fill,"Cyan").state == InkValueState::Known);
    CHECK(row(s.fill,"Cyan").value == .25 && row(s.fill,"Cyan").index == 0);
    int cyanRows=0;
    for(const auto& r:s.fill.components) if(r.name=="Cyan") ++cyanRows;
    CHECK(cyanRows==1); // no contradictory inventory-only "Cyan absent"
    CHECK(s.fill.processSum.state == PropertyState::NotApplicable);
    p.objects[0].fill = color(ObservedSpaceClass::DeviceN,{1,.15f,0,0,.25f,1},
                              {"Cyan","Magenta","Yellow","Black","Opaque White","Varnish"});
    s = inspect(p,{0},inv);
    CHECK(s.fill.processSum.state == PropertyState::Known);
    CHECK(s.fill.processSum.value > 114.9 && s.fill.processSum.value < 115.1);
    CHECK(row(s.fill,"Opaque White").index == 4);
    p.objects[0].fill = color(ObservedSpaceClass::DeviceN,{.5f,0},{"cyan","Varnish"});
    s = inspect(p,{0},inv);
    CHECK(row(s.fill,"cyan").kind == InkComponentKind::Named);
    CHECK(s.fill.processSum.state != PropertyState::Known);
    // Distinct definitions with identical names never become a common tint.
    p.objects[0].fill = color(ObservedSpaceClass::Separation,{.5f},{"Varnish"},1);
    p.objects.push_back(object(color(ObservedSpaceClass::Separation,{.5f},{"Varnish"},2)));
    s = inspect(p,{0,1},inv);
    CHECK(s.fill.components.size() >= 2);
    CHECK(row(s.fill,"Varnish").state == InkValueState::Unknown);
    p.objects[1].fill = color(ObservedSpaceClass::Separation,{.5f},{"White"},2);
    s = inspect(p,{0,1},inv);
    CHECK(row(s.fill,"Varnish").state == InkValueState::MixedPresence);
    for (auto special : {"All","None"}) {
        p.objects = {object(color(ObservedSpaceClass::Separation,{1},{special}))};
        s = inspect(p,{0},inv);
        CHECK(row(s.fill,"Cyan").state == InkValueState::Unknown);
        CHECK(row(s.fill,special).kind != InkComponentKind::Named);
    }
    for (auto other : {ObservedSpaceClass::DeviceRGB,ObservedSpaceClass::DeviceGray,
                       ObservedSpaceClass::ICCBased,ObservedSpaceClass::Lab,
                       ObservedSpaceClass::Indexed,ObservedSpaceClass::Unsupported}) {
        p.objects = {object(color(other,{.5f}))};
        s = inspect(p,{0},inv);
        CHECK(!s.fill.components[0].percentage);
        CHECK(s.fill.processSum.state != PropertyState::Known);
        CHECK(row(s.fill,"Cyan").state ==
              (other == ObservedSpaceClass::Unsupported ? InkValueState::Unsupported
                                                         : InkValueState::Unknown));
    }
    for (auto kind : {ObjKind::Image,ObjKind::ImageMask,ObjKind::Shading}) {
        p.objects[0].kind = kind;
        s = inspect(p,{0},inv);
        CHECK(s.fill.applicableCount == 0);
        CHECK(row(s.fill,"Cyan").state == InkValueState::Unsupported);
    }
    p.objects = {object(color(ObservedSpaceClass::DeviceCMYK,{0,0,0,0}))};
    for (auto invalid : {-1.f,1.1f,std::numeric_limits<float>::infinity()}) {
        p.objects[0].fill.comps[0] = invalid;
        s = inspect(p,{0},inv);
        CHECK(row(s.fill,"Cyan").state == InkValueState::Unknown);
        CHECK(s.fill.processSum.state != PropertyState::Known);
    }
    p.objects[0].fill.comps = {0,0};
    s = inspect(p,{0},inv);
    CHECK(s.fill.explanation.find("malformed") != std::string::npos);
    p.objects[0].fill = {};
    s = inspect(p,{0},inv);
    CHECK(row(s.fill,"Cyan").state == InkValueState::Unknown);
    InkSelectionInspection rejected;
    for (int field=0;field<5;++field) {
        auto bad = ctx;
        if (field==0) ++bad.documentGeneration;
        if (field==1) ++bad.previewRevision;
        if (field==2) ++bad.scannerRevision;
        if (field==3) ++bad.pageIndex;
        if (field==4) ++bad.documentVersion;
        CHECK(!inspectInkComponents(p,ctx,{bad,{0}},inv,true,&rejected));
    }
    CHECK(!inspectInkComponents(p,ctx,{ctx,{0,0}},inv,true,&rejected));
    CHECK(!inspectInkComponents(p,ctx,{ctx,{-1}},inv,true,&rejected));
    p.truncated = true;
    CHECK(!inspectInkComponents(p,ctx,{ctx,{0}},inv,true,&rejected));
    p.truncated = false;
    p.objects[0].fill = color(ObservedSpaceClass::DeviceCMYK,{.5f,.25f,0,1});
    auto start = std::chrono::steady_clock::now();
    for(int i=0;i<10000;++i) s=inspect(p,{0},inv);
    auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    std::printf("ink_component_model_test: passed; 10000 single summaries %.2f ms (synthetic only)\n",ms);
    p.objects.resize(1000,p.objects[0]);
    std::vector<int> ids;
    for(int i=0;i<1000;++i) { p.objects[i].id=i;ids.push_back(i); }
    start=std::chrono::steady_clock::now();
    for(int i=0;i<100;++i) {
        CHECK(inspectInkComponents(p,ctx,{ctx,ids},inv,true,&s));
        CHECK(s.fill.processSum.state==PropertyState::Known);
    }
    ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    std::printf("100 summaries of 1000 equal synthetic observations: %.2f ms; %zu bytes ObjColor handle overhead per object\n",
                ms,2*sizeof(std::shared_ptr<const ObservedColorSpace>));
}
