#include "PdfxCheck.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

#include "MupdfContext.h"
#endif

namespace pdffix {

const PdfxRule* PdfxResult::rule(const std::string& id) const {
    for (const PdfxRule& r : rules)
        if (r.id == id) return &r;
    return nullptr;
}

int PdfxResult::count(PdfxState state) const {
    return static_cast<int>(
        std::count_if(rules.begin(), rules.end(), [state](const PdfxRule& r) { return r.state == state; }));
}

const char* pdfxStateName(PdfxState state) {
    switch (state) {
        case PdfxState::Failed: return "Failed";
        case PdfxState::Warning: return "Warning";
        case PdfxState::NotChecked: return "Not checked";
        case PdfxState::Passed: return "Passed";
    }
    return "Not checked";
}

std::string pdfxSummary(const PdfxResult& r) {
    std::string s = "Experimental PDF/X-4 check. Its rules are not yet verified against ISO 15930-7. "
                    "This is not a certification.\n";
    const int failed = r.count(PdfxState::Failed);
    if (r.cancelled)
        s += "The check was cancelled. The result is not complete.\n";
    else if (failed == 0)
        s += "No problem was found by the rules that passed. Rules that were not checked say nothing about the file.\n";
    s += std::to_string(failed) + " failed, " + std::to_string(r.count(PdfxState::Warning)) + " warning(s), " +
         std::to_string(r.count(PdfxState::NotChecked)) + " not checked, " + std::to_string(r.count(PdfxState::Passed)) +
         " passed.\n";
    if (r.repaired) s += "The file is damaged and was repaired for reading. Results may not match the file.\n";
    if (r.incomplete) s += "Part of the file could not be read. Some rules were not checked.\n";
    return s;
}

namespace {

std::string where(int page) { return page < 0 ? std::string("Document") : "Page " + std::to_string(page + 1); }

std::vector<const PdfxRule*> ordered(const PdfxResult& r) {
    std::vector<const PdfxRule*> out;
    for (const PdfxRule& rule : r.rules) out.push_back(&rule);
    std::stable_sort(out.begin(), out.end(), [](const PdfxRule* a, const PdfxRule* b) { return a->state < b->state; });
    return out;
}

std::string html(const std::string& in) {
    std::string out;
    for (char c : in) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

std::string csv(const std::string& in) {
    std::string out = "\"";
    for (char c : in) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + "\"";
}

}  // namespace

std::string formatPdfxText(const PdfxResult& r) {
    std::string out = pdfxSummary(r);
    for (const PdfxRule* rule : ordered(r)) {
        out += "\n[" + std::string(pdfxStateName(rule->state)) + "] " + rule->id + " (" + rule->clause + ") " + rule->title + "\n";
        if (!rule->note.empty()) out += "    Note: " + rule->note + "\n";
        for (const PdfxFinding& f : rule->findings) out += "    " + where(f.page) + ": " + f.message + "\n";
    }
    return out;
}

std::string formatPdfxHtml(const PdfxResult& r) {
    std::ostringstream out;
    out << "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><title>PDF/X-4 check</title>"
           "<style>body{font:15px Segoe UI,Arial,sans-serif;margin:2rem;color:#222}li{margin:.3rem 0}</style>"
           "</head><body><h1>PDF/X-4 check</h1><p>";
    std::istringstream summary(pdfxSummary(r));
    for (std::string line; std::getline(summary, line);) out << html(line) << "<br>";
    out << "</p>";
    for (const PdfxRule* rule : ordered(r)) {
        out << "<h2>" << pdfxStateName(rule->state) << ": " << html(rule->id + " " + rule->title) << "</h2>";
        if (!rule->note.empty()) out << "<p>Note: " << html(rule->note) << "</p>";
        if (rule->findings.empty()) continue;
        out << "<ul>";
        for (const PdfxFinding& f : rule->findings) out << "<li>" << where(f.page) << ": " << html(f.message) << "</li>";
        out << "</ul>";
    }
    out << "</body></html>\n";
    return out.str();
}

std::string formatPdfxCsv(const PdfxResult& r) {
    std::string out = "rule,clause,state,title,page,message\r\n";
    for (const PdfxRule* rule : ordered(r)) {
        const std::string head = csv(rule->id) + "," + csv(rule->clause) + "," + csv(pdfxStateName(rule->state)) + "," +
                                 csv(rule->title) + ",";
        if (rule->findings.empty()) out += head + "\"\"," + csv(rule->note) + "\r\n";
        for (const PdfxFinding& f : rule->findings) out += head + csv(where(f.page)) + "," + csv(f.message) + "\r\n";
    }
    return out;
}

#if PDFFIX_HAVE_MUPDF
namespace {

constexpr int kBudget = 500000;          // objects and content tokens examined before the check stops
constexpr int kMaxDepth = 32;            // nesting of resources
constexpr std::size_t kMaxFindings = 50;  // per rule

struct RuleText {
    const char *id, *clause, *title, *note;
};
const RuleText kRules[] = {
    {"X01", "6.11", "The metadata names the file as PDF/X-4", ""},
    {"X02", "6.10", "XMP metadata has identifiers and dates and agrees with the Info dictionary", "Only the title and the trapped entry are compared."},
    {"X03", "6.10", "The trailer has a document ID", ""},
    {"X04", "6.4", "There is exactly one PDF/X output intent with a condition identifier", ""},
    {"X05", "6.4", "The output intent holds an ICC output profile", "Only the profile header is read."},
    {"X06", "6.4", "Device colours match the output intent or have a default colour space", "Colour set by default, without an operator, is not seen."},
    {"X07", "6.4", "Spot colours of one name are defined the same way", ""},
    {"X08", "6.5", "All fonts in the resources are embedded", ""},
    {"X09", "6.7", "Nothing refers to data outside the file", ""},
    {"X10", "6.8", "No LZW compression", ""},
    {"X11", "6.9", "The trapped entry says True or False", ""},
    {"X12", "6.12", "Each page has a TrimBox or an ArtBox, not both", ""},
    {"X13", "6.12", "The page boxes lie inside each other", ""},
    {"X14", "6.13", "No transfer functions", "Halftones and blend modes are not checked."},
    {"X15", "6.14", "No PostScript XObjects", ""},
    {"X16", "6.15", "The file is not encrypted", ""},
    {"X17", "6.16", "No alternate images or OPI entries", ""},
    {"X18", "6.17", "No annotation on the printed area", ""},
    {"X19", "6.18", "No actions and no JavaScript", "JavaScript fails; other actions are a warning."},
    {"X20", "6.26", "No XFA form", ""},
    {"X21", "6.1", "The PDF version is 1.6 or lower", ""},
    // Not in stage 1. Listed every time, so that their absence is never read as a pass.
    {"S01", "6.5", "Font widths and encodings", "Not part of this stage."},
    {"S02", "6.4", "Contents of ICC profiles", "Not part of this stage."},
    {"S03", "6.27", "JPEG 2000 image data", "Not part of this stage."},
    {"S04", "6.13", "Halftones", "Not part of this stage."},
    {"S05", "6.24", "Optional content", "Not part of this stage."},
    {"S06", "6.25", "Architectural limits", "Not part of this stage."},
    {"S07", "6.6, 6.19-6.23", "Names, operators, viewer settings and rendering intents", "Not part of this stage."},
};

enum Device { Gray = 0, Rgb = 1, Cmyk = 2 };
const char* const kDeviceName[] = {"DeviceGray", "DeviceRGB", "DeviceCMYK"};
const char* const kDefaultName[] = {"DefaultGray", "DefaultRGB", "DefaultCMYK"};

struct Check {
    fz_context* ctx = nullptr;
    pdf_document* doc = nullptr;
    PdfxResult* out = nullptr;
    const std::atomic<bool>* cancel = nullptr;
    int page = -1;
    int budget = kBudget;
    int intent = -1;  // Device of the output profile, -1 when unknown
    std::set<std::pair<int, int>> seen;  // object number, default colour spaces in force
    std::set<std::string> reported;
    std::map<std::string, std::string> spots;  // name -> definition

