// PDF/X-4 check: acceptance tests PX-01 to PX-08 of docs/prepress/PDFX4_CHECK_SPEC.md. Every file is built here: one
// clean file, and the same file with one thing broken.
#include "PdfxCheck.h"

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace {
using namespace pdffix;
namespace fs = std::filesystem;

int failures = 0;
std::string test = "setup";
#define CHECK(x) do { if (!(x)) { ++failures; std::fprintf(stderr, "FAIL %s, line %d: %s\n", test.c_str(), __LINE__, #x); } } while (0)
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s, line %d: %s\n", test.c_str(), __LINE__, #x); std::exit(1); } } while (0)

struct Folder {
    fs::path path = fs::temp_directory_path() / ("pdfx_check_test_" + std::to_string(std::rand()));
    Folder() { fs::remove_all(path); REQUIRE(fs::create_directory(path)); }
    ~Folder() { std::error_code ignored; fs::remove_all(path, ignored); }
};

// The parts of one file. Objects 1-7 are fixed; extra objects start at 8.
struct Parts {
    std::string version = "1.6";
    std::string catalog = "/OutputIntents [5 0 R] /Metadata 6 0 R";
    std::string page = "/MediaBox [0 0 200 200] /TrimBox [10 10 190 190]";
    std::string resources;
    std::string content = "0 0 0 1 k 20 20 50 50 re f";
    std::string intent = "/Type /OutputIntent /S /GTS_PDFX /OutputConditionIdentifier (FOGRA39) /DestOutputProfile 7 0 R";
    std::string xmp =
        "<x:xmpmeta xmlns:x='adobe:ns:meta/'><rdf:RDF><rdf:Description pdfxid:GTS_PDFXVersion='PDF/X-4' "
        "xmp:CreateDate='2026-12-29' xmp:ModifyDate='2026-12-29' xmp:MetadataDate='2026-12-29' "
        "xmpMM:DocumentID='uuid:1'><dc:title><rdf:Alt><rdf:li xml:lang='x-default'>A &amp; B</rdf:li></rdf:Alt>"
        "</dc:title></rdf:Description></rdf:RDF></x:xmpmeta>";
    std::string info = "/Title (A & B) /Trapped /False";
    std::string trailer = "/ID [<01> <01>]";
    std::string space = "CMYK";
    std::vector<std::string> extra;
};

std::string stream(const std::string& dict, const std::string& data) {
    return "<< " + dict + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
}

std::string build(const Parts& p) {
    std::string icc(128, '\0');
    icc.replace(12, 4, "prtr");
    icc.replace(16, 4, p.space);
    icc.replace(36, 4, "acsp");
    std::vector<std::string> objects = {
        "<< /Type /Catalog /Pages 2 0 R " + p.catalog + " >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /Contents 4 0 R /Resources << " + p.resources + " >> " + p.page + " >>",
        stream("", p.content),
        "<< " + p.intent + " >>",
        stream("/Type /Metadata /Subtype /XML", p.xmp),
        stream("/N 4", icc),
    };
    objects.insert(objects.end(), p.extra.begin(), p.extra.end());
    objects.push_back("<< " + p.info + " >>");
    std::string out = "%PDF-" + p.version + "\n";
    std::vector<std::size_t> at;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        at.push_back(out.size());
        out += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const std::size_t xref = out.size();
    out += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (std::size_t o : at) {
        char line[32];
        std::snprintf(line, sizeof(line), "%010zu 00000 n \n", o);
        out += line;
    }
    out += "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R /Info " +
           std::to_string(objects.size()) + " 0 R " + p.trailer + " >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return out;
}

std::string write(const std::string& bytes) {
    static const Folder folder;
    static int number = 0;
    const auto path = folder.path / ("file_" + std::to_string(++number) + ".pdf");
    std::ofstream(path, std::ios::binary) << bytes;
    return path.u8string();
}
std::string read(const std::string& path) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

PdfxResult run(const Parts& p) {
    PdfxResult result;
    std::string error;
    REQUIRE(checkPdfx4(write(build(p)), nullptr, {}, &result, &error));
    CHECK(!result.repaired);
    CHECK(!result.incomplete);
    return result;
}

/** Exactly `id` fails or warns. */
void only(const char* name, const Parts& p, const std::string& id, PdfxState state = PdfxState::Failed) {
    test = name;
    for (const PdfxRule& r : run(p).rules) {
        const bool bad = r.state == PdfxState::Failed || r.state == PdfxState::Warning;
        if (r.id == id ? r.state != state : bad) {
            ++failures;
            std::fprintf(stderr, "FAIL %s: %s is %s%s%s\n", name, r.id.c_str(), pdfxStateName(r.state),
                         r.findings.empty() ? "" : ": ", r.findings.empty() ? "" : r.findings[0].message.c_str());
        }
    }
}

void replace(std::string& s, const std::string& from, const std::string& to) {
    const auto at = s.find(from);
    REQUIRE(at != std::string::npos);
    s.replace(at, from.size(), to);
}
}  // namespace

