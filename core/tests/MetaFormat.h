// Test/diagnostic helpers: one-line text for ImageResource fields. Not production code.
#pragma once

#include <cstdio>
#include <string>
#include <vector>

#include "ImageInspection.h"

namespace pdffix::testfmt {

inline std::string join(const std::vector<std::string>& v, const char* sep) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? sep : "") + v[i];
    return s;
}
inline std::string valueText(int v) { return std::to_string(v); }
inline std::string valueText(long long v) { return std::to_string(v); }
inline std::string valueText(bool v) { return v ? "true" : "false"; }
inline std::string valueText(const std::string& v) { return v; }
inline std::string valueText(const std::vector<std::string>& v) { return "[" + join(v, "|") + "]"; }
inline std::string valueText(const std::vector<double>& v) {
    std::string s = "[";
    for (size_t i = 0; i < v.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", v[i]);
        s += (i ? " " : "") + std::string(buf);
    }
    return s + "]";
}
inline std::string valueText(MaskKind v) { return maskKindName(v); }
inline std::string valueText(ColorSpaceKind v) { return std::to_string(static_cast<int>(v)); }

/** "K:value", "A", "U(reason)", "S(detail)", "M(detail)" - the state is always visible. */
template <class T>
std::string fmt(const Meta<T>& m) {
    switch (m.state()) {
        case MetaState::Known: return "K:" + valueText(m.value());
        case MetaState::ConfirmedAbsent: return "A";
        case MetaState::Unavailable: return std::string("U(") + metaReasonName(m.reason()) + ")";
        case MetaState::Unsupported: return "S(" + m.detail() + ")";
        case MetaState::Malformed: return "M(" + m.detail() + ")";
    }
    return "?";
}

inline std::string describe(const ImageResource& r) {
    std::string s = r.key + " " + imageOriginName(r.origin);
    s += " gen=" + fmt(r.generation) + " w=" + fmt(r.widthPx) + " h=" + fmt(r.heightPx) + " bpc=" + fmt(r.bitsPerComponent) +
         " n=" + fmt(r.components) + " cs=" + fmt(r.colorSpaceName) + " csd=" + fmt(r.colorSpaceDetail);
    s += " filt=" + fmt(r.filterChain) + " asw=" + fmt(r.filterChainAsWritten) + " parms=" + fmt(r.filterParms) +
         " enc=" + fmt(r.encoding) + " len=" + fmt(r.encodedBytes) + " dec=" + fmt(r.decodedBytes);
    s += " mask=" + fmt(r.mask) + " mw=" + fmt(r.maskWidthPx) + " mh=" + fmt(r.maskHeightPx) + " mbpc=" + fmt(r.maskBitsPerComponent) +
         " md=" + fmt(r.maskDetail) + " matte=" + fmt(r.matte);
    s += " interp=" + fmt(r.interpolate) + " dca=" + fmt(r.decodeArray) + " dcv=" + fmt(r.decodeValues) + " intent=" + fmt(r.renderingIntent);
    return s;
}

}  // namespace pdffix::testfmt