    PdfxRule& rule(const char* id) {
        for (PdfxRule& r : out->rules)
            if (r.id == id) return r;
        return out->rules.front();
    }
    void add(const char* id, const std::string& message, PdfxState state = PdfxState::Failed) {
        PdfxRule& r = rule(id);
        if (state < r.state) r.state = state;
        if (r.findings.size() < kMaxFindings && reported.insert(id + std::to_string(page) + message).second)
            r.findings.push_back({page, message});
    }
    void notChecked(const char* id, const std::string& why) {
        PdfxRule& r = rule(id);
        if (r.state != PdfxState::Passed) return;
        r.state = PdfxState::NotChecked;
        r.note = why;
    }
    bool spend(int depth) {
        if (--budget >= 0 && depth <= kMaxDepth) return !(cancel && cancel->load());
        out->incomplete = true;
        return false;
    }

    pdf_obj* get(pdf_obj* dict, const char* key) { return pdf_dict_gets(ctx, dict, key); }
    std::string name(pdf_obj* o) { return pdf_is_name(ctx, o) ? pdf_to_name(ctx, o) : ""; }
    std::string text(pdf_obj* o) { return pdf_is_string(ctx, o) ? pdf_to_text_string(ctx, o) : ""; }

    /** Decoded bytes of a stream. False, and the check is marked incomplete, when they cannot be read. */
    bool bytes(pdf_obj* ref, std::string* data) {
        fz_buffer* buf = nullptr;
        unsigned char* p = nullptr;
        std::size_t n = 0;
        bool ok = true;
        fz_var(buf);
        fz_try(ctx) {
            buf = pdf_load_stream(ctx, ref);
            n = fz_buffer_storage(ctx, buf, &p);
        }
        fz_catch(ctx) {
            fz_report_error(ctx);
            ok = false;
        }
        if (ok) data->assign(reinterpret_cast<const char*>(p), n);
        else out->incomplete = true;
        fz_drop_buffer(ctx, buf);
        return ok;
    }

