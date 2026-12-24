#include "PreflightProfile.h"
#include "Bleed.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <utility>

namespace pdffix {
namespace {

struct Json {
    enum class Type { Null, Boolean, Number, String, Object, Array } type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::map<std::string, Json> object;
    std::vector<Json> array;
};

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : text_(text) {}

    bool parse(Json* out) {
        skip();
        if (!value(out, 0)) return false;
        skip();
        if (pos_ != text_.size()) return fail("Trailing characters");
        return true;
    }

    const std::string& error() const { return error_; }

private:
    bool fail(const char* message) {
        if (error_.empty()) error_ = std::string(message) + " at byte " + std::to_string(pos_);
        return false;
    }
    void skip() {
        while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_]))) ++pos_;
    }
    bool take(char c) {
        skip();
        if (pos_ >= text_.size() || text_[pos_] != c) return false;
        ++pos_;
        return true;
    }
    bool string(std::string* out) {
        if (!take('"')) return fail("Expected string");
        out->clear();
        while (pos_ < text_.size()) {
            char c = text_[pos_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return fail("Control character in string");
            if (c != '\\') {
                out->push_back(c);
                continue;
            }
            if (pos_ >= text_.size()) return fail("Incomplete escape");
            c = text_[pos_++];
            switch (c) {
                case '"': case '\\': case '/': out->push_back(c); break;
                case 'b': out->push_back('\b'); break;
                case 'f': out->push_back('\f'); break;
                case 'n': out->push_back('\n'); break;
                case 'r': out->push_back('\r'); break;
                case 't': out->push_back('\t'); break;
                case 'u': {
                    if (pos_ + 4 > text_.size()) return fail("Incomplete unicode escape");
                    unsigned int code = 0;
                    for (int i = 0; i < 4; ++i) {
                        const char h = text_[pos_++];
                        code <<= 4;
                        if (h >= '0' && h <= '9') code += static_cast<unsigned int>(h - '0');
                        else if (h >= 'a' && h <= 'f') code += static_cast<unsigned int>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') code += static_cast<unsigned int>(h - 'A' + 10);
                        else return fail("Invalid unicode escape");
                    }
                    if (code < 0x80) out->push_back(static_cast<char>(code));
                    else if (code < 0x800) {
                        out->push_back(static_cast<char>(0xc0 | (code >> 6)));
                        out->push_back(static_cast<char>(0x80 | (code & 0x3f)));
                    } else {
                        out->push_back(static_cast<char>(0xe0 | (code >> 12)));
                        out->push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
                        out->push_back(static_cast<char>(0x80 | (code & 0x3f)));
                    }
                    break;
                }
                default: return fail("Invalid escape");
            }
        }
        return fail("Unterminated string");
    }
    bool value(Json* out, int depth) {
        if (depth > 64) return fail("JSON nesting too deep");
        skip();
        if (pos_ >= text_.size()) return fail("Expected value");
        if (text_[pos_] == '{') {
            ++pos_;
            out->type = Json::Type::Object;
            skip();
            if (take('}')) return true;
            for (;;) {
                std::string key;
                if (!string(&key) || !take(':')) return fail("Expected object key and colon");
                Json child;
                if (!value(&child, depth + 1)) return false;
                out->object[std::move(key)] = std::move(child);
                skip();
                if (take('}')) return true;
                if (!take(',')) return fail("Expected comma");
            }
        }
        if (text_[pos_] == '[') {
            ++pos_;
            out->type = Json::Type::Array;
            skip();
            if (take(']')) return true;
            for (;;) {
                Json child;
                if (!value(&child, depth + 1)) return false;
                out->array.push_back(std::move(child));
                skip();
                if (take(']')) return true;
                if (!take(',')) return fail("Expected comma");
            }
        }
        if (text_[pos_] == '"') {
            out->type = Json::Type::String;
            return string(&out->string);
        }
        if (text_.compare(pos_, 4, "true") == 0) {
            pos_ += 4; out->type = Json::Type::Boolean; out->boolean = true; return true;
        }
        if (text_.compare(pos_, 5, "false") == 0) {
            pos_ += 5; out->type = Json::Type::Boolean; out->boolean = false; return true;
        }
        if (text_.compare(pos_, 4, "null") == 0) { pos_ += 4; return true; }
        const char c0 = text_[pos_];
        if (c0 != '-' && (c0 < '0' || c0 > '9')) return fail("Invalid value");
        char* end = nullptr;
        out->number = std::strtod(text_.c_str() + pos_, &end);
        if (end == text_.c_str() + pos_ || !std::isfinite(out->number)) return fail("Invalid or non-finite number");
        pos_ = static_cast<size_t>(end - text_.c_str());
        out->type = Json::Type::Number;
        return true;
    }

    const std::string& text_;
    size_t pos_ = 0;
    std::string error_;
};

