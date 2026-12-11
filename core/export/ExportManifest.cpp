#include "export/ExportManifest.h"

#include <cmath>
#include <sstream>

namespace pdffix::pexport {
namespace {

std::string jsonEscape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    static const char* hex = "0123456789abcdef";
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\b': o += "\\b"; break;
            case '\f': o += "\\f"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    o += "\\u00";
                    o.push_back(hex[c >> 4]);
                    o.push_back(hex[c & 15]);
                } else {
                    o.push_back(static_cast<char>(c));  // UTF-8 bytes pass through unchanged
                }
        }
    }
    return o;
}

void putStr(std::ostringstream& o, const char* key, const std::string& v, bool comma) {
    o << (comma ? ",\n" : "\n") << "    \"" << key << "\": \"" << jsonEscape(v) << "\"";
}
void putInt(std::ostringstream& o, const char* key, std::int64_t v, bool comma) {
    o << (comma ? ",\n" : "\n") << "    \"" << key << "\": " << v;
}
void putBool(std::ostringstream& o, const char* key, bool v, bool comma) {
    o << (comma ? ",\n" : "\n") << "    \"" << key << "\": " << (v ? "true" : "false");
}

std::string num(double v) {
    if (!(v > 0) && !(v <= 0)) return "0";  // NaN guard; a manifest is never written from invalid geometry
    std::ostringstream o;
    o << v;
    return o.str();
}

}  // namespace

std::string manifestFileNameFor(const std::string& sanitizedBase) {
    return sanitizedBase + "_manifest.json";
}

std::string manifestJson(const ExportManifest& m) {
    std::ostringstream o;
    o << "{\n";
    putInt(o, "schemaVersion", m.schemaVersion, false);
    putStr(o, "generator", m.generator, true);
    putStr(o, "sourceKind", toString(m.source.kind), true);
    putStr(o, "sourceSha256", m.source.sha256, true);
    putInt(o, "sourceSizeBytes", static_cast<std::int64_t>(m.source.sizeBytes), true);
    putInt(o, "sourceGeneration", static_cast<std::int64_t>(m.source.generation), true);
    putInt(o, "sourcePreviewRevision", static_cast<std::int64_t>(m.source.previewRevision), true);
    putStr(o, "requestedScope", m.requestedScope, true);
    {
        std::ostringstream d;
        d << m.dpi;
        putStr(o, "dpi", d.str(), true);
    }
    putStr(o, "pageBox", m.pageBox, true);
    putBool(o, "antialias", m.antialias, true);
    putBool(o, "separationAntialias", m.separationAntialias, true);
    putStr(o, "renderingStrategy", m.renderingStrategy, true);
    putStr(o, "missingInkPolicy", m.missingInkPolicy, true);

    o << ",\n    \"inks\": [";
    for (size_t i = 0; i < m.inks.size(); ++i) {
        const ManifestInk& k = m.inks[i];
        o << (i ? "," : "") << "\n      {";
        putStr(o, "name", k.name, false);
        putStr(o, "processChannel", k.channel, true);
        putStr(o, "category", k.category, true);
        putStr(o, "selection", k.selection, true);
        o << ",\n       \"pagePresence\": [";
        for (size_t j = 0; j < k.pagePresence.size(); ++j)
            o << (j ? ", " : "") << '"' << jsonEscape(k.pagePresence[j]) << '"';
        o << "]}";
    }
    o << (m.inks.empty() ? "" : "\n    ") << "]";

    o << ",\n    \"files\": [";
    for (size_t i = 0; i < m.files.size(); ++i) {
        const ManifestFile& f = m.files[i];
        o << (i ? "," : "") << "\n      {";
        putStr(o, "fileName", f.fileName, false);
        putStr(o, "inkName", f.inkName, true);
        putStr(o, "inkKind", f.inkKind, true);
        putStr(o, "processChannel", f.processChannel, true);
        putStr(o, "container", f.container, true);
        putStr(o, "compression", f.compression, true);
        putInt(o, "bitsPerSample", f.bitsPerSample, true);
        putStr(o, "photometric", f.photometric, true);
        putStr(o, "polarity", f.polarity, true);
        putBool(o, "mirrorHorizontal", f.mirrorHorizontal, true);
        putBool(o, "mirrorVertical", f.mirrorVertical, true);
        if (f.bitsPerSample == 1) putInt(o, "thresholdPercent", f.thresholdPercent, true);
        putStr(o, "renderingStrategy", f.renderingStrategy, true);
        putInt(o, "sizeBytes", static_cast<std::int64_t>(f.sizeBytes), true);
        putStr(o, "sha256", f.sha256, true);
        o << ",\n       \"pages\": [";
        for (size_t j = 0; j < f.pages.size(); ++j) {
            const ManifestPage& p = f.pages[j];
            o << (j ? "," : "") << "\n         {";
            putInt(o, "pageIndex", p.pageIndex, false);
            putInt(o, "originalPageNumber", p.originalPageNumber, true);
            putBool(o, "blank", p.blank, true);
            putStr(o, "effectiveBox", p.effectiveBox, true);
            o << ",\n          \"widthPt\": " << num(p.widthPt) << ", \"heightPt\": " << num(p.heightPt);
            o << ", \"widthPx\": " << p.widthPx << ", \"heightPx\": " << p.heightPx;
            o << "}";
        }
        o << (f.pages.empty() ? "" : "\n       ") << "]}";
    }
    o << (m.files.empty() ? "" : "\n    ") << "]";

    o << ",\n    \"warnings\": [";
    for (size_t i = 0; i < m.warnings.size(); ++i) o << (i ? ", " : "") << '"' << jsonEscape(m.warnings[i]) << '"';
    o << "]";
    o << ",\n    \"limitations\": [";
    for (size_t i = 0; i < m.limitations.size(); ++i) o << (i ? ", " : "") << '"' << jsonEscape(m.limitations[i]) << '"';
    o << "]";
    o << "\n}\n";
    return o.str();
}

}  // namespace pdffix::pexport