    /** A comparable description of an object, streams included. */
    std::string describe(pdf_obj* o, int depth) {
        if (!spend(depth)) return "...";
        std::string s;
        if (pdf_is_stream(ctx, o)) {
            std::string data;
            bytes(o, &data);
            s = "stream(" + data + ")";
        }
        if (pdf_is_dict(ctx, o)) {
            std::map<std::string, std::string> entries;
            const int n = pdf_dict_len(ctx, o);
            for (int i = 0; i < n; ++i) {
                const std::string key = pdf_to_name(ctx, pdf_dict_get_key(ctx, o, i));
                if (key != "Length" && key != "Filter" && key != "DecodeParms")
                    entries[key] = describe(pdf_dict_get_val(ctx, o, i), depth + 1);
            }
            for (const auto& e : entries) s += "/" + e.first + " " + e.second;
            return "<<" + s + ">>";
        }
        if (pdf_is_array(ctx, o)) {
            const int n = pdf_array_len(ctx, o);
            for (int i = 0; i < n; ++i) s += describe(pdf_array_get(ctx, o, i), depth + 1) + " ";
            return "[" + s + "]";
        }
        if (pdf_is_name(ctx, o)) return "/" + name(o);
        if (pdf_is_int(ctx, o)) return std::to_string(pdf_to_int(ctx, o));
        if (pdf_is_number(ctx, o)) return std::to_string(pdf_to_real(ctx, o));
        if (pdf_is_string(ctx, o)) return "(" + text(o) + ")";
        return s;
    }

    void device(int d, int defaults) {
        if (intent < 0 || (defaults & (1 << d))) return;
        const bool fits = d == intent || (d == Gray && intent == Cmyk);
        if (!fits) add("X06", std::string(kDeviceName[d]) + " is used without a matching output intent or " + kDefaultName[d]);
    }
    bool deviceName(const std::string& n, int defaults) {
        for (int d = 0; d < 3; ++d)
            if (n == kDeviceName[d]) {
                device(d, defaults);
                return true;
            }
        return false;
    }

    void colorSpace(pdf_obj* cs, int defaults, int depth) {
        if (!spend(depth)) return;
        if (pdf_is_name(ctx, cs)) {
            deviceName(name(cs), defaults);
            return;
        }
        if (!pdf_is_array(ctx, cs)) return;
        const std::string kind = name(pdf_array_get(ctx, cs, 0));
        if (kind == "Indexed" || kind == "Pattern") {
            colorSpace(pdf_array_get(ctx, cs, 1), defaults, depth + 1);
        } else if (kind == "Separation") {
            const std::string spot = name(pdf_array_get(ctx, cs, 1));
            colorSpace(pdf_array_get(ctx, cs, 2), defaults, depth + 1);
            if (spot.empty() || spot == "All" || spot == "None") return;
            const std::string definition = describe(cs, depth + 1);
            const auto inserted = spots.emplace(spot, definition);
            if (!inserted.second && inserted.first->second != definition)
                add("X07", "Spot colour \"" + spot + "\" has more than one definition");
        } else if (kind == "DeviceN") {
            colorSpace(pdf_array_get(ctx, cs, 2), defaults, depth + 1);
            pdf_obj* colorants = get(pdf_array_get(ctx, cs, 4), "Colorants");
            const int n = pdf_dict_len(ctx, colorants);
            for (int i = 0; i < n; ++i) colorSpace(pdf_dict_get_val(ctx, colorants, i), defaults, depth + 1);
        }
    }