const Json* get(const Json& object, const char* key) {
    const auto it = object.object.find(key);
    return it == object.object.end() ? nullptr : &it->second;
}

bool assignFiniteInRange(const Json& object, const char* key, float minV, float maxV,
                         float* target, std::string* error) {
    const Json* v = get(object, key);
    if (!v) return true;
    if (v->type != Json::Type::Number || !std::isfinite(v->number) ||
        v->number < static_cast<double>(minV) || v->number > static_cast<double>(maxV)) {
        if (error) *error = std::string("Invalid numeric value for '") + key + "'.";
        return false;
    }
    *target = static_cast<float>(v->number);
    return true;
}
bool assignBoolStrict(const Json& object, const char* key, bool* target, std::string* error) {
    const Json* v = get(object, key);
    if (!v) return true;
    if (v->type != Json::Type::Boolean) {
        if (error) *error = std::string("Expected boolean for '") + key + "'.";
        return false;
    }
    *target = v->boolean;
    return true;
}

bool severityFromString(const std::string& text, Severity* out) {
    if (text == "Error") *out = Severity::Error;
    else if (text == "Warning") *out = Severity::Warning;
    else if (text == "Info") *out = Severity::Info;
    else return false;
    return true;
}

std::string severityString(Severity severity) {
    switch (severity) {
        case Severity::Error: return "Error";
        case Severity::Warning: return "Warning";
        case Severity::Info: return "Info";
    }
    return "Info";
}

void writeString(std::ostream& out, const std::string& text) {
    out << '"';
    for (unsigned char c : text) {
        switch (c) {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\b': out << "\\b"; break;
            case '\f': out << "\\f"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default:
                if (c < 0x20) {
                    char hex[7];
                    std::snprintf(hex, sizeof(hex), "\\u%04x", c);
                    out << hex;
                } else out << static_cast<char>(c);
        }
    }
    out << '"';
}

void writeRules(std::ostream& out, const PreflightProfile& profile) {
    out << "  \"rules\": {";
    bool first = true;
    for (const auto& entry : profile.rules) {
        out << (first ? "\n" : ",\n") << "    ";
        first = false;
        writeString(out, entry.first);
        out << ": {\"enabled\": " << (entry.second.enabled ? "true" : "false")
            << ", \"severity\": ";
        writeString(out, severityString(entry.second.severity));
        std::string parameter;
        double value = 0.0;
        const auto& l = profile.limits;
        if (entry.first == "tac") { parameter = "maxPercent"; value = l.maxTacPercent; }
        else if (entry.first == "hairline") { parameter = "minWidthPt"; value = l.minLineWidthPt; }
        else if (entry.first == "text-too-small") { parameter = "minSizePt"; value = l.minPositiveTextPt; }
        else if (entry.first == "reverse-text-small") { parameter = "minSizePt"; value = l.minReverseTextPt; }
        else if (entry.first == "rich-black-text") { parameter = "maxSizePt"; value = l.smallTextHeightPt; }
        else if (entry.first == "low-res-image") { parameter = "minPpi"; value = l.minColorImagePpi; }
        else if (entry.first == "low-res-image-gray") { parameter = "minPpi"; value = l.minGrayImagePpi; }
        else if (entry.first == "low-res-image-bitmap") { parameter = "minPpi"; value = l.minBitmapImagePpi; }
        else if (entry.first == "bleed-box-small" || entry.first == "bleed-missing") {
            parameter = "minBleedPt"; value = l.minBleedPt;
        } else if (entry.first == "safe-margin") {
            parameter = "minDistancePt"; value = l.minSafeMarginPt;
        }
        if (!parameter.empty()) {
            out << ", \"parameters\": {";
            writeString(out, parameter);
            out << ": " << value << '}';
        } else if (entry.first == "dieline-not-overprint") {
            out << ", \"parameters\": {\"spotNames\": [";
            for (size_t i = 0; i < profile.dielineSpotNames.size(); ++i) {
                if (i) out << ", ";
                writeString(out, profile.dielineSpotNames[i]);
            }
            out << "]}";
        }
        out << '}';
    }
    if (!first) out << '\n' << "  ";
    out << "},\n";
}

