#include "ObjectProperties.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include <utility>

namespace pdffix {
namespace {
template <typename T, typename Equal>
void merge(Property<T>& dst, Property<T> next, Equal equal) {
    if (dst.state == PropertyState::Mixed) return;
    if (dst.state == next.state) {
        if (dst.state == PropertyState::Known && !equal(dst.value, next.value))
            dst.state = PropertyState::Mixed;
    } else if (dst.state == PropertyState::NotApplicable &&
               next.state == PropertyState::NotApplicable) {
        return;
    } else if (dst.state == PropertyState::Unknown || next.state == PropertyState::Unknown) {
        dst.state = PropertyState::Unknown; // never turn an unknown into a known value
    } else dst.state = PropertyState::Mixed;
}
template <typename T> Property<T> known(T v) { return {PropertyState::Known, std::move(v)}; }
template <typename T> Property<T> missing() { return {PropertyState::NotApplicable, {}}; }
bool colorEqual(const ObjColor& a, const ObjColor& b) {
    return a.present == b.present && a.kind == b.kind && a.csName == b.csName &&
           a.colorants == b.colorants && a.comps == b.comps;
}
bool numberEqual(float a, float b) { return std::fabs(a - b) < 0.0001f; }
}

bool summarizeObjectProperties(const PageObjects& page, const PropertyContext& current,
                               const PropertySelection& selection, ObjectPropertySummary* out) {
    if (!out) return false;
    *out = {};
    if (!current.documentGeneration || !current.scannerRevision ||
        !(selection.context == current) || page.pageIndex != current.pageIndex ||
        page.truncated || selection.ids.empty()) return false;
    std::set<int> unique;
    for (int id : selection.ids)
        if (id < 0 || id >= static_cast<int>(page.objects.size()) ||
            page.objects[static_cast<size_t>(id)].id != id ||
            !unique.insert(id).second) return false;

    ObjectPropertySummary result;
    result.context = current;
    result.count = static_cast<int>(selection.ids.size());
    result.selectionBounds = result.count > 1;
    bool first = true;
    for (int id : selection.ids) {
        const auto& o = page.objects[static_cast<size_t>(id)];
        if (first) {
            result.x0 = o.x0; result.y0 = o.y0;
            result.x1 = o.x1; result.y1 = o.y1;
        } else {
            result.x0 = std::min(result.x0, o.x0);
            result.y0 = std::min(result.y0, o.y0);
            result.x1 = std::max(result.x1, o.x1);
            result.y1 = std::max(result.y1, o.y1);
        }
        if (std::find(result.types.begin(), result.types.end(), o.kind) == result.types.end())
            result.types.push_back(o.kind);

        Property<ObjColor> fill = o.fill.present ? known(o.fill) :
            (o.kind == ObjKind::Shading ? Property<ObjColor>{} : missing<ObjColor>());
        Property<ObjColor> stroke = o.stroke.present ? known(o.stroke) : missing<ObjColor>();
        Property<float> width = o.stroke.present ? known(o.strokeWidthPt) : missing<float>();
        Property<float> alpha = std::isfinite(o.alpha) && o.alpha >= 0 && o.alpha <= 1
            ? known(o.alpha) : Property<float>{};
        Property<bool> fillOp = o.fill.present
            ? (o.fillOverprintKnown ? known(o.fillOverprint) : Property<bool>{})
            : (o.kind == ObjKind::Shading ? Property<bool>{} : missing<bool>());
        Property<bool> strokeOp = o.stroke.present
            ? (o.strokeOverprintKnown ? known(o.strokeOverprint) : Property<bool>{})
            : missing<bool>();
        Property<int> opm = o.opmKnown && (o.opm == 0 || o.opm == 1)
            ? known(o.opm) : Property<int>{};
        const bool image = o.kind == ObjKind::Image || o.kind == ObjKind::ImageMask;
        Property<float> ppiX = image
            ? (std::isfinite(o.imagePpiX) && o.imagePpiX > 0 ? known(o.imagePpiX) : Property<float>{})
            : missing<float>();
        Property<float> ppiY = image
            ? (std::isfinite(o.imagePpiY) && o.imagePpiY > 0 ? known(o.imagePpiY) : Property<float>{})
            : missing<float>();
        Property<std::string> cs = image
            ? (!o.imageColorspace.empty() ? known(o.imageColorspace) : Property<std::string>{})
            : missing<std::string>();
        Property<int> pxW = image
            ? (o.imageWidthPx > 0 ? known(o.imageWidthPx) : Property<int>{})
            : missing<int>();
        Property<int> pxH = image
            ? (o.imageHeightPx > 0 ? known(o.imageHeightPx) : Property<int>{})
            : missing<int>();
        Property<int> bits = image
            ? (o.imageBitsPerComponent > 0 ? known(o.imageBitsPerComponent) : Property<int>{})
            : missing<int>();
        if (first) {
            result.fill = fill; result.stroke = stroke; result.strokeWidthPt = width;
            result.opacity = alpha; result.fillOverprint = fillOp;
            result.strokeOverprint = strokeOp; result.sharedOpm = opm;
            result.imagePpiX = ppiX; result.imagePpiY = ppiY; result.imageColorspace = cs;
            result.imageWidthPx = pxW; result.imageHeightPx = pxH;
            result.imageBitsPerComponent = bits;
            result.blendMode = {}; // scanner does not provide effective blend mode
        } else {
            merge(result.fill, fill, colorEqual);
            merge(result.stroke, stroke, colorEqual);
            merge(result.strokeWidthPt, width, numberEqual);
            merge(result.opacity, alpha, numberEqual);
            merge(result.fillOverprint, fillOp, std::equal_to<bool>{});
            merge(result.strokeOverprint, strokeOp, std::equal_to<bool>{});
            merge(result.sharedOpm, opm, std::equal_to<int>{});
            merge(result.imagePpiX, ppiX, numberEqual);
            merge(result.imagePpiY, ppiY, numberEqual);
            merge(result.imageColorspace, cs, std::equal_to<std::string>{});
            merge(result.imageWidthPx, pxW, std::equal_to<int>{});
            merge(result.imageHeightPx, pxH, std::equal_to<int>{});
            merge(result.imageBitsPerComponent, bits, std::equal_to<int>{});
        }
        first = false;
    }
    *out = std::move(result);
    return true;
}
}