    /** Finds device colour operators and inline images in a content stream (or an array of them). */
    void content(pdf_obj* contents, int defaults) {
        fz_stream* stm = nullptr;
        pdf_lexbuf lex;
        pdf_lexbuf_init(ctx, &lex, PDF_LEXBUF_SMALL);
        std::vector<std::string> names;  // names since the last operator
        bool inlineImage = false;
        fz_var(stm);
        fz_try(ctx) {
            stm = pdf_open_contents_stream(ctx, doc, contents);
            for (;;) {
                const pdf_token token = pdf_lex(ctx, stm, &lex);
                if (token == PDF_TOK_EOF) break;
                if (!spend(0)) break;
                if (token == PDF_TOK_NAME) names.push_back(lex.scratch);
                if (token != PDF_TOK_KEYWORD) continue;
                const std::string op = lex.scratch;
                if (op == "g" || op == "G") device(Gray, defaults);
                else if (op == "rg" || op == "RG") device(Rgb, defaults);
                else if (op == "k" || op == "K") device(Cmyk, defaults);
                else if ((op == "cs" || op == "CS") && !names.empty()) deviceName(names.back(), defaults);
                else if (op == "BI") inlineImage = true;
                else if (op == "ID" && inlineImage) {
                    for (const std::string& n : names) {
                        if (n == "G") device(Gray, defaults);
                        else if (n == "RGB") device(Rgb, defaults);
                        else if (n == "CMYK") device(Cmyk, defaults);
                        else if (n == "LZW" || n == "LZWDecode") add("X10", "An inline image uses LZW compression");
                        else deviceName(n, defaults);
                    }
                    inlineImage = false;
                    // Skip the image data: up to "EI" between white space.
                    int a = ' ', b = ' ', c = fz_read_byte(ctx, stm);
                    while (c != EOF) {
                        const int next = fz_read_byte(ctx, stm);
                        if (b == 'E' && c == 'I' && isSpaceByte(a) && (next == EOF || isSpaceByte(next))) break;
                        a = b;
                        b = c;
                        c = next;
                    }
                }
                names.clear();
            }
        }
        fz_always(ctx) {
            fz_drop_stream(ctx, stm);
            pdf_lexbuf_fin(ctx, &lex);
        }
        fz_catch(ctx) {
            fz_report_error(ctx);
            out->incomplete = true;
        }
    }

    static bool isSpaceByte(int c) { return c == 0 || c == 9 || c == 10 || c == 12 || c == 13 || c == 32; }

    /** Checks that apply to every stream that is drawn. */
    void stream(pdf_obj* dict) {
        pdf_obj* filter = get(dict, "Filter");
        const int n = pdf_is_array(ctx, filter) ? pdf_array_len(ctx, filter) : 1;
        for (int i = 0; i < n; ++i)
            if (name(pdf_is_array(ctx, filter) ? pdf_array_get(ctx, filter, i) : filter) == "LZWDecode")
                add("X10", "A stream uses LZW compression");
        if (get(dict, "F") && get(dict, "Length")) add("X09", "A stream keeps its data in an external file");
    }

    bool first(pdf_obj* ref, int defaults) {
        const int num = pdf_to_num(ctx, ref);
        return num == 0 || seen.insert({num, defaults}).second;
    }

