#include "ObjectProperties.h"
#include "PdfSeparationEngine.h"
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <iostream>
using namespace pdffix;
#define assert(x) do { if (!(x)) { std::cerr << "FAILED line " << __LINE__ << ": " #x "\n"; std::exit(1); } } while (0)
static PageObject path(int id, bool fill, bool stroke) {
    PageObject o; o.id = id; o.kind = ObjKind::Path;
    o.x0 = 10 + id * 10; o.y0 = 20; o.x1 = o.x0 + 5; o.y1 = 40;
    o.fill.present = fill; o.stroke.present = stroke;
    if (fill) { o.fill.kind = ColorSpaceKind::Cmyk; o.fill.comps = {0,0,0,1}; }
    if (stroke) { o.stroke.kind = ColorSpaceKind::Cmyk; o.stroke.comps = {0,0,0,1}; o.strokeWidthPt = 2; }
    o.fillOverprintKnown = fill; o.fillOverprint = true;
    o.strokeOverprintKnown = stroke; o.strokeOverprint = false;
    o.opmKnown = true; o.opm = 1;
    return o;
}
int main() {
    PageObjects page; page.pageIndex = 2;
    PropertyContext ctx{7, 3, 11, 0, 2};
    PropertySelection sel{ctx, {}};
    ObjectPropertySummary s;
    assert(!summarizeObjectProperties(page, ctx, sel, &s));
    page.objects = {path(0,true,false), path(1,false,true), path(2,true,true)};
    sel.ids = {0};
    assert(summarizeObjectProperties(page,ctx,sel,&s) && s.count == 1);
    assert(s.fillOverprint.state == PropertyState::Known && s.fillOverprint.value);
    assert(s.strokeOverprint.state == PropertyState::NotApplicable);
    assert(s.sharedOpm.state == PropertyState::Known && s.sharedOpm.value == 1);
    assert(s.x0 == 10 && s.y1 == 40 && !s.selectionBounds);
    sel.ids = {1};
    assert(summarizeObjectProperties(page,ctx,sel,&s));
    assert(s.fill.state == PropertyState::NotApplicable && s.strokeOverprint.state == PropertyState::Known);
    sel.ids = {2};
    assert(summarizeObjectProperties(page,ctx,sel,&s));
    assert(s.fillOverprint.state == PropertyState::Known && s.strokeOverprint.state == PropertyState::Known);
    sel.ids = {0,1};
    assert(summarizeObjectProperties(page,ctx,sel,&s));
    assert(s.fill.state == PropertyState::Mixed && s.stroke.state == PropertyState::Mixed);
    assert(s.selectionBounds);
    page.objects.push_back(path(3,true,false));
    page.objects[3].kind = ObjKind::Text;
    sel.ids = {3};
    assert(summarizeObjectProperties(page,ctx,sel,&s) && s.types[0] == ObjKind::Text);
    page.objects.push_back(path(4,false,false));
    auto& image = page.objects.back();
    image.kind = ObjKind::Image; image.imagePpiX = 187; image.imagePpiY = 92;
    image.imageColorspace = "DeviceCMYK";
    image.imageWidthPx = 640; image.imageHeightPx = 480; image.imageBitsPerComponent = 8;
    sel.ids = {4};
    assert(summarizeObjectProperties(page,ctx,sel,&s));
    assert(s.imagePpiX.state == PropertyState::Known && s.imagePpiY.value == 92);
    assert(s.imageWidthPx.state == PropertyState::Known && s.imageWidthPx.value == 640);
    assert(s.imageHeightPx.state == PropertyState::Known && s.imageHeightPx.value == 480);
    assert(s.imageBitsPerComponent.state == PropertyState::Known &&
           s.imageBitsPerComponent.value == 8);
    assert(s.fill.state == PropertyState::NotApplicable && s.blendMode.state == PropertyState::Unknown);
    PageObject noPixels = image;
    noPixels.id = 5; noPixels.imageWidthPx = 0; noPixels.imageHeightPx = 0;
    noPixels.imageBitsPerComponent = 0;
    page.objects.push_back(noPixels); sel.ids = {5};
    assert(summarizeObjectProperties(page,ctx,sel,&s));
    assert(s.imagePpiX.state == PropertyState::Known);
    assert(s.imageWidthPx.state == PropertyState::Unknown &&
           s.imageHeightPx.state == PropertyState::Unknown &&
           s.imageBitsPerComponent.state == PropertyState::Unknown);
    PageObject shade; shade.id = 6; shade.kind = ObjKind::Shading;
    page.objects.push_back(shade); sel.ids = {6};
    assert(summarizeObjectProperties(page,ctx,sel,&s));
    assert(s.fill.state == PropertyState::Unknown && s.fillOverprint.state == PropertyState::Unknown);
    sel.ids = {0,2};
    page.objects[2].fill.comps[3] = .6f;
    page.objects[2].fillOverprint = false; page.objects[2].opm = 0;
    assert(summarizeObjectProperties(page,ctx,sel,&s));
    assert(s.selectionBounds && s.x0 == 10 && s.x1 == 35);
    assert(s.fill.state == PropertyState::Mixed && s.fillOverprint.state == PropertyState::Mixed);
    assert(s.sharedOpm.state == PropertyState::Mixed);
    page.objects[2].fillOverprintKnown = false;
    assert(summarizeObjectProperties(page,ctx,sel,&s) && s.fillOverprint.state == PropertyState::Unknown);
    sel.ids = {0,0}; assert(!summarizeObjectProperties(page,ctx,sel,&s) && s.count == 0);
    sel.ids = {0}; sel.context.documentGeneration++; assert(!summarizeObjectProperties(page,ctx,sel,&s));
    sel.context = ctx; sel.context.scannerRevision++; assert(!summarizeObjectProperties(page,ctx,sel,&s));
    sel.context = ctx; sel.context.previewRevision++; assert(!summarizeObjectProperties(page,ctx,sel,&s));
    sel.context = ctx; sel.context.documentVersion++; assert(!summarizeObjectProperties(page,ctx,sel,&s));
    sel.context = ctx; page.pageIndex++; assert(!summarizeObjectProperties(page,ctx,sel,&s));
    page.pageIndex = 2; page.truncated = true; assert(!summarizeObjectProperties(page,ctx,sel,&s));
    page.truncated = false; page.objects[0].id = 99; assert(!summarizeObjectProperties(page,ctx,sel,&s));
    PdfSeparationEngine engine;
    std::string err;
    const std::string fixture = std::string(PDFFIX_TESTDATA_DIR) +
        "/../spikes/evidence/oe1_object_properties/fixtures/oe1_op_rotated.pdf";
    assert(engine.loadDocument(fixture, &err));
    PageObjects actual;
    assert(engine.scanObjects(0, &actual, &err) && !actual.truncated);
    assert(actual.objects.size() == 4); // one f, one S, B -> f + S
    assert(std::abs(actual.pageWidthPt - 400.f) < .01f &&
           std::abs(actual.pageHeightPt - 400.f) < .01f);
    PropertyContext rotated{1,0,1,0,0};
    for (size_t i = 0; i < actual.objects.size(); ++i) {
        PropertySelection selected{rotated, {static_cast<int>(i)}};
        assert(summarizeObjectProperties(actual,rotated,selected,&s));
        assert(s.sharedOpm.state == PropertyState::Known && s.sharedOpm.value == 1);
        if (actual.objects[i].fill.present) {
            assert(s.fillOverprint.state == PropertyState::Known && !s.fillOverprint.value);
            assert(s.strokeOverprint.state == PropertyState::NotApplicable);
        } else {
            assert(s.strokeOverprint.state == PropertyState::Known && s.strokeOverprint.value);
            assert(s.fillOverprint.state == PropertyState::NotApplicable);
        }
        assert(s.x0 >= 0 && s.y0 >= 0);
    }
    PropertySelection perf{rotated, {0,1,2,3}};
    auto begin = std::chrono::steady_clock::now();
    for (int i = 0; i < 10000; ++i)
        assert(summarizeObjectProperties(actual, rotated, perf, &s));
    std::cout << "OE-1 10000 four-object summaries ms="
              << std::chrono::duration<double,std::milli>(
                     std::chrono::steady_clock::now()-begin).count() << "\n";
    PdfSeparationEngine images;
    assert(images.loadDocument(std::string(PDFFIX_TESTDATA_DIR) + "/phase7_images.pdf", &err));
    PageObjects imagePage;
    assert(images.scanObjects(0, &imagePage, &err));
    bool sawImage = false;
    for (size_t i = 0; i < imagePage.objects.size(); ++i)
        if (imagePage.objects[i].kind == ObjKind::Image) {
            PropertyContext imageCtx{2,0,1,0,0};
            PropertySelection selected{imageCtx, {static_cast<int>(i)}};
            assert(summarizeObjectProperties(imagePage,imageCtx,selected,&s));
            assert(s.imagePpiX.state == PropertyState::Known);
            assert(s.imagePpiY.state == PropertyState::Known);
            assert(s.imageColorspace.state == PropertyState::Known);
            assert(s.fill.state == PropertyState::NotApplicable);
            sawImage = true;
            break;
        }
    assert(sawImage);
    std::cout << "OE-1 property aggregation/stale gates passed\n";
}
