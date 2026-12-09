// ScanSerialize: explicit, field-by-field canonical text of a PageObjects result (Phase 7.2 equivalence gate).
//
// Never compares raw struct memory: every field the production scanner fills is written by name, floats with
// "%.9g" (round-trips an IEEE float exactly), so two results serialize identically iff every field is equal.
// Polylines are written point by point. Pointer values and padding never enter the text.
#pragma once

#include <cstdio>
#include <string>

#include "ObjectModel.h"

namespace pdffix::testser {

inline void putF(std::string* s, float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.9g", static_cast<double>(v));
    *s += b;
}

inline void putI(std::string* s, long long v) { *s += std::to_string(v); }

inline void putColor(std::string* s, const char* tag, const ObjColor& c) {
    *s += tag;
    *s += '{';
    if (!c.present) {
        *s += "-}";
        return;
    }
    putI(s, static_cast<int>(c.kind));
    *s += "|";
    *s += c.csName;
    *s += "|";
    for (const auto& n : c.colorants) { *s += n; *s += ','; }
    *s += "|";
    for (float v : c.comps) { putF(s, v); *s += ','; }
    *s += "|cmyk";
    putI(s, c.hasCmyk);
    for (float v : c.cmyk) { *s += ','; putF(s, v); }
    *s += "|rgb";
    putI(s, c.hasRgb);
    *s += ',';
    putF(s, c.rgb.r);
    *s += ',';
    putF(s, c.rgb.g);
    *s += ',';
    putF(s, c.rgb.b);
    *s += '}';
}

/** One object: every PageObject field. */
inline std::string serializeObject(const PageObject& o) {
    std::string s;
    s += "id=";
    putI(&s, o.id);
    s += " kind=";
    putI(&s, static_cast<int>(o.kind));
    putColor(&s, " fill", o.fill);
    putColor(&s, " stroke", o.stroke);
    s += " sw=";
    putF(&s, o.strokeWidthPt);
    s += " a=";
    putF(&s, o.alpha);
    s += " op=";
    putI(&s, o.overprint);
    s += " fs=";
    putF(&s, o.fontSizePt);
    s += " t3=";
    putI(&s, o.type3Font);
    s += " b=";
    putF(&s, o.x0); s += ',';
    putF(&s, o.y0); s += ',';
    putF(&s, o.x1); s += ',';
    putF(&s, o.y1);
    s += " eo=";
    putI(&s, o.evenOdd);
    s += " polys=";
    putI(&s, static_cast<long long>(o.polys.size()));
    for (const PolyLine& p : o.polys) {
        s += '[';
        putI(&s, p.closed);
        for (const PointF& pt : p.pts) {
            s += ';';
            putF(&s, pt.x);
            s += ',';
            putF(&s, pt.y);
        }
        s += ']';
    }
    s += " img=";
    s += o.imageColorspace;
    s += '|';
    putI(&s, o.imageWidthPx); s += 'x';
    putI(&s, o.imageHeightPx); s += '|';
    putF(&s, o.imagePpiX); s += ',';
    putF(&s, o.imagePpiY); s += '|';
    putI(&s, o.imageBitsPerComponent); s += '|';
    putI(&s, static_cast<int>(o.imageColorSpaceKind)); s += '|';
    putI(&s, o.imageIccBased); s += '|';
    putI(&s, o.imageIndexed);
    return s;
}

/** Whole page: header line, then one line per object in paint order. */
inline std::string serializePage(const PageObjects& p) {
    std::string s = "page=";
    putI(&s, p.pageIndex);
    s += " size=";
    putF(&s, p.pageWidthPt);
    s += 'x';
    putF(&s, p.pageHeightPt);
    s += " truncated=";
    putI(&s, p.truncated);
    s += " objects=";
    putI(&s, static_cast<long long>(p.objects.size()));
    s += '\n';
    for (const PageObject& o : p.objects) {
        s += serializeObject(o);
        s += '\n';
    }
    return s;
}

}  // namespace pdffix::testser