    void font(pdf_obj* f, int defaults, int depth) {
        if (!first(f, defaults) || !spend(depth)) return;
        const std::string subtype = name(get(f, "Subtype"));
        if (subtype == "Type3") {
            pdf_obj* res = get(f, "Resources");
            resources(res, defaults, depth + 1);
            pdf_obj* procs = get(f, "CharProcs");
            const int n = pdf_dict_len(ctx, procs);
            for (int i = 0; i < n; ++i) {
                pdf_obj* proc = pdf_dict_get_val(ctx, procs, i);
                stream(proc);
                content(proc, defaultsOf(res, defaults));
            }
            return;
        }
        pdf_obj* real = subtype == "Type0" ? pdf_array_get(ctx, get(f, "DescendantFonts"), 0) : f;
        pdf_obj* descriptor = get(real, "FontDescriptor");
        for (const char* key : {"FontFile", "FontFile2", "FontFile3"})
            if (pdf_is_stream(ctx, get(descriptor, key))) {
                stream(get(descriptor, key));
                return;
            }
        const std::string base = name(get(f, "BaseFont"));
        add("X08", "Font " + (base.empty() ? std::string("without a name") : "\"" + base + "\"") + " is not embedded");
    }

    void xobject(pdf_obj* x, int defaults, int depth) {
        if (!first(x, defaults) || !spend(depth)) return;
        stream(x);
        const std::string subtype = name(get(x, "Subtype"));
        if (get(x, "OPI")) add("X17", "An XObject has an OPI entry");
        if (get(x, "Ref")) add("X09", "A form refers to a page of another file");
        if (subtype == "PS" || name(get(x, "Subtype2")) == "PS" || get(x, "PS")) add("X15", "A PostScript XObject is used");
        if (subtype == "Image") {
            if (get(x, "Alternates")) add("X17", "An image has alternate images");
            colorSpace(get(x, "ColorSpace"), defaults, depth + 1);
            if (pdf_is_stream(ctx, get(x, "SMask"))) stream(get(x, "SMask"));
            if (pdf_is_stream(ctx, get(x, "Mask"))) stream(get(x, "Mask"));
        } else if (subtype == "Form") {
            form(x, defaults, depth);
        }
    }

    void form(pdf_obj* x, int defaults, int depth) {
        pdf_obj* res = get(x, "Resources");
        const int inner = defaultsOf(res, defaults);
        resources(res, defaults, depth + 1);
        colorSpace(get(get(x, "Group"), "CS"), inner, depth + 1);
        content(x, inner);
    }

    int defaultsOf(pdf_obj* res, int outer) {
        pdf_obj* spaces = get(res, "ColorSpace");
        for (int d = 0; d < 3; ++d)
            if (get(spaces, kDefaultName[d])) outer |= 1 << d;
        return outer;
    }

    void extGState(pdf_obj* gs, int defaults, int depth) {
        if (get(gs, "TR")) add("X14", "A graphics state sets a transfer function (TR)");
        pdf_obj* tr2 = get(gs, "TR2");
        if (tr2 && name(tr2) != "Default") add("X14", "A graphics state sets a transfer function (TR2)");
        pdf_obj* group = get(get(gs, "SMask"), "G");
        if (group) xobject(group, defaults, depth + 1);
    }

    void resources(pdf_obj* res, int outer, int depth) {
        if (!pdf_is_dict(ctx, res) || !first(res, outer) || !spend(depth)) return;
        const int defaults = defaultsOf(res, outer);
        auto each = [&](const char* key, const std::function<void(pdf_obj*)>& visit) {
            pdf_obj* dict = get(res, key);
            const int n = pdf_dict_len(ctx, dict);
            for (int i = 0; i < n; ++i) visit(pdf_dict_get_val(ctx, dict, i));
        };
        each("ColorSpace", [&](pdf_obj* v) { colorSpace(v, defaults, depth + 1); });
        each("Shading", [&](pdf_obj* v) { colorSpace(get(v, "ColorSpace"), defaults, depth + 1); });
        each("Font", [&](pdf_obj* v) { font(v, defaults, depth + 1); });
        each("XObject", [&](pdf_obj* v) { xobject(v, defaults, depth + 1); });
        each("ExtGState", [&](pdf_obj* v) { extGState(v, defaults, depth + 1); });
        each("Pattern", [&](pdf_obj* v) {
            colorSpace(get(get(v, "Shading"), "ColorSpace"), defaults, depth + 1);
            extGState(get(v, "ExtGState"), defaults, depth + 1);
            if (pdf_is_stream(ctx, v) && first(v, defaults)) {
                stream(v);
                form(v, defaults, depth + 1);
            }
        });
    }

    void appearance(pdf_obj* ap, int depth) {
        if (!spend(depth) || depth > 4) return;
        if (pdf_is_stream(ctx, ap)) {
            if (name(get(ap, "Subtype")) == "Form") xobject(ap, 0, depth);
            else if (first(ap, 0)) form(ap, 0, depth);
            return;
        }
        const int n = pdf_dict_len(ctx, ap);
        for (int i = 0; i < n; ++i) appearance(pdf_dict_get_val(ctx, ap, i), depth + 1);
    }