PreflightProfile makeProfile(const char* name, float line, float text, float reverse, float ppi,
                             float tac, bool rgb) {
    PreflightProfile p;
    p.name = name;
    p.limits.maxTacPercent = tac;
    p.limits.minLineWidthPt = line;
    p.limits.minImagePpi = ppi;
    p.limits.minColorImagePpi = ppi;
    p.limits.minGrayImagePpi = ppi;
    p.limits.minBitmapImagePpi = name == std::string("Label flexo") || name == std::string("Offset") ? 600.f : ppi;
    p.limits.smallTextHeightPt = 12.f;  // Keep the pre-v0.9 rich-black text rule unchanged.
    p.limits.minBleedPt = 3.f * 72.f / 25.4f;
    p.limits.flagRgb = rgb;
    p.limits.minPositiveTextPt = text;
    p.limits.minReverseTextPt = reverse;
    p.limits.minSafeMarginPt = 3.f * 72.f / 25.4f;
    p.rules = {
        {"white-overprint", {true, Severity::Error}},
        {"tac", {true, Severity::Warning}},
        {"rgb-color", {rgb, Severity::Warning}},
        {"rgb-image", {rgb, Severity::Warning}},
        {"lab-color", {true, Severity::Warning}},
        {"low-res-image", {true, Severity::Warning}},
        {"hairline", {true, Severity::Warning}},
        {"rich-black-text", {true, Severity::Warning}},
        {"spot-color", {true, Severity::Info}},
        {"overprint", {true, Severity::Info}},
        {"font-not-embedded", {true, Severity::Error}},
        {"media-box-invalid", {true, Severity::Error}},
        {"box-outside-media", {true, Severity::Warning}},
        {"no-trim-box", {true, Severity::Warning}},
        {"no-bleed-box", {true, Severity::Info}},
        {"bleed-box-small", {true, Severity::Warning}},
        {"bleed-missing", {true, Severity::Warning}},
        {"text-too-small", {true, Severity::Warning}},
        {"reverse-text-small", {true, Severity::Warning}},
        {"black-text-no-overprint", {true, Severity::Warning}},
        {"black-text-gray", {true, Severity::Warning}},
        {"registration-color", {true, Severity::Error}},
        {"spot-duplicates", {true, Severity::Warning}},
        {"dieline-not-overprint", {true, Severity::Warning}},
        {"image-colorspace", {true, Severity::Warning}},
        {"low-res-image-gray", {true, Severity::Warning}},
        {"low-res-image-bitmap", {true, Severity::Warning}},
        {"object-outside-trim", {true, Severity::Warning}},
        {"safe-margin", {true, Severity::Warning}},
        {"transparency-used", {true, Severity::Warning}},
        {"spot-unused", {true, Severity::Info}},
        {"incomplete-scan", {true, Severity::Warning}},
        // Phase 7.5 optional image rules (decisions D3/D4): DISABLED by default in every
        // built-in profile; legacy JSON without these keys resolves to the same disabled state.
        {"image-nonuniform-scale", {false, Severity::Info}},
        {"image-16bit", {false, Severity::Info}},
        {"image-mask-low-res", {false, Severity::Warning}},
    };
    p.dielineSpotNames = {"DieCut", "Die Cut", "CutContour", "Cut Contour", "Thru-cut",
                          "Thru Cut", "Crease", "Varnish", "White", "Foil", "Emboss"};
    p.fixups = {{"hairline", false}, {"black-text-overprint", false},
                {"dieline-overprint", false}, {"spot-mapping", false}, {"bleed", false}};
    return p;
}

}  // namespace