int main() {
    test = "PX-01";
    {
        const PdfxResult r = run(Parts{});
        for (const PdfxRule& rule : r.rules) {
            const bool later = rule.id[0] == 'S';
            if (rule.state != (later ? PdfxState::NotChecked : PdfxState::Passed)) {
                ++failures;
                std::fprintf(stderr, "FAIL PX-01: %s is %s%s\n", rule.id.c_str(), pdfxStateName(rule.state),
                             rule.findings.empty() ? "" : (": " + rule.findings[0].message).c_str());
            }
        }
        CHECK(pdfxSummary(r).find("not a certification") != std::string::npos);
        CHECK(formatPdfxText(r).find("conforms") == std::string::npos);
    }

    Parts p;
    replace(p.xmp, "PDF/X-4'", "PDF/X-4p'");
    only("X01", p, "X01");
    p = {};
    replace(p.xmp, "xmp:ModifyDate='2026-12-29'", "");
    only("X02 missing", p, "X02");
    p = {};
    p.info = "/Title (Other) /Trapped /False";
    only("X02 title", p, "X02");
    p = {};
    p.trailer = "";
    only("X03", p, "X03");
    p = {};
    p.catalog = "/OutputIntents [5 0 R 5 0 R] /Metadata 6 0 R";
    test = "X04 two intents";
    CHECK(run(p).rule("X04")->state == PdfxState::Failed);
    CHECK(run(p).rule("X06")->state == PdfxState::NotChecked);
    p = {};
    replace(p.intent, "/DestOutputProfile 7 0 R", "");
    only("X05", p, "X05");
    CHECK(run(p).rule("X06")->state == PdfxState::NotChecked);
    p = {};
    p.content = "1 0 0 rg 20 20 50 50 re f";
    only("X06 operator", p, "X06");
    p.resources = "/ColorSpace << /DefaultRGB [/CalRGB << /WhitePoint [1 1 1] >>] >>";
    test = "X06 default";
    CHECK(run(p).rule("X06")->state == PdfxState::Passed);
    p = {};
    p.content = "q 10 0 0 10 20 20 cm BI /W 1 /H 1 /BPC 8 /CS /RGB ID abc EI Q";
    only("X06 inline image", p, "X06");
    p = {};
    const std::string fn = "<< /FunctionType 2 /Domain [0 1] /N 1 /C0 [0 0 0 0] /C1 ";
    p.resources = "/ColorSpace << /A [/Separation /Gold /DeviceCMYK " + fn + "[0 0 1 0] >>] /B [/Separation /Gold /DeviceCMYK " +
                  fn + "[0 1 0 0] >>] >>";
    only("X07", p, "X07");
    p = {};
    p.resources = "/Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
    only("X08", p, "X08");
    p = {};
    p.resources = "/XObject << /Fm 8 0 R >>";
    p.extra = {stream("/Type /XObject /Subtype /Form /BBox [0 0 1 1] /Ref << /F (other.pdf) /Page 0 >>", "")};
    only("X09", p, "X09");
    p.extra = {stream("/Type /XObject /Subtype /Form /BBox [0 0 1 1] /Filter /LZWDecode", "\x80\x40\x40")};
    test = "X10";
    {
        PdfxResult r;
        std::string error;
        REQUIRE(checkPdfx4(write(build(p)), nullptr, {}, &r, &error));
        CHECK(r.rule("X10")->state == PdfxState::Failed);
    }
    p = {};
    p.info = "/Title (A & B)";
    only("X11", p, "X11");
    p = {};
    replace(p.page, "/TrimBox [10 10 190 190]", "");
    only("X12", p, "X12");
    p = {};
    p.page = "/MediaBox [0 0 200 200] /TrimBox [10 10 210 190]";
    only("X13", p, "X13");
    p = {};
    p.resources = "/ExtGState << /G << /TR /Identity >> >>";
    only("X14", p, "X14");
    p = {};
    p.resources = "/XObject << /P 8 0 R >>";
    p.extra = {stream("/Type /XObject /Subtype /PS", "showpage")};
    only("X15", p, "X15");
    p = {};
    p.resources = "/XObject << /I 8 0 R >>";
    p.extra = {stream("/Type /XObject /Subtype /Image /Width 1 /Height 1 /BitsPerComponent 8 /ColorSpace /DeviceGray /Alternates []", "a")};
    only("X17", p, "X17");
    p = {};
    p.page += " /Annots [<< /Type /Annot /Subtype /Text /Rect [50 50 60 60] >>]";
    only("X18", p, "X18");
    p = {};
    p.page += " /Annots [<< /Type /Annot /Subtype /Text /Rect [0 0 5 5] >>]";
    test = "X18 outside";
    CHECK(run(p).rule("X18")->state == PdfxState::Passed);
    p = {};
    p.catalog += " /OpenAction << /S /JavaScript /JS (app.alert\\(1\\)) >>";
    only("X19 script", p, "X19");
    p = {};
    p.catalog += " /OpenAction << /S /GoTo /D [3 0 R /Fit] >>";
    only("X19 action", p, "X19", PdfxState::Warning);
    p = {};
    p.catalog += " /AcroForm << /Fields [] /XFA [] >>";
    only("X20", p, "X20");
    p = {};
    p.version = "1.7";
    only("X21", p, "X21", PdfxState::Warning);

    // PX-03: the same forbidden item deeper down.
    const std::string font = "/Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
    const std::string form = "/Type /XObject /Subtype /Form /BBox [0 0 1 1] /Resources << " + font + " >>";
    p = {};
    p.resources = "/XObject << /Fm 8 0 R >>";
    p.extra = {stream(form, "")};
    only("PX-03 form", p, "X08");
    p.resources = "/Pattern << /P0 8 0 R >>";
    p.extra = {stream("/PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 1 1] /XStep 1 /YStep 1 /Resources << " + font + " >>", "")};
    only("PX-03 pattern", p, "X08");
    p.resources = "/ExtGState << /G << /SMask << /S /Luminosity /G 8 0 R >> >> >>";
    p.extra = {stream(form, "")};
    only("PX-03 soft mask", p, "X08");
    p = {};
    p.page += " /Annots [<< /Type /Annot /Subtype /Stamp /Rect [0 0 5 5] /AP << /N 8 0 R >> >>]";
    p.extra = {stream(form, "")};
    only("PX-03 annotation", p, "X08");

    test = "PX-04";  // opens without a password, but is encrypted
    {
        fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
        const std::string plain = write(build(Parts{}));
        const std::string locked = plain + ".enc.pdf";
        pdf_document* doc = pdf_open_document(ctx, plain.c_str());
        pdf_write_options options = pdf_default_write_options;
        options.do_encrypt = PDF_ENCRYPT_AES_128;
        std::snprintf(options.opwd_utf8, sizeof(options.opwd_utf8), "owner");
        pdf_save_document(ctx, doc, locked.c_str(), &options);
        pdf_drop_document(ctx, doc);
        fz_drop_context(ctx);
        PdfxResult r;
        std::string error;
        REQUIRE(checkPdfx4(locked, nullptr, {}, &r, &error));
        CHECK(r.rule("X16")->state == PdfxState::Failed);
    }

    test = "PX-05";
    {
        PdfxResult r;
        std::string error;
        CHECK(!checkPdfx4(write("not a pdf"), nullptr, {}, &r, &error));
        CHECK(!error.empty());
        const std::atomic<bool> cancel{true};
        REQUIRE(checkPdfx4(write(build(Parts{})), &cancel, {}, &r, &error));
        CHECK(r.cancelled);
        CHECK(r.count(PdfxState::Passed) == 0);
    }

    test = "PX-06";
    {
        const std::string path = write(build(Parts{}));
        const std::string before = read(path);
        PdfxResult r;
        std::string error;
        REQUIRE(checkPdfx4(path, nullptr, {}, &r, &error));
        CHECK(read(path) == before);
    }

    test = "PX-08";
    {
        p = {};
        p.resources = "/Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /A#3Cb#3E#2C#22c >> >>";
        const PdfxResult r = run(p);
        CHECK(formatPdfxHtml(r).find("A&lt;b&gt;,&quot;c") != std::string::npos);
        CHECK(formatPdfxCsv(r).find("A<b>,\"\"c") != std::string::npos);
    }

    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    else std::puts("All PDF/X-4 check tests passed.");
    return failures ? 1 : 0;
}