    void action(pdf_obj* a, int depth) {
        if (!pdf_is_dict(ctx, a) || !spend(depth) || depth > 8) return;
        const std::string type = name(get(a, "S"));
        if (type == "JavaScript" || get(a, "JS")) add("X19", "JavaScript is present");
        else add("X19", "An action is present (" + (type.empty() ? std::string("unknown") : type) + ")", PdfxState::Warning);
        pdf_obj* next = get(a, "Next");
        if (pdf_is_array(ctx, next))
            for (int i = 0; i < pdf_array_len(ctx, next); ++i) action(pdf_array_get(ctx, next, i), depth + 1);
        else action(next, depth + 1);
    }
    void additionalActions(pdf_obj* aa) {
        const int n = pdf_dict_len(ctx, aa);
        for (int i = 0; i < n; ++i) action(pdf_dict_get_val(ctx, aa, i), 0);
    }

    void onePage(int index) {
        page = index;
        pdf_obj* p = pdf_lookup_page_obj(ctx, doc, index);
        pdf_obj* mediaObj = pdf_dict_get_inheritable(ctx, p, PDF_NAME(MediaBox));
        pdf_obj* cropObj = pdf_dict_get_inheritable(ctx, p, PDF_NAME(CropBox));
        auto box = [&](pdf_obj* o) { return pdf_to_rect(ctx, o); };
        auto inside = [](fz_rect in, fz_rect outer) {
            constexpr float e = 0.01f;
            return in.x0 >= outer.x0 - e && in.y0 >= outer.y0 - e && in.x1 <= outer.x1 + e && in.y1 <= outer.y1 + e;
        };
        pdf_obj* trim = get(p, "TrimBox");
        pdf_obj* art = get(p, "ArtBox");
        pdf_obj* bleed = get(p, "BleedBox");
        if (!trim && !art) add("X12", "The page has neither a TrimBox nor an ArtBox");
        if (trim && art) add("X12", "The page has both a TrimBox and an ArtBox");
        const fz_rect media = box(mediaObj);
        const fz_rect crop = cropObj ? box(cropObj) : media;
        if (!mediaObj) add("X13", "The page has no MediaBox");
        if (cropObj && !inside(crop, media)) add("X13", "The CropBox is larger than the MediaBox");
        if (bleed && !inside(box(bleed), crop)) add("X13", "The BleedBox reaches outside the CropBox or MediaBox");
        for (pdf_obj* finished : {trim, art}) {
            if (!finished) continue;
            if (!inside(box(finished), bleed ? box(bleed) : crop))
                add("X13", bleed ? "The TrimBox or ArtBox reaches outside the BleedBox"
                                 : "The TrimBox or ArtBox reaches outside the CropBox or MediaBox");
        }

        pdf_obj* res = pdf_dict_get_inheritable(ctx, p, PDF_NAME(Resources));
        const int defaults = defaultsOf(res, 0);
        resources(res, 0, 0);
        colorSpace(get(get(p, "Group"), "CS"), defaults, 0);
        pdf_obj* contents = get(p, "Contents");
        if (pdf_is_array(ctx, contents))
            for (int i = 0; i < pdf_array_len(ctx, contents); ++i) stream(pdf_array_get(ctx, contents, i));
        else if (contents) stream(contents);
        if (contents) content(contents, defaults);
        additionalActions(get(p, "AA"));

        const fz_rect printed = bleed ? box(bleed) : trim ? box(trim) : art ? box(art) : crop;
        pdf_obj* annots = get(p, "Annots");
        for (int i = 0; i < pdf_array_len(ctx, annots) && spend(0); ++i) {
            pdf_obj* a = pdf_array_get(ctx, annots, i);
            const std::string type = name(get(a, "Subtype"));
            const fz_rect r = box(get(a, "Rect"));
            const bool onArea = r.x0 < printed.x1 && r.x1 > printed.x0 && r.y0 < printed.y1 && r.y1 > printed.y0;
            if (onArea && type != "Popup" && type != "PrinterMark" && type != "TrapNet")
                add("X18", "A " + (type.empty() ? std::string("unknown") : type) + " annotation lies on the printed area");
            action(get(a, "A"), 0);
            additionalActions(get(a, "AA"));
            appearance(get(get(a, "AP"), "N"), 0);
        }
    }

