#include "InkComponentModel.h"
#include "ImageInspection.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(0)
using namespace pdffix;
namespace {
const std::string root = std::string(PDFFIX_TESTDATA_DIR)+"/oe2_inks/";
bool near(float a, float b) { return std::fabs(a-b)<.00001f; }
PageObjects scan(PdfSeparationEngine& engine, const char* name) {
    std::string error; CHECK(engine.loadDocument(root+name+".pdf",&error));
    PageObjects p; CHECK(engine.scanObjects(0,&p,&error)); CHECK(!p.truncated); return p;
}
void cmyk(const ObjColor& c, std::initializer_list<float> expected) {
    CHECK(c.observedSpace);
    CHECK(c.observedSpace->classification == ObservedSpaceClass::DeviceCMYK);
    CHECK(c.comps.size()==expected.size());
    int i=0; for(float v:expected) CHECK(near(c.comps[i++],v));
}
}
int main() {
    if(!PdfSeparationEngine::isMupdfLinked()) { std::puts("MuPDF unavailable"); return 0; }
    CHECK(std::string(PdfSeparationEngine::mupdfVersion())=="1.28.7");
    PdfSeparationEngine e;
    auto p=scan(e,"cmyk_fill"); CHECK(p.objects.size()==1);
    cmyk(p.objects[0].fill,{1,.15f,0,.25f});
    p=scan(e,"zero_process"); cmyk(p.objects[0].fill,{0,0,0,0});
    p=scan(e,"rich_black"); cmyk(p.objects[0].fill,{.6f,.4f,.4f,1});
    p=scan(e,"above_limit"); cmyk(p.objects[0].fill,{.9f,.9f,.9f,1});
    p=scan(e,"cmyk_stroke"); CHECK(p.objects.size()==1);
    cmyk(p.objects[0].stroke,{.1f,.2f,.3f,.4f});
    CHECK(!p.objects[0].fill.present);
    p=scan(e,"combined"); CHECK(p.objects.size()==2);
    cmyk(p.objects[0].fill,{1,0,0,0}); cmyk(p.objects[1].stroke,{0,1,0,0});
    p=scan(e,"spot"); CHECK(p.objects.size()==3);
    for(int i=0;i<3;++i) {
        const auto& c=p.objects[i].fill;
        CHECK(c.observedSpace && c.observedSpace->names==std::vector<std::string>{"PANTONE 300 C"});
        CHECK(c.observedSpace->classification==ObservedSpaceClass::Separation);
        CHECK(near(c.comps[0],i==0 ? 0:i==1 ? .25f:1));
        CHECK(c.observedSpace==p.objects[0].fill.observedSpace);
    }
    // Metadata survives engine close/destruction; there are no borrowed pointers.
    auto owned=p.objects[1].fill.observedSpace;
    e.closeDocument(); CHECK(owned->names[0]=="PANTONE 300 C");
    p=scan(e,"spot_process_cyan");
    PropertyContext processContext{1,0,1,0,0};
    InkInspectionInventory processInventory;
    processInventory.inks.push_back({"Cyan",0});
    InkSelectionInspection processInspection;
    CHECK(inspectInkComponents(p,processContext,{processContext,{1}},processInventory,true,&processInspection));
    CHECK(processInspection.fill.components.size()==1);
    CHECK(processInspection.fill.components[0].processIndex==0);
    CHECK(processInspection.fill.components[0].state==InkValueState::Known);
    CHECK(near(static_cast<float>(processInspection.fill.components[0].value),.25f));
    CHECK(processInspection.fill.processSum.state==PropertyState::NotApplicable);
    p=scan(e,"long_name");
    CHECK(p.objects[0].fill.observedSpace->names[0].size()>200);
    CHECK(p.objects[0].fill.observedSpace->names[0].find("# slash /")!=std::string::npos);
    CHECK(p.objects[0].fill.colorants[0].size()<=63); // legacy remains unchanged
    p=scan(e,"process_spot"); CHECK(p.objects.size()==1);
    const std::vector<std::string> names={"Cyan","Magenta","Yellow","Black","PANTONE 300 C","Opaque White","Varnish","DIE-LINE"};
    const std::vector<float> values={1,.15f,0,0,.25f,1,0,1};
    CHECK(p.objects[0].fill.observedSpace->names==names);
    CHECK(p.objects[0].fill.comps.size()==values.size());
    for(size_t i=0;i<values.size();++i) CHECK(near(values[i],p.objects[0].fill.comps[i]));
    PropertyContext ctx{1,0,1,0,0};
    InkSelectionInspection inspection;
    CHECK(inspectInkComponents(p,ctx,{ctx,{0}},{},true,&inspection));
    CHECK(inspection.fill.processSum.state==PropertyState::Known);
    CHECK(std::fabs(inspection.fill.processSum.value-115)<.001);
    p=scan(e,"nchannel");
    CHECK(p.objects[0].fill.observedSpace->classification==ObservedSpaceClass::DeviceN);
    p=scan(e,"similar_names");
    CHECK(p.objects[0].fill.observedSpace->names==std::vector<std::string>({"Spot","spot","SPOT"}));
    p=scan(e,"overprint"); CHECK(p.objects.size()==4);
    CHECK(p.objects[0].fillOverprintKnown && !p.objects[0].fillOverprint && p.objects[0].opm==0);
    CHECK(p.objects[1].strokeOverprintKnown && p.objects[1].strokeOverprint && p.objects[1].opm==0);
    CHECK(p.objects[2].fillOverprint && p.objects[2].opm==1);
    CHECK(!p.objects[3].strokeOverprint && p.objects[3].opm==1);
    p=scan(e,"nested_state"); CHECK(p.objects.size()==2);
    cmyk(p.objects[0].fill,{.5f,.6f,.7f,.8f});
    cmyk(p.objects[1].fill,{.1f,.2f,.3f,.4f});
    p=scan(e,"equal_selection");
    CHECK(inspectInkComponents(p,ctx,{ctx,{0,1}},{},false,&inspection));
    CHECK(inspection.fill.components[0].state==InkValueState::Known);
    p=scan(e,"mixed_selection");
    CHECK(inspectInkComponents(p,ctx,{ctx,{0,1}},{},false,&inspection));
    CHECK(inspection.fill.components[0].state==InkValueState::Mixed);
    p=scan(e,"incompatible");
    CHECK(inspectInkComponents(p,ctx,{ctx,{0,1}},{},false,&inspection));
    CHECK(inspection.fill.mixedSpaces);
    for(auto name:{"image","image_mask","shading"}) {
        p=scan(e,name); CHECK(!p.objects.empty());
        CHECK(inspectInkComponents(p,ctx,{ctx,{0}},{},false,&inspection));
        CHECK(inspection.fill.applicableCount==0);
    }
    p=scan(e,"gray");
    CHECK(inspectInkComponents(p,ctx,{ctx,{0}},{},false,&inspection));
    CHECK(inspection.fill.processSum.state!=PropertyState::Known);
    CHECK(!inspection.fill.components[0].percentage);

    double totalMs=0; size_t observed=0, metadataBytes=0; int cases=0;
    for(const auto& entry:std::filesystem::directory_iterator(root)) {
        if(entry.path().extension()!=".pdf") continue;
        std::string error; CHECK(e.loadDocument(entry.path().string(),&error));
        auto start=std::chrono::steady_clock::now();
        PageObjects first, second;
        const bool ok=e.scanObjects(0,&first,&error);
        totalMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        if(!ok) {
            CHECK(entry.path().stem().string().find("bad_")==0);
            std::printf("%s: rejected by interpreter: %s\n",entry.path().filename().string().c_str(),error.c_str());
            continue;
        }
        CHECK(e.scanObjects(0,&second,&error));
        CHECK(first.objects.size()==second.objects.size());
        std::set<const ObservedColorSpace*> spaces;
        for(size_t i=0;i<first.objects.size();++i) {
            const auto& a=first.objects[i]; const auto& b=second.objects[i];
            CHECK(a.id==b.id && a.kind==b.kind && a.x0==b.x0 && a.y0==b.y0 && a.x1==b.x1 && a.y1==b.y1);
            CHECK(a.fill.comps==b.fill.comps && a.stroke.comps==b.stroke.comps);
            for(const auto* c:{&a.fill,&a.stroke}) if(c->observedSpace) {
                spaces.insert(c->observedSpace.get());
                const auto& copy = c==&a.fill ? b.fill : b.stroke;
                CHECK(copy.observedSpace && copy.observedSpace->names==c->observedSpace->names);
            }
        }
        size_t bytes=first.objects.size()*2*sizeof(std::shared_ptr<const ObservedColorSpace>);
        for(const auto* s:spaces) {
            bytes+=sizeof(*s)+s->description.capacity()+1;
            bytes+=s->names.capacity()*sizeof(std::string);
            for(const auto& n:s->names) bytes+=n.capacity()+1;
        }
        metadataBytes+=bytes; observed+=first.objects.size(); ++cases;
    }
    std::printf("MuPDF %s: %d fixture scans repeated; %zu observations; %.3f ms total first scans; "
                "%zu bytes estimated incremental owned snapshot metadata (not allocator peak)\n",
                e.mupdfVersion(),cases,observed,totalMs,metadataBytes);
}
