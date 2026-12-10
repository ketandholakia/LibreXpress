#include "ObjectModel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace pdffix {
namespace {

float distanceToSegment(float px, float py, const PointF& a, const PointF& b) {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float len2 = dx * dx + dy * dy;
    float t = 0.f;
    if (len2 > 0.f) {
        t = ((px - a.x) * dx + (py - a.y) * dy) / len2;
        t = std::clamp(t, 0.f, 1.f);
    }
    const float cx = a.x + t * dx;
    const float cy = a.y + t * dy;
    return std::hypot(px - cx, py - cy);
}

/** Smallest distance from the point to any segment of the polylines. */
float distanceToPolys(const std::vector<PolyLine>& polys, float x, float y, bool forceClosed) {
    float best = 1e30f;
    for (const PolyLine& poly : polys) {
        const size_t n = poly.pts.size();
        if (n == 0) continue;
        if (n == 1) {
            best = std::min(best, std::hypot(x - poly.pts[0].x, y - poly.pts[0].y));
            continue;
        }
        for (size_t i = 0; i + 1 < n; ++i) {
            best = std::min(best, distanceToSegment(x, y, poly.pts[i], poly.pts[i + 1]));
        }
        if (poly.closed || forceClosed) {
            best = std::min(best, distanceToSegment(x, y, poly.pts[n - 1], poly.pts[0]));
        }
    }
    return best;
}

/** Point-in-region test; every subpath is implicitly closed, as PDF fills do. */
bool insideFill(const std::vector<PolyLine>& polys, float x, float y, bool evenOdd) {
    int winding = 0;
    int crossings = 0;
    for (const PolyLine& poly : polys) {
        const size_t n = poly.pts.size();
        if (n < 3) continue;
        for (size_t i = 0; i < n; ++i) {
            const PointF& a = poly.pts[i];
            const PointF& b = poly.pts[(i + 1) % n];
            if ((a.y <= y) == (b.y <= y)) continue;  // does not cross the scan line
            const float t = (y - a.y) / (b.y - a.y);
            const float xi = a.x + t * (b.x - a.x);
            if (xi > x) {
                ++crossings;
                winding += (b.y > a.y) ? 1 : -1;
            }
        }
    }
    return evenOdd ? ((crossings & 1) != 0) : (winding != 0);
}

bool objectHit(const PageObject& o, float x, float y, float tol) {
    if (x < o.x0 - tol || x > o.x1 + tol || y < o.y0 - tol || y > o.y1 + tol) return false;

    if (o.kind != ObjKind::Path || o.polys.empty()) {
        return true;  // text, images, shadings and unflattened paths: bounds are the best we have
    }

    if (o.fill.present) {
        if (insideFill(o.polys, x, y, o.evenOdd)) return true;
        if (distanceToPolys(o.polys, x, y, true) <= tol) return true;
    }
    if (o.stroke.present) {
        const float reach = std::max(o.strokeWidthPt * 0.5f, tol);
        if (distanceToPolys(o.polys, x, y, false) <= reach) return true;
    }
    return false;
}

std::string fmtPct(float v01) {
    char buf[32];
    const float pct = v01 * 100.f;
    if (std::fabs(pct - std::round(pct)) < 0.05f) {
        std::snprintf(buf, sizeof(buf), "%.0f", pct);
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f", pct);
    }
    return buf;
}

std::string quoted(const std::string& s) { return "\"" + s + "\""; }

const char* kindName(ObjKind k) {
    switch (k) {
        case ObjKind::Path: return "Path";
        case ObjKind::Text: return "Text";
        case ObjKind::Image: return "Image";
        case ObjKind::ImageMask: return "Image mask";
        case ObjKind::Shading: return "Shading";
    }
    return "Object";
}

std::string colorKey(const ObjColor& c) {
    std::string key = std::to_string(static_cast<int>(c.kind));
    key += '|';
    for (const std::string& name : c.colorants) {
        key += name;
        key += ';';
    }
    key += '|';
    for (float v : c.comps) {
        key += std::to_string(static_cast<long>(std::lround(v * 1000.f)));
        key += ',';
    }
    return key;
}

}  // namespace

bool sameColor(const ObjColor& a, const ObjColor& b, float tol) {
    if (!a.present || !b.present) return false;
    if (a.kind != b.kind) return false;
    if (a.colorants != b.colorants) return false;
    if (a.comps.size() != b.comps.size()) return false;
    const float limit = a.kind == ColorSpaceKind::Lab ? tol * 100.f : tol;
    for (size_t i = 0; i < a.comps.size(); ++i) {
        if (std::fabs(a.comps[i] - b.comps[i]) > limit) return false;
    }
    return true;
}

std::vector<int> hitTestAll(const PageObjects& page, float xPt, float yPt, float tolerancePt) {
    std::vector<int> hits;
    for (size_t i = page.objects.size(); i-- > 0;) {
        if (objectHit(page.objects[i], xPt, yPt, tolerancePt)) {
            hits.push_back(static_cast<int>(i));
        }
    }
    return hits;
}

int hitTest(const PageObjects& page, float xPt, float yPt, float tolerancePt) {
    for (size_t i = page.objects.size(); i-- > 0;) {
        if (objectHit(page.objects[i], xPt, yPt, tolerancePt)) return static_cast<int>(i);
    }
    return -1;
}