    void outputIntent(pdf_obj* root) {
        pdf_obj* intents = get(root, "OutputIntents");
        pdf_obj* found = nullptr;
        int count = 0;
        for (int i = 0; i < pdf_array_len(ctx, intents); ++i) {
            pdf_obj* oi = pdf_array_get(ctx, intents, i);
            if (name(get(oi, "S")) != "GTS_PDFX") continue;
            found = oi;
            ++count;
        }
        if (count != 1) {
            add("X04", count ? "There is more than one PDF/X output intent" : "There is no PDF/X output intent");
            notChecked("X05", "There is not exactly one PDF/X output intent.");
            notChecked("X06", "There is not exactly one PDF/X output intent.");
            return;
        }
        if (text(get(found, "OutputConditionIdentifier")).empty())
            add("X04", "The output intent has no OutputConditionIdentifier");
        pdf_obj* profile = get(found, "DestOutputProfile");
        std::string data;
        if (!pdf_is_stream(ctx, profile)) add("X05", "The output intent holds no ICC profile");
        else if (!bytes(profile, &data)) add("X05", "The ICC profile cannot be read");
        else if (data.size() < 128 || data.compare(36, 4, "acsp") != 0) add("X05", "The embedded data is not an ICC profile");
        else {
            if (data.compare(12, 4, "prtr") != 0) add("X05", "The ICC profile is not an output (printer) profile");
            const std::string space = data.substr(16, 4);
            intent = space == "GRAY" ? Gray : space == "RGB " ? Rgb : space == "CMYK" ? Cmyk : -1;
            if (intent < 0) add("X05", "The ICC profile is not for Gray, RGB or CMYK");
        }
        if (intent < 0) notChecked("X06", "The output colour space is unknown.");
    }

    /** Value of an XMP property, written as an element or as an attribute. */
    static std::string xmp(const std::string& x, const std::string& property) {
        for (std::size_t at = x.find(property); at != std::string::npos; at = x.find(property, at + 1)) {
            std::size_t i = at + property.size();
            if (i >= x.size() || (at && x[at - 1] == '/')) continue;
            if (x[i] == '=' && i + 1 < x.size()) {
                const std::size_t end = x.find(x[i + 1], i + 2);
                if (end != std::string::npos) return x.substr(i + 2, end - i - 2);
            } else if (x[i] == '>') {
                // Skip nested elements such as rdf:Alt and rdf:li to the first text.
                const std::size_t close = x.find("</" + property, i);
                while (i < close && i < x.size() && x[i] == '>') {
                    const std::size_t next = x.find_first_not_of(" \t\r\n", i + 1);
                    if (next == std::string::npos) break;
                    if (x[next] != '<') return x.substr(next, x.find('<', next) - next);
                    i = x.find('>', next);
                }
            }
        }
        return "";
    }