PreflightProfile labelFlexoProfile() { return makeProfile("Label flexo", 0.25f, 5.f, 6.f, 300.f, 300.f, true); }
PreflightProfile offsetProfile() { return makeProfile("Offset", 0.15f, 4.f, 5.f, 300.f, 300.f, true); }
PreflightProfile digitalProfile() { return makeProfile("Digital", 0.1f, 4.f, 5.f, 200.f, 320.f, true); }

std::vector<PreflightProfile> builtInProfiles() {
    return {labelFlexoProfile(), offsetProfile(), digitalProfile()};
}

bool loadPreflightProfile(const std::string& path, PreflightProfile* out, std::string* error) {
    if (!out) {
        if (error) *error = "Null profile output.";
        return false;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        if (error) *error = "Could not open profile file.";
        return false;
    }
    constexpr size_t kMaxProfileJsonBytes = 1024 * 1024;
    file.seekg(0, std::ios::end);
    const auto sz = file.tellg();
    if (sz < 0 || static_cast<size_t>(sz) > kMaxProfileJsonBytes) {
        if (error) *error = "Profile file exceeds 1 MiB size limit.";
        return false;
    }
    file.seekg(0, std::ios::beg);
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    Json root;
    JsonParser parser(text);
    if (!parser.parse(&root) || root.type != Json::Type::Object) {
        if (error) *error = parser.error().empty() ? "Profile must be a JSON object." : parser.error();
        return false;
    }

    if (const Json* ver = get(root, "version")) {
        if (ver->type != Json::Type::Number || !std::isfinite(ver->number) ||
            ver->number != 1.0) {
            if (error) *error = "Unsupported profile version.";
            return false;
        }
    }

    PreflightProfile p = labelFlexoProfile();
    if (const Json* name = get(root, "name")) {
        if (name->type != Json::Type::String || name->string.empty()) {
            if (error) *error = "Profile 'name' must be a non-empty string.";
            return false;
        }
        p.name = name->string;
    }
    if (const Json* params = get(root, "parameters")) {
        if (params->type != Json::Type::Object) {
            if (error) *error = "Profile 'parameters' must be a JSON object.";
            return false;
        }
        if (!assignFiniteInRange(*params, "maxTacPercent", 1.f, 400.f, &p.limits.maxTacPercent, error) ||
            !assignFiniteInRange(*params, "minLineWidthPt", 0.f, 100.f, &p.limits.minLineWidthPt, error) ||
            !assignFiniteInRange(*params, "minImagePpi", 1.f, 10000.f, &p.limits.minImagePpi, error) ||
            !assignFiniteInRange(*params, "minColorImagePpi", 1.f, 10000.f, &p.limits.minColorImagePpi, error) ||
            !assignFiniteInRange(*params, "minGrayImagePpi", 1.f, 10000.f, &p.limits.minGrayImagePpi, error) ||
            !assignFiniteInRange(*params, "minBitmapImagePpi", 1.f, 10000.f, &p.limits.minBitmapImagePpi, error) ||
            !assignFiniteInRange(*params, "smallTextHeightPt", 0.f, 1000.f, &p.limits.smallTextHeightPt, error) ||
            !assignFiniteInRange(*params, "minPositiveTextPt", 0.f, 1000.f, &p.limits.minPositiveTextPt, error) ||
            !assignFiniteInRange(*params, "minReverseTextPt", 0.f, 1000.f, &p.limits.minReverseTextPt, error) ||
            !assignFiniteInRange(*params, "minBleedPt", 0.f, 1000.f, &p.limits.minBleedPt, error) ||
            !assignFiniteInRange(*params, "minSafeMarginPt", 0.f, 1000.f, &p.limits.minSafeMarginPt, error) ||
            !assignBoolStrict(*params, "flagRgb", &p.limits.flagRgb, error)) {
            return false;
        }
        if (const Json* names = get(*params, "dielineSpotNames")) {
            if (names->type != Json::Type::Array) {
                if (error) *error = "Profile 'dielineSpotNames' must be an array.";
                return false;
            }
            p.dielineSpotNames.clear();
            for (const Json& item : names->array) {
                if (item.type != Json::Type::String) {
                    if (error) *error = "Profile 'dielineSpotNames' entries must be strings.";
                    return false;
                }
                p.dielineSpotNames.push_back(item.string);
            }
        }
    }
    if (const Json* rules = get(root, "rules")) {
        if (rules->type != Json::Type::Object) {
            if (error) *error = "Profile 'rules' must be a JSON object.";
            return false;
        }
        for (const auto& entry : rules->object) {
            if (entry.second.type != Json::Type::Object) {
                if (error) *error = "Rule entry '" + entry.first + "' must be a JSON object.";
                return false;
            }
            auto it = p.rules.find(entry.first);
            if (it == p.rules.end()) continue;
            if (!assignBoolStrict(entry.second, "enabled", &it->second.enabled, error)) return false;
            if (const Json* severity = get(entry.second, "severity")) {
                if (severity->type != Json::Type::String ||
                    !severityFromString(severity->string, &it->second.severity)) {
                    if (error) *error = "Invalid severity for rule '" + entry.first + "'.";
                    return false;
                }
            }
            if (const Json* params = get(entry.second, "parameters")) {
                if (params->type != Json::Type::Object) {
                    if (error) *error = "Rule parameters for '" + entry.first + "' must be an object.";
                    return false;
                }
                if (entry.first == "tac" && !assignFiniteInRange(*params, "maxPercent", 1.f, 400.f, &p.limits.maxTacPercent, error)) return false;
                else if (entry.first == "hairline" && !assignFiniteInRange(*params, "minWidthPt", 0.f, 100.f, &p.limits.minLineWidthPt, error)) return false;
                else if (entry.first == "text-too-small" && !assignFiniteInRange(*params, "minSizePt", 0.f, 1000.f, &p.limits.minPositiveTextPt, error)) return false;
                else if (entry.first == "reverse-text-small" && !assignFiniteInRange(*params, "minSizePt", 0.f, 1000.f, &p.limits.minReverseTextPt, error)) return false;
                else if (entry.first == "rich-black-text" && !assignFiniteInRange(*params, "maxSizePt", 0.f, 1000.f, &p.limits.smallTextHeightPt, error)) return false;
                else if (entry.first == "low-res-image" && !assignFiniteInRange(*params, "minPpi", 1.f, 10000.f, &p.limits.minColorImagePpi, error)) return false;
                else if (entry.first == "low-res-image-gray" && !assignFiniteInRange(*params, "minPpi", 1.f, 10000.f, &p.limits.minGrayImagePpi, error)) return false;
                else if (entry.first == "low-res-image-bitmap" && !assignFiniteInRange(*params, "minPpi", 1.f, 10000.f, &p.limits.minBitmapImagePpi, error)) return false;
                else if ((entry.first == "bleed-box-small" || entry.first == "bleed-missing") &&
                         !assignFiniteInRange(*params, "minBleedPt", 0.f, 1000.f, &p.limits.minBleedPt, error)) return false;
                else if (entry.first == "safe-margin" && !assignFiniteInRange(*params, "minDistancePt", 0.f, 1000.f, &p.limits.minSafeMarginPt, error)) return false;
                else if (entry.first == "dieline-not-overprint") {
                    const Json* names = get(*params, "spotNames");
                    if (names) {
                        if (names->type != Json::Type::Array) {
                            if (error) *error = "Rule 'dieline-not-overprint' spotNames must be an array.";
                            return false;
                        }
                        p.dielineSpotNames.clear();
                        for (const Json& name : names->array) {
                            if (name.type != Json::Type::String) {
                                if (error) *error = "Rule 'dieline-not-overprint' spotNames entries must be strings.";
                                return false;
                            }
                            p.dielineSpotNames.push_back(name.string);
                        }
                    }
                }
            }
        }
    }
    if (const Json* fixes = get(root, "fixups")) {
        if (fixes->type != Json::Type::Object) {
            if (error) *error = "Profile 'fixups' must be a JSON object.";
            return false;
        }
        for (const auto& entry : fixes->object) {
            if (entry.second.type != Json::Type::Boolean) {
                if (error) *error = "Fixup '" + entry.first + "' must be a boolean.";
                return false;
            }
            if (p.fixups.count(entry.first)) p.fixups[entry.first] = entry.second.boolean;
        }
    }
    if (const Json* mode = get(root, "bleedMode")) {
        if (mode->type != Json::Type::String) {
            if (error) *error = "Profile 'bleedMode' must be a string.";
            return false;
        }
        BleedMode parsed;
        if (bleedModeFromName(mode->string, &parsed)) p.bleedMode = mode->string;
    }
    if (const Json* mappings = get(root, "spotMappings")) {
        if (mappings->type != Json::Type::Object) {
            if (error) *error = "Profile 'spotMappings' must be a JSON object.";
            return false;
        }
        for (const auto& entry : mappings->object) {
            if (entry.second.type != Json::Type::String || entry.first.empty() || entry.second.string.empty()) {
                if (error) *error = "Invalid spotMapping entry.";
                return false;
            }
            p.spotMappings[entry.first] = entry.second.string;
        }
    }
    *out = std::move(p);
    if (error) error->clear();
    return true;
}