std::vector<int> selectSameColor(const PageObjects& page, const PageObject& reference,
                                 ColorRole role, float tol) {
    const ObjColor& wanted = role == ColorRole::Fill ? reference.fill : reference.stroke;
    std::vector<int> ids;
    if (!wanted.present) return ids;
    for (size_t i = 0; i < page.objects.size(); ++i) {
        const PageObject& o = page.objects[i];
        const ObjColor& c = role == ColorRole::Fill ? o.fill : o.stroke;
        if (sameColor(wanted, c, tol)) ids.push_back(static_cast<int>(i));
    }
    return ids;
}

std::vector<ColorUsage> buildColorTable(const PageObjects& page) {
    std::vector<ColorUsage> table;
    std::unordered_map<std::string, size_t> index;

    auto add = [&](const ObjColor& color, int id, bool asFill) {
        if (!color.present) return;
        const std::string key = colorKey(color);
        auto it = index.find(key);
        if (it == index.end()) {
            it = index.emplace(key, table.size()).first;
            ColorUsage usage;
            usage.color = color;
            table.push_back(std::move(usage));
        }
        ColorUsage& usage = table[it->second];
        (asFill ? usage.fillIds : usage.strokeIds).push_back(id);
    };

    for (size_t i = 0; i < page.objects.size(); ++i) {
        const PageObject& o = page.objects[i];
        add(o.fill, static_cast<int>(i), true);
        add(o.stroke, static_cast<int>(i), false);
    }

    std::stable_sort(table.begin(), table.end(),
                     [](const ColorUsage& a, const ColorUsage& b) { return a.total() > b.total(); });
    return table;
}

std::string describeColor(const ObjColor& c) {
    if (!c.present) return "none";

    std::string text;
    switch (c.kind) {
        case ColorSpaceKind::Gray: {
            const float g = c.comps.empty() ? 0.f : c.comps[0];
            text = "Gray K " + fmtPct(1.f - g) + "%";
            break;
        }
        case ColorSpaceKind::Rgb: {
            text = "RGB";
            for (size_t i = 0; i < 3 && i < c.comps.size(); ++i) {
                text += (i == 0 ? " " : "/") + std::to_string(static_cast<int>(std::lround(c.comps[i] * 255.f)));
            }
            break;
        }
        case ColorSpaceKind::Cmyk: {
            text = "CMYK";
            for (size_t i = 0; i < 4 && i < c.comps.size(); ++i) {
                text += (i == 0 ? " " : "/") + fmtPct(c.comps[i]);
            }
            break;
        }
        case ColorSpaceKind::Lab: {
            text = "Lab";
            char buf[64];
            if (c.comps.size() >= 3) {
                std::snprintf(buf, sizeof(buf), " %.1f/%.1f/%.1f", c.comps[0], c.comps[1], c.comps[2]);
                text += buf;
            }
            break;
        }
        case ColorSpaceKind::Indexed:
            text = "Indexed #" + std::to_string(c.comps.empty() ? 0 : static_cast<int>(c.comps[0]));
            break;
        case ColorSpaceKind::Separation: {
            text = "Spot " + quoted(c.colorants.empty() ? c.csName : c.colorants[0]);
            if (!c.comps.empty()) text += " " + fmtPct(c.comps[0]) + "%";
            break;
        }
        case ColorSpaceKind::DeviceN: {
            text = "DeviceN [";
            for (size_t i = 0; i < c.comps.size(); ++i) {
                if (i) text += ", ";
                text += (i < c.colorants.size() ? c.colorants[i] : "?") + std::string(" ") +
                        fmtPct(c.comps[i]) + "%";
            }
            text += "]";
            break;
        }
        default:
            text = c.csName.empty() ? "Other" : c.csName;
            break;
    }

    const bool profiled = !c.csName.empty() && c.csName.rfind("Device", 0) != 0 &&
                          c.kind != ColorSpaceKind::Separation && c.kind != ColorSpaceKind::DeviceN &&
                          c.kind != ColorSpaceKind::Other;
    if (profiled) text += " [" + c.csName + "]";

    if ((c.kind == ColorSpaceKind::Separation || c.kind == ColorSpaceKind::DeviceN) && c.hasCmyk) {
        text += "  (~CMYK";
        for (int i = 0; i < 4; ++i) text += (i == 0 ? " " : "/") + fmtPct(c.cmyk[i]);
        text += ")";
    }
    return text;
}

ObjectDescription describeObjectParts(const PageObject& o) {
    ObjectDescription d;
    d.header = kindName(o.kind);
    if (o.kind == ObjKind::Image || o.kind == ObjKind::ImageMask) {
        if (!o.imageColorspace.empty()) d.header += " " + o.imageColorspace;
        if (o.imageWidthPx > 0) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), " %dx%d px, %.0f ppi", o.imageWidthPx, o.imageHeightPx,
                          std::min(o.imagePpiX, o.imagePpiY));
            d.header += buf;
        }
    }
    if (o.fill.present) d.fill = describeColor(o.fill);
    if (o.stroke.present) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), " (%.2f pt)", o.strokeWidthPt);
        d.stroke = describeColor(o.stroke) + buf;
    }
    d.overprint = o.overprint;
    return d;
}

std::string describeObject(const PageObject& o) {
    const ObjectDescription d = describeObjectParts(o);
    std::string text = d.header;
    if (o.fill.present) text += "  Fill: " + d.fill;
    if (o.stroke.present) text += "  Stroke: " + d.stroke;
    if (d.overprint) text += "  [overprint]";
    return text;
}

}  // namespace pdffix