    static std::string unescape(std::string s) {
        const std::pair<const char*, const char*> entities[] = {
            {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};
        for (const auto& e : entities)
            for (std::size_t at = s.find(e.first); at != std::string::npos; at = s.find(e.first, at + 1))
                s.replace(at, std::strlen(e.first), e.second);
        return s;
    }

    void metadata(pdf_obj* root, pdf_obj* info) {
        pdf_obj* stm = get(root, "Metadata");
        std::string x;
        if (!pdf_is_stream(ctx, stm)) {
            add("X01", "There is no XMP metadata, so the file does not claim PDF/X-4");
            add("X02", "There is no XMP metadata");
            return;
        }
        if (!bytes(stm, &x) || x.find('\0') != std::string::npos) {
            notChecked("X01", "The metadata could not be read as UTF-8.");
            notChecked("X02", "The metadata could not be read as UTF-8.");
            return;
        }
        const std::string claim = xmp(x, "pdfxid:GTS_PDFXVersion");
        if (claim != "PDF/X-4")
            add("X01", claim.empty() ? "The metadata has no PDF/X version" : "The metadata says \"" + claim + "\"");
        for (const char* key : {"xmp:CreateDate", "xmp:ModifyDate", "xmp:MetadataDate", "dc:title", "xmpMM:DocumentID"})
            if (xmp(x, key).empty()) add("X02", std::string(key) + " is missing");
        const std::string title = text(get(info, "Title"));
        if (!title.empty() && unescape(xmp(x, "dc:title")) != title) add("X02", "The title differs between XMP and Info");
        const std::string trapped = xmp(x, "pdf:Trapped");
        if (!trapped.empty() && trapped != name(get(info, "Trapped")))
            add("X02", "The trapped entry differs between XMP and Info");
    }

    void document() {
        page = -1;
        pdf_obj* trailer = pdf_trailer(ctx, doc);
        pdf_obj* root = get(trailer, "Root");
        pdf_obj* info = get(trailer, "Info");
        if (get(trailer, "Encrypt")) add("X16", "The file is encrypted");
        if (pdf_array_len(ctx, get(trailer, "ID")) != 2) add("X03", "The trailer has no document ID");
        metadata(root, info);
        outputIntent(root);
        const std::string trapped = name(get(info, "Trapped"));
        if (trapped != "True" && trapped != "False")
            add("X11", trapped.empty() ? "The Info dictionary has no Trapped entry" : "Trapped is \"" + trapped + "\"");
        if (get(get(root, "AcroForm"), "XFA")) add("X20", "The document has an XFA form");
        const int version = pdf_version(ctx, doc);
        if (version > 16)
            add("X21", "The file is PDF " + std::to_string(version / 10) + "." + std::to_string(version % 10), PdfxState::Warning);
        action(get(root, "OpenAction"), 0);  // an array here is a destination, not an action
        additionalActions(get(root, "AA"));
        if (get(get(root, "Names"), "JavaScript")) add("X19", "The document holds named JavaScript");
        std::vector<pdf_obj*> outline = {get(get(root, "Outlines"), "First")};
        std::set<int> visited;
        while (!outline.empty()) {
            pdf_obj* item = outline.back();
            outline.pop_back();
            if (!pdf_is_dict(ctx, item) || !visited.insert(pdf_to_num(ctx, item)).second || !spend(0)) continue;
            action(get(item, "A"), 0);
            outline.push_back(get(item, "Next"));
            outline.push_back(get(item, "First"));
        }
    }
};

}  // namespace
#endif

bool checkPdfx4(const std::string& path, const std::atomic<bool>* cancel, const std::function<void(int, int)>& progress,
                PdfxResult* result, std::string* error) {
    *result = PdfxResult();
    if (error) error->clear();
#if !PDFFIX_HAVE_MUPDF
    (void)path, (void)cancel, (void)progress;
    if (error) *error = "LibreXpress was built without libmupdf.";
    return false;
#else
    for (const RuleText& t : kRules) {
        PdfxRule rule{t.id, t.clause, t.title, t.id[0] == 'S' ? PdfxState::NotChecked : PdfxState::Passed, t.note, {}};
        result->rules.push_back(rule);
    }
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        if (error) *error = "The file could not be read, so it was not checked.";
        return false;
    }
    pdf_document* doc = nullptr;
    bool ok = true;
    fz_var(doc);
    fz_var(ok);
    Check check;
    check.ctx = ctx;
    check.out = result;
    check.cancel = cancel;
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path.c_str());
        if (pdf_needs_password(ctx, doc)) fz_throw(ctx, FZ_ERROR_ARGUMENT, "password");
        result->pageCount = pdf_count_pages(ctx, doc);
        if (result->pageCount <= 0) fz_throw(ctx, FZ_ERROR_FORMAT, "no pages");
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        ok = false;
    }
    if (ok) {
        check.doc = doc;
        fz_try(ctx) {
            check.document();
            for (int i = 0; i < result->pageCount && !(cancel && cancel->load()); ++i) {
                check.onePage(i);
                if (progress) progress(i + 1, result->pageCount);
            }
            result->repaired = pdf_was_repaired(ctx, doc) != 0;
        }
        fz_catch(ctx) {
            fz_report_error(ctx);
            result->incomplete = true;
        }
        result->cancelled = cancel && cancel->load();
        // A rule that did not see the whole file is never a pass.
        if (result->cancelled || result->incomplete) {
            for (PdfxRule& r : result->rules)
                check.notChecked(r.id.c_str(), result->cancelled ? "The check was cancelled." : "Part of the file could not be read.");
        }
    } else if (error) {
        *error = "The file could not be read, so it was not checked.";
    }
    pdf_drop_document(ctx, doc);
    fz_drop_context(ctx);
    return ok;
#endif
}

}  // namespace pdffix