bool savePreflightProfile(const PreflightProfile& p, const std::string& path, std::string* error) {
    {
        std::ifstream existing(path, std::ios::binary);
        if (existing.good()) {
            if (error) *error = "The selected profile already exists; choose a new filename.";
            return false;
        }
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        if (error) *error = "Could not create profile file.";
        return false;
    }
    file << "{\n  \"name\": ";
    writeString(file, p.name);
    file << ",\n  \"parameters\": {\n"
         << "    \"maxTacPercent\": " << p.limits.maxTacPercent << ",\n"
         << "    \"minLineWidthPt\": " << p.limits.minLineWidthPt << ",\n"
         << "    \"minImagePpi\": " << p.limits.minImagePpi << ",\n"
         << "    \"minColorImagePpi\": " << p.limits.minColorImagePpi << ",\n"
         << "    \"minGrayImagePpi\": " << p.limits.minGrayImagePpi << ",\n"
         << "    \"minBitmapImagePpi\": " << p.limits.minBitmapImagePpi << ",\n"
         << "    \"smallTextHeightPt\": " << p.limits.smallTextHeightPt << ",\n"
         << "    \"minPositiveTextPt\": " << p.limits.minPositiveTextPt << ",\n"
         << "    \"minReverseTextPt\": " << p.limits.minReverseTextPt << ",\n"
         << "    \"minBleedPt\": " << p.limits.minBleedPt << ",\n"
         << "    \"minSafeMarginPt\": " << p.limits.minSafeMarginPt << ",\n"
         << "    \"flagRgb\": " << (p.limits.flagRgb ? "true" : "false") << ",\n"
         << "    \"dielineSpotNames\": [";
    for (size_t i = 0; i < p.dielineSpotNames.size(); ++i) {
        if (i) file << ", ";
        writeString(file, p.dielineSpotNames[i]);
    }
    file << "]\n  },\n";
    writeRules(file, p);
    file << "  \"fixups\": {";
    bool firstFix = true;
    for (const auto& entry : p.fixups) {
        if (!firstFix) file << ',';
        file << "\n    ";
        writeString(file, entry.first);
        file << ": " << (entry.second ? "true" : "false");
        firstFix = false;
    }
    if (!firstFix) file << '\n' << "  ";
    file << "},\n  \"spotMappings\": {";
    bool firstMapping = true;
    for (const auto& entry : p.spotMappings) {
        if (!firstMapping) file << ',';
        file << "\n    ";
        writeString(file, entry.first);
        file << ": ";
        writeString(file, entry.second);
        firstMapping = false;
    }
    if (!firstMapping) file << '\n' << "  ";
    file << "},\n";
    file << "  \"bleedMode\": ";
    writeString(file, p.bleedMode);
    file << ",\n";
    file << "  \"version\": 1\n}\n";
    if (!file) {
        if (error) *error = "Failed while writing profile file.";
        return false;
    }
    if (error) error->clear();
    return true;
}

}  // namespace pdffix
