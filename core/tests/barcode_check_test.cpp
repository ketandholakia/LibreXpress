// Barcode check: acceptance tests BC-01 to BC-18 of docs/prepress/BARCODE_CHECK_SPEC.md that need no window. The bars are
// drawn from barcodePattern(); ZXing, which does not know that function, must read the same number from them.
// Built again with a deliberate mistake: BARCODE_MUTANT names the test that must notice it, BARCODE_PART the part that runs.
#include "BarcodeCheck.h"
#include "export/ExportFileOps.h"
#include "export_tiff_test_support.h"

#include <mupdf/fitz.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>

namespace {
using namespace pdffix;
using Kind = FoundBarcode::Kind;
using Seen = FoundBarcode::Seen;
using Level = BarcodeFinding::Level;
namespace fs = std::filesystem;

std::string test = "setup";
int failures = 0;
std::map<std::string, int> failuresOf;
void failed(int line, const std::string& what) {
    ++failures;
    ++failuresOf[test];
    std::fprintf(stderr, "FAIL %s, line %d: %s\n", test.c_str(), line, what.c_str());
}
#define CHECK(x) do { if (!(x)) failed(__LINE__, #x); } while (0)
#define REQUIRE(x) do { if (!(x)) { failed(__LINE__, #x); std::exit(1); } } while (0)

struct Folder {
    fs::path path = fs::temp_directory_path() / ("barcode_check_test_" + std::to_string(pexport::currentProcessId()));
    Folder() { fs::remove_all(path); REQUIRE(fs::create_directory(path)); }
    ~Folder() { std::error_code ignored; fs::remove_all(path, ignored); }
};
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
bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

constexpr double kMm = 72 / 25.4, kX = 0.33 * kMm, kPi = 3.14159265358979;
const std::string kNumber = "5901234123457", kBlack = "0 0 0 1 k ";
std::string num(double v) {
    char out[40];
    std::snprintf(out, sizeof(out), "%.5f ", v);
    return out;
}
std::string rect(double x, double y, double w, double h) { return num(x) + num(y) + num(w) + num(h) + "re "; }
/** The first bar begins at x; y is the bottom of the bars, in PDF coordinates. */
std::string bars(const std::string& pattern, double x, double y, double module = kX, double height = 22.85 * kMm, double reduction = 0) {
    std::string out;
    for (size_t i = 0, end; i < pattern.size(); i = end) {
        for (end = i; end < pattern.size() && pattern[end] == pattern[i]; ++end) {}
        if (pattern[i] == '1') out += rect(x + i * module + reduction / 2, y, (end - i) * module - reduction, height);
    }
    return out + "f\n";
}
std::string ean(const std::string& number = kNumber, double x = 50, double y = 40, double module = kX, double height = 0, double reduction = 0) {
    return bars(barcodePattern(Kind::Ean13, number), x, y, module, height > 0 ? height : 22.85 * kMm * module / kX, reduction);
}
const std::string kSpaces = "/ColorSpace << /R " + tt::sepCs("Brand Red", "0 1 .9 0") + " /G " + tt::sepCs("Brand Green", ".9 0 1 0") + " /B " +
                            tt::sepCs("Brand Blue", "1 .7 0 0") + " >> /ExtGState << /O << /OP true /op true /OPM 1 >> >> /Font << /F << /Type /Font "
                            "/Subtype /Type1 /BaseFont /Helvetica >> >>";
std::string page(const std::string& content, double w = 200, double h = 140, const std::string& extra = "") {
    tt::MiniPdf file;
    file.page(content, kSpaces, "/MediaBox [0 0 " + num(w) + num(h) + "]", extra);
    return write(file.build());
}

BarcodeReport find(const std::string& path, const std::vector<double>& area = {}, int line = 0) {
    BarcodeSearch search;
    if (!area.empty()) {
        search.hasArea = true;
        std::copy(area.begin(), area.end(), search.areaPt);
    }
    BarcodeReport report;
    std::string error;
    if (!findBarcodes(path, search, {}, {}, &report, &error)) failed(line, "not checked: " + error);
    return report;
}
/** The one code of a page. */
FoundBarcode only(const std::string& path, int line, const std::vector<double>& area = {}) {
    const auto codes = find(path, area, line).codes;
    if (codes.size() == 1) return codes[0];
    std::string list;
    for (const auto& code : codes) list += std::string(" ") + barcodeKindName(code.kind) + " " + code.text;
    failed(line, std::to_string(codes.size()) + " codes:" + list);
    return {};
}
std::string judged(const FoundBarcode& code, BarcodeRules rules = {}) {
    std::string out;
    for (const auto& finding : judgeBarcode(code, rules)) out += (finding.level == Level::Error ? "E:" : finding.level == Level::Warning ? "W:" : "N:") + finding.text + "|";
    return out;
}
int errors(const FoundBarcode& code, BarcodeRules rules = {}) {
    int count = 0;
    for (const auto& finding : judgeBarcode(code, rules)) count += finding.level == Level::Error;
    return count;
}
bool near(double a, double b, double by) { return std::abs(a - b) <= by; }

/** A code with nothing wrong. */
FoundBarcode good(Kind kind = Kind::Ean13) {
    FoundBarcode code;
    code.kind = kind;
    code.text = kNumber;
    code.contrast = 0.95;
    code.measured = true;
    code.moduleMm = 0.33;
    code.heightMm = 22.85;
    code.left.modules = code.right.modules = 14;
    code.inks = {"Black"};
    return code;
}

void rules() {
    test = "patterns";
    CHECK(barcodePattern(Kind::Ean13, kNumber).size() == 95 && barcodePattern(Kind::Ean8, "96385074").size() == 67);
    CHECK(barcodePattern(Kind::UpcA, "036000291452") == barcodePattern(Kind::Ean13, "0036000291452"));
    CHECK(barcodePattern(Kind::UpcE, "04252614").size() == 51);
    for (const char* wrong : {"", "590123412345", "59012341234a7", "59012341234577"}) CHECK(barcodePattern(Kind::Ean13, wrong).empty());
    CHECK(barcodePattern(Kind::UpcE, "24252614").empty() && barcodePattern(Kind::QrCode, kNumber).empty());

    test = "BC-07";
    CHECK(judged(good()).empty());
    const auto sized = [](double percent) {
        auto code = good();
        code.moduleMm = 0.33 * percent / 100;
        code.heightMm = 100;
        return code;
    };
    CHECK(contains(judged(sized(79)), "E:The code is too small: 79.0%") && contains(judged(sized(201)), "E:The code is too large: 201.0%"));
    CHECK(errors(sized(80)) == 0 && contains(judged(sized(80)), "W:The code is smaller than 100%"));
    CHECK(judged(sized(100)).empty() && judged(sized(200)).empty());

    test = "BC-09";
    const struct { Kind kind; double left, right; } needs[] = {{Kind::Ean13, 11, 7}, {Kind::Ean8, 7, 7}, {Kind::UpcA, 9, 9}, {Kind::UpcE, 9, 7}};
    for (const auto& need : needs) {
        auto code = good(need.kind);
        code.left.modules = need.left;
        code.right.modules = need.right;
        CHECK(judged(code).empty());
        code.left.modules -= 0.1;
        CHECK(errors(code) == 1 && contains(judged(code), "on the left is too narrow"));
        code.left.pageEnds = true;
        CHECK(judged(code).empty());
        code.right.modules -= 0.1;
        CHECK(errors(code) == 1 && contains(judged(code), "on the right is too narrow"));
    }

    test = "BC-16";
    BarcodeRules rules;
    for (const char* same : {"5901234123457", "5 901234 123457", "05901234123457"}) {
        rules.expected = same;
        CHECK(judged(good(), rules).empty());
    }
    for (const char* other : {"5901234123458", "590123412345", "abc"}) {
        rules.expected = other;
        CHECK(errors(good(), rules) == 1 && contains(judged(good(), rules), "not the expected one"));
    }
    auto small = good(Kind::UpcE);
    small.text = "04252614";
    rules.expected = "042100005264";
    CHECK(judged(small, rules).empty());
    for (const auto& [shortOne, whole] : std::map<std::string, std::string>{{"01234531", "012300000451"}, {"01234543", "012340000053"}, {"01234565", "012345000065"}}) {
        small.text = shortOne;
        rules.expected = whole;
        CHECK(judged(small, rules).empty());
    }
    // Other kinds: the same text or a warning, and never silence.
    auto other39 = good(Kind::Code39);
    other39.measured = false;
    other39.text = "890123450003";
    rules.expected = "890123450002";
    CHECK(errors(other39, rules) == 0 && contains(judged(other39, rules), "W:The text is not the expected number (890123450002)"));
    rules.expected = "890123450003";
    CHECK(!contains(judged(other39, rules), "expected"));
    // GS1-128 (]C1): brackets may be left out when typing the expected number; in all other codes they must match.
    auto gs1 = good(Kind::Code128);
    gs1.measured = false;
    gs1.gs1 = true;
    gs1.text = "(01)09501101530003";
    rules.expected = "0109501101530003";
    CHECK(!contains(judged(gs1, rules), "expected"));
    rules.expected = "(01)09501101530003";
    CHECK(!contains(judged(gs1, rules), "expected"));
    rules.expected = "0109501101530004";
    CHECK(errors(gs1, rules) == 0 && contains(judged(gs1, rules), "W:The text is not the expected number (0109501101530004)"));
    gs1.gs1 = false;
    rules.expected = "0109501101530003";
    CHECK(errors(gs1, rules) == 0 && contains(judged(gs1, rules), "W:The text is not the expected number (0109501101530003)"));
    rules.expected = "(01)09501101530003";
    CHECK(!contains(judged(gs1, rules), "expected"));
    CHECK(judged(good(Kind::QrCode), rules) == "N:The content was not compared with the expected number.|" && judged(good(Kind::DataMatrix)).empty());
    // Unmeasured EAN/UPC warns with the clearer explanation.
    auto uneven = good(Kind::Ean13);
    uneven.measured = false;
    CHECK(contains(judged(uneven), "W:The bar widths are uneven, so size, quiet zones and height were not measured. Check them yourself. A low-resolution image can cause this."));

    test = "BC-20";  // the measured contrast decides about red light, not the picture that could be read
    auto plateOnly = good(Kind::Code39);
    plateOnly.measured = false;
    plateOnly.seen = Seen::OnePlate;
    plateOnly.plate = "Black";
    plateOnly.contrast = 0.92;
    CHECK(errors(plateOnly) == 0 && contains(judged(plateOnly), "W:The code is hard to read") && contains(judged(plateOnly), "on the Black plate"));
    plateOnly.contrast = 0.1;
    CHECK(errors(plateOnly) == 1 && contains(judged(plateOnly), "E:A scanner with red light would probably not see this code") &&
          !contains(judged(plateOnly), "hard to read"));

    test = "limits";
    CHECK(contains(judged(good(Kind::Itf)), "N:This kind") && contains(judged(good(Kind::Code39)), "N:This kind") && judged(good(Kind::Code128)).empty());
    auto code = good();
    code.contrast = 0.39;
    CHECK(errors(code) == 1);
    code.contrast = 0.59;
    CHECK(errors(code) == 0 && contains(judged(code), "W:The contrast"));
    code = good();
    code.reductionMm = -0.02;
    CHECK(contains(judged(code), "W:The bars are 0.020 mm too wide"));
    code.reductionMm = 0.10;
    CHECK(judged(code).empty());
    code.reductionMm = 0.12;
    CHECK(contains(judged(code), "more than a third"));
    code = good();
    code.heightMm = 15;
    CHECK(contains(judged(code), "W:The bars are low: 15.0 mm. The full height for this size is 22.9 mm") ||
          contains(judged(code), "is 22.8 mm"));
    code.heightMm = 0;
    CHECK(judged(code).empty());
    test = "BC-02";
    for (const double angle : {0.0, 90.0, 180.0, 270.0}) {
        code = good();
        code.angle = angle;
        BarcodeRules across;
        across.webRunsDown = false;
        const bool standing = angle == 0 || angle == 180;
        CHECK(contains(judged(code), "across the web") == !standing && contains(judged(code, across), "across the web") == standing);
        CHECK(!contains(judged(code), "slanted"));
    }
    code.angle = 5;
    CHECK(contains(judged(code), "slanted (5.0 degrees)"));
}

/** A code from MuPDF's own writer, as rectangles. */
std::string written(fz_barcode_type type, const char* text, double module, double x, double y, bool asImage, std::string* image) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    REQUIRE(ctx);
    fz_pixmap* pixels = nullptr;
    std::string out;
    fz_var(pixels);
    fz_try(ctx) pixels = fz_new_barcode_pixmap(ctx, type, text, 1, 0, 0, 0);
    fz_catch(ctx) failed(__LINE__, fz_caught_message(ctx));
    if (pixels) {
        const auto dark = [&](int px, int py) { return pixels->samples[static_cast<ptrdiff_t>(py) * pixels->stride + px * pixels->n] < 128; };
        if (asImage) {
            *image = "BI /W " + std::to_string(pixels->w * 3) + " /H " + std::to_string(pixels->h * 3) + " /BPC 8 /CS /DeviceGray /F /AHx ID ";
            for (int row = 0; row < pixels->h * 3; ++row)
                for (int column = 0; column < pixels->w * 3; ++column) *image += dark(column / 3, row / 3) ? "00" : "FF";
            *image += "> EI";
            out = "q " + num(pixels->w * module) + "0 0 " + num(pixels->h * module) + num(x) + num(y) + "cm " + *image + " Q\n";
        } else {
            for (int row = 0; row < pixels->h; ++row)
                for (int column = 0, end; column < pixels->w; column = end) {
                    for (end = column; end < pixels->w && dark(end, row) == dark(column, row); ++end) {}
                    if (dark(column, row)) out += rect(x + column * module, y + (pixels->h - 1 - row) * module, (end - column) * module, module * 1.0001);
                }
            out += "f\n";
        }
        fz_drop_pixmap(ctx, pixels);
    }
    fz_drop_context(ctx);
    return out;
}

void kinds() {
    test = "BC-01";
    const struct { Kind kind; const char* text; } family[] = {
        {Kind::Ean13, "5901234123457"}, {Kind::Ean13, "4006381333931"}, {Kind::Ean13, "9780201379624"}, {Kind::Ean13, "2112345678900"},
        {Kind::Ean13, "8711253001202"}, {Kind::Ean8, "96385074"}, {Kind::UpcA, "036000291452"}, {Kind::UpcE, "04252614"}, {Kind::UpcE, "01234565"}};
    for (const auto& [kind, text] : family) {
        const auto pattern = barcodePattern(kind, text);
        const auto code = only(page(kBlack + bars(pattern, 50, 40)), __LINE__);
        CHECK(code.kind == kind && code.text == text && code.measured && code.checkDigitRight);
        CHECK(near(code.moduleMm, 0.33, 0.0005) && near(code.reductionMm, 0, 0.0025) && near(code.heightMm, 22.85, 0.05));
        // The frame is exactly around the bars. The page is 140 pt high.
        const double x1 = 50 + pattern.size() * kX, top = 100 - 22.85 * kMm;
        const double expected[8] = {50, top, x1, top, x1, 100, 50, 100};
        for (int i = 0; i < 8; ++i) CHECK(near(code.cornersPt[i], expected[i], 0.15));
    }
    const struct { Kind kind; fz_barcode_type type; const char* text; double module; } others[] = {
        {Kind::Code128, FZ_BARCODE_CODE128, "Lot-4711", 0.9}, {Kind::Code39, FZ_BARCODE_CODE39, "LOT4711", 0.9}, {Kind::Itf, FZ_BARCODE_ITF, "15400141288763", 1.2},
        {Kind::QrCode, FZ_BARCODE_QRCODE, "https://example.com/a", 1.5}, {Kind::DataMatrix, FZ_BARCODE_DATAMATRIX, "Lot-4711", 1.5}};
    for (const auto& [kind, type, text, module] : others)
        for (const bool asImage : {false, true}) {
            std::string image;
            const auto code = only(page(kBlack + written(type, text, module, 60, 40, asImage, &image), 320, 160), __LINE__);
            CHECK(code.kind == kind && code.text == text && !code.measured && !code.gs1 && code.contrast > 0.8);
            CHECK(code.inks == std::vector<std::string>{"Black"});
            if (code.kind != kind) std::printf("  %s, image %d\n", barcodeKindName(kind), asImage);
        }

    // GS1-128 with Start C + FNC1 (ISO/IEC 15417) encoding (01)09501101530003: reader must set gs1 = true (]C1).
    {
        static const char* const kC128[] = {
            "11011001100", "11001101100", "11001100110", "10010011000", "10010001100", "10001001100", "10011001000",
            "10011000100", "10001100100", "11001001000", "11001000100", "11000100100", "10110011100", "10011011100",
            "10011001110", "10111001100", "10011101100", "10011100110", "11001110010", "11001011100", "11001001110",
            "11011100100", "11001110100", "11101101110", "11101001100", "11100101100", "11100100110", "11101100100",
            "11100110100", "11100110010", "11011011000", "11011000110", "11000110110", "10100011000", "10001011000",
            "10001000110", "10110001000", "10001101000", "10001100010", "11010001000", "11000101000", "11000100010",
            "10110111000", "10110001110", "10001101110", "10111011000", "10111000110", "10001110110", "11101110110",
            "11010001110", "11000101110", "11011101000", "11011100010", "11011101110", "11101011000", "11101000110",
            "11100010110", "11101101000", "11101100010", "11100011010", "11101111010", "11001000010", "11110001010",
            "10100110000", "10100001100", "10010110000", "10010000110", "10000101100", "10000100110", "10110010000",
            "10110000100", "10011010000", "10011000010", "10000110100", "10000110010", "11000010010", "11001010000",
            "11110111010", "11000010100", "10001111010", "10100111100", "10010111100", "10010011110", "10111100100",
            "10011110100", "10011110010", "11110100100", "11110010100", "11110010010", "11011011110", "11011110110",
            "11110110110", "10101111000", "10100011110", "10001011110", "10111101000", "10111100010", "11110101000",
            "11110100010", "10111011110", "10111101110", "11101011110", "11110101110", "11010000100", "11010010000",
            "11010011100"};
        const int symbols[] = {105, 102, 1, 9, 50, 11, 1, 53, 0, 3};  // Start C, FNC1, 0109501101530003
        int sum = symbols[0];
        std::string pattern = kC128[symbols[0]];
        for (size_t i = 1; i < std::size(symbols); ++i) {
            sum += symbols[i] * static_cast<int>(i);
            pattern += kC128[symbols[i]];
        }
        pattern += kC128[sum % 103];
        pattern += "1100011101011";  // Stop
        const auto code = only(page(kBlack + bars(pattern, 40, 40, 1.0, 30), 260, 110), __LINE__);
        CHECK(code.kind == Kind::Code128 && code.gs1 && code.text == "(01)09501101530003");
        BarcodeRules rules;
        rules.expected = "0109501101530003";
        CHECK(!contains(judged(code, rules), "expected"));
        rules.expected = "(01)09501101530003";
        CHECK(!contains(judged(code, rules), "expected"));
        rules.expected = "0109501101530004";
        CHECK(contains(judged(code, rules), "W:The text is not the expected number (0109501101530004)"));
    }

    test = "digits";  // ink spread correction of digits 1, 2, 7 and 8 in the standard: not a bar width reduction
    {
        std::string content = kBlack;
        // Digits 1 in set C have bars that are wider by 1/13 module. Drawn as the standard says, by hand, for one number.
        const std::string text = "0111111111116", p = barcodePattern(Kind::Ean13, text);
        std::vector<double> edges;
        for (size_t i = 0; i <= p.size(); ++i)
            if ((i ? p[i - 1] : '0') != (i < p.size() ? p[i] : '0')) edges.push_back(double(i));
        const auto shift = [&](double begin, double by) {
            int inside = 0;
            for (double& edge : edges)
                if (edge > begin + .5 && edge < begin + 6.5 && ++inside != 2) edge += by;
        };
        for (int i = 0; i < 6; ++i) shift(3 + 7 * i, 1 / 13.0);       // set A: thin bars, wide spaces
        for (int i = 0; i < 5; ++i) shift(50 + 7 * i, 1 / 13.0);      // set C: wide bars, thin spaces
        for (size_t i = 0; i < edges.size(); i += 2) content += rect(50 + edges[i] * kX, 40, (edges[i + 1] - edges[i]) * kX, 22.85 * kMm);
        const auto code = only(page(content + "f"), __LINE__);
        CHECK(code.measured && near(code.reductionMm, 0, 0.0025) && near(code.moduleMm, 0.33, 0.0005));
    }

    test = "BC-02";
    for (const int angle : {0, 90, 180, 270, 3, 20}) {
        const double a = angle * kPi / 180;  // clockwise on the page
        const auto code = only(page("q " + num(std::cos(a)) + num(-std::sin(a)) + num(std::sin(a)) + num(std::cos(a)) + "100 100 cm " + kBlack +
                                    ean(kNumber, -47.5 * kX, -30) + "Q", 200, 200), __LINE__);
        CHECK(code.text == kNumber && near(code.angle, angle, 0.05) && near(code.moduleMm, 0.33, 0.0006) && near(code.heightMm, 22.85, 0.1));
    }
    for (const int turned : {90, 180, 270}) {
        const auto code = only(page(kBlack + ean(), 200, 140, "/Rotate " + std::to_string(turned)), __LINE__);
        CHECK(near(code.angle, turned, 0.05) && near(code.moduleMm, 0.33, 0.0005));
    }

    test = "BC-06";
    const auto wrong = only(page(kBlack + ean("5901234123458")), __LINE__);
    CHECK(!wrong.checkDigitRight && wrong.text == "5901234123458" && contains(judged(wrong), "E:The check digit is wrong."));
}

void colours() {
    const auto behind = [](const std::string& ink) { return ink + " 0 0 200 140 re f "; };
    const struct { const char* id; std::string ink, paper; Seen seen; bool isError; const char* bar; } cases[] = {
        {"BC-03", "0 1 0 0 k ", "", Seen::AllInks, true, "Magenta"},       {"BC-03", "0 0 1 0 k ", "", Seen::AllInks, true, "Yellow"},
        {"BC-03", "/R cs 1 scn ", "", Seen::AllInks, true, "Brand Red"},   {"BC-15", "/B cs 1 scn ", "", Seen::Scanner, false, "Brand Blue"},
        {"BC-04", kBlack, behind("/R cs 1 scn"), Seen::Scanner, false, "Black"}, {"BC-04", "/O gs " + kBlack, behind("/G cs 1 scn"), Seen::OnePlate, true, "Black"},
        {"BC-15", "/B cs 1 scn ", behind("0 0 1 0 k"), Seen::Scanner, false, "Brand Blue"},
        {"BC-15", "1 0 0 0 k ", "", Seen::Scanner, false, "Cyan"}};
    for (const auto& c : cases) {
        test = c.id;
        const auto code = only(page(c.paper + c.ink + ean()), __LINE__);
        CHECK(code.text == kNumber && code.measured && code.seen == c.seen && (errors(code) > 0) == c.isError);
        CHECK(code.inks == std::vector<std::string>{c.bar});
        CHECK((code.contrast < 0.4) == c.isError);
    }
    CHECK(near(only(page("0 0 0 .3 k 0 0 200 140 re f " + kBlack + ean()), __LINE__).contrast, 0.67, 0.05));

    test = "BC-05";
    const auto white = only(page(behind("0 0 0 1 k") + "0 0 0 0 k " + ean()), __LINE__);
    CHECK(white.text == kNumber && white.inverted && white.inks == std::vector<std::string>{"Black"} && contains(judged(white), "E:The bars are lighter"));

    test = "white";
    tt::MiniPdf withWhite;
    withWhite.page("/W cs 1 scn 0 0 200 140 re f /O gs " + kBlack + ean(), kSpaces.substr(0, 14) + " /W " + tt::sepCs("Opaque White", "0 0 0 0") + kSpaces.substr(14), "/MediaBox [0 0 200 140]");
    const auto clear = find(write(withWhite.build()));
    CHECK(clear.codes.size() == 1 && clear.whiteInk == "Opaque White" && find(page(kBlack + ean())).whiteInk.empty());

    test = "BC-15";
    const auto rich = only(page(".6 .4 .4 1 k " + ean()), __LINE__);
    CHECK(near(rich.reductionMm, 0, 0.0025) && near(only(page("0 1 1 0 k " + ean()), __LINE__).reductionMm, 0, 0.0025));
    CHECK(rich.inks.size() == 4 && contains(judged(rich), "more than one ink (Cyan, Magenta, Yellow, Black)"));
    const auto over = only(page(behind("0 .2 0 0 k") + "/O gs " + kBlack + ean()), __LINE__);
    CHECK(over.inks == std::vector<std::string>{"Black"});
}

void sizes() {
    test = "BC-07";
    for (const double percent : {79.0, 80.0, 100.0, 200.0, 201.0}) {
        const double x = kX * percent / 100;
        const auto code = only(page(kBlack + ean(kNumber, 60, 40, x), 330, 240), __LINE__);
        CHECK(near(code.moduleMm, 0.33 * percent / 100, 0.001) && errors(code) == (percent < 80 || percent > 200) && near(code.reductionMm, 0, 0.004));
    }
    test = "BC-08";
    for (const double reduction : {-0.05, 0.05, 0.10}) {
        const auto code = only(page(kBlack + ean(kNumber, 50, 40, kX, 0, reduction * kMm)), __LINE__);
        CHECK(near(code.reductionMm, reduction, 0.002) && near(code.moduleMm, 0.33, 0.0005));
    }
    test = "BC-09";
    const double end = 50 + 95 * kX;
    for (const double modules : {11.0, 10.9, 7.0, 6.9}) {
        const auto left = only(page(kBlack + ean() + rect(0, 30, 50 - modules * kX, 90) + "f"), __LINE__);
        CHECK(near(left.left.modules, modules, 0.05) && !left.left.pageEnds && errors(left) == (modules < 11));
        const auto right = only(page(kBlack + ean() + rect(end + modules * kX, 30, 40, 90) + "f"), __LINE__);
        CHECK(near(right.right.modules, modules, 0.05) && errors(right) == (modules < 7));
    }
    const auto atEdge = only(page(kBlack + ean(kNumber, 5 * kX), 95 * kX + 25 * kX, 140), __LINE__, {0, 0, 200, 140});
    CHECK(atEdge.left.pageEnds && near(atEdge.left.modules, 5, 0.1) && errors(atEdge) == 0);
    test = "height";
    CHECK(near(only(page(kBlack + ean(kNumber, 50, 40, kX, 8 * kMm)), __LINE__).heightMm, 8, 0.05));

    test = "BC-10";
    const auto crowded = page(kBlack + ean() + rect(0, 30, 50 - 3 * kX, 90) + "f");
    CHECK(find(crowded).codes.empty());  // the reason for the marked area, and for the message
    const auto marked = only(crowded, __LINE__, {49, 30, end + 1, 105});
    CHECK(marked.text == kNumber && near(marked.left.modules, 3, 0.05) && errors(marked) == 1 && marked.widenedMm == 0);
    const auto generous = only(crowded, __LINE__, {30, 20, end + 20, 115});  // with a part of the neighbour in it
    CHECK(generous.text == kNumber && near(generous.left.modules, 3, 0.05) && errors(generous) == 1);
    const auto thin = only(page(kBlack + ean(kNumber, 50, 40, kX, 0, 0.2 * kMm)), __LINE__, {45, 30, end + 5, 105});
    CHECK(thin.text == kNumber && thin.widenedMm > 0 && near(thin.reductionMm, 0.2, 0.002) && contains(judged(thin), "only after making the bars"));
    for (const int angle : {40, 45, 50, 135, 315}) {
        const double a = angle * kPi / 180;
        const auto slanted = page("q " + num(std::cos(a)) + num(-std::sin(a)) + num(std::sin(a)) + num(std::cos(a)) + "100 100 cm " + kBlack +
                                  ean(kNumber, -47.5 * kX, -30) + "Q", 200, 200);
        const auto code = only(slanted, __LINE__, {30, 30, 170, 170});
        CHECK(code.text == kNumber && code.measured && near(code.angle, angle, 0.05) && near(code.moduleMm, 0.33, 0.0006) && errors(code) == 0);
    }
    test = "BC-11";
    CHECK(find(page("0 0 0 1 k BT /F 20 Tf 40 60 Td (No code) Tj ET"), {30, 30, 150, 110}).codes.empty());
}

/** Code 39 as some report programs write it: narrow and wide bars rounded to a grid of 0.75 pt, so that some have a wrong width. */
std::string gridCode39(const char* text, double x, double y, double height, double begin = 0) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    REQUIRE(ctx);
    fz_pixmap* pixels = nullptr;
    fz_var(pixels);
    fz_try(ctx) pixels = fz_new_barcode_pixmap(ctx, FZ_BARCODE_CODE39, text, 1, 0, 0, 0);
    fz_catch(ctx) failed(__LINE__, fz_caught_message(ctx));
    REQUIRE(pixels);
    std::vector<int> runs;  // begins with a bar
    bool bar = false;
    for (int px = 0; px < pixels->w; ++px) {
        const bool dark = pixels->samples[static_cast<ptrdiff_t>(pixels->h / 2) * pixels->stride + px * pixels->n] < 128;
        if (dark != bar) runs.push_back(0);
        bar = dark;
        if (!runs.empty()) ++runs.back();
    }
    if (!bar) runs.pop_back();
    fz_drop_pixmap(ctx, pixels);
    fz_drop_context(ctx);
    const int narrow = *std::min_element(runs.begin(), runs.end());
    const auto grid = [](double v) { return std::round(v / 0.75) * 0.75; };
    std::string out;
    double at = begin;
    for (size_t i = 0; i < runs.size(); ++i) {
        const double next = at + (runs[i] > narrow ? 3 : 1) * 0.785;
        if (i % 2 == 0) out += rect(x + grid(at), y, grid(next) - grid(at), height);
        at = next;
    }
    return out + "f\n";
}

/** Bars in RGB black print in all four process inks. */
void severalInks() {
    const std::vector<std::string> four = {"Cyan", "Magenta", "Yellow", "Black"};
    test = "BC-20";
    std::string content = "0 0 0 rg ";
    for (int i = 0; i < 8; ++i) content += gridCode39(("89012345000" + std::to_string(i + 1)).c_str(), 40 + i * 0.13, 20 + i * 45, 26, 0.30);
    const auto codes = find(page(content, 260, 400)).codes;
    int inRed = 0;
    CHECK(codes.size() == 8);
    for (const auto& code : codes) {
        CHECK(code.kind == Kind::Code39 && contains(code.text, "89012345000") && code.inks == four && code.contrast > 0.85 && !code.inverted);
        CHECK(errors(code) == 0 && !contains(judged(code), "red light would"));
        inRed += code.seen == Seen::Scanner;
    }
    CHECK(inRed >= 7);  // 3 when the inks are only multiplied
    // A rich black beside it must not hide a code in one ink.
    CHECK(only(page(".9 .8 .8 1 k 0 0 200 25 re f 1 0 0 0 k " + ean()), __LINE__).seen == Seen::Scanner);

    test = "BC-21";
    int read = 0;
    for (const char* ink : {"0 0 0 rg ", ".72 .67 .67 0 k ", ".72 0 0 0 k "}) {
        const auto one = page(ink + gridCode39("890123450001", 40, 40, 26), 260, 110);  // on the page from y = 44 to 70
        for (const double off : {-2.1, -1.0, 0.3, 1.4}) {
            const auto marked = find(one, {32 + off, 38 - off, 222 - off, 80 + off}).codes;
            read += static_cast<int>(marked.size());
            for (const auto& code : marked) {
                CHECK(code.text == "890123450001" && !code.inverted && !code.inks.empty() && code.contrast > 0.6);
                CHECK(!contains(judged(code), "lighter") && errors(code) == 0);
            }
        }
    }
    CHECK(read >= 9);
    // Codes that are lighter are still reported, on the page and in a marked area.
    std::string unused;
    const std::string light = "0 0 0 1 k 20 20 260 120 re f 0 0 0 0 k ";
    const struct { Kind kind; std::string code; } lighter[] = {
        {Kind::Code39, written(FZ_BARCODE_CODE39, "LOT4711", 0.9, 60, 50, false, &unused)},
        {Kind::Code128, written(FZ_BARCODE_CODE128, "Lot-4711", 0.9, 60, 50, false, &unused)},
        {Kind::QrCode, written(FZ_BARCODE_QRCODE, "https://example.com/a", 1.5, 60, 50, false, &unused)}};
    for (const auto& [kind, drawn] : lighter)
        for (const std::vector<double>& area : {std::vector<double>{}, {25, 25, 275, 135}, {10, 10, 290, 150}}) {
            const auto code = only(page(light + drawn, 300, 160), __LINE__, area);
            CHECK(code.kind == kind && code.inverted && code.contrast > 0.85 && contains(judged(code), "W:The code is lighter"));
        }
}

/** A reader can return a valid number that is not there. Only the one that fits the bars counts. */
void wrongReadings() {
    test = "BC-12";
    for (const char* ink : {"0 0 0 1 k ", "0 1 1 0 k "})
        for (const double reduction : {-0.10, 0.05, 0.10, 0.13})
            for (const char* number : {"5901234123457", "4006381333931", "9780201379624"})
                for (const auto& code : find(page(ink + ean(number, 50, 40, kX, 0, reduction * kMm))).codes) {
                    CHECK(code.text == number);
                    CHECK(near(code.reductionMm, reduction, 0.003));
                }
}

void places() {
    test = "BC-13";
    std::string many = kBlack;
    for (int row = 0; row < 6; ++row)
        for (int column = 0; column < 5; ++column) many += ean(kNumber, 30 + column * 200, 30 + row * 120);
    const auto all = find(page(many, 1010, 740)).codes;
    CHECK(all.size() == 30 && std::all_of(all.begin(), all.end(), [](const auto& code) { return code.measured && code.text == kNumber; }));
    // A page of two parts, with codes along the whole border.
    std::string border = kBlack;
    for (int i = 0; i < 9; ++i) border += ean(kNumber, 560 + i * 37, 40 + i * 110);
    const auto along = find(page(border, 1200, 1100)).codes;
    CHECK(along.size() == 9 && std::all_of(along.begin(), along.end(), [](const auto& code) { return code.measured; }));

    test = "BC-14";
    std::string noise = kBlack + "BT /F 9 Tf 20 120 Td (Ordinary text with numbers 5901234123457) Tj ET ";
    for (int i = 0; i < 40; ++i) noise += rect(20 + i * 4, 20, 2, 60);
    const auto nothing = find(page(noise + "f /R cs 1 scn 20 90 60 20 re f"));
    CHECK(nothing.codes.empty() && !nothing.pageDamaged && !nothing.cancelled);
    CHECK(find(page("")).codes.empty());

    test = "BC-17";
    BarcodeReport report;
    std::string error;
    CancellationSource source;
    source.requestCancel();
    CHECK(findBarcodes(page(kBlack + ean()), {}, source.token(), {}, &report, &error) && report.cancelled && report.codes.empty());
    CHECK(!findBarcodes(write("not a pdf"), {}, {}, {}, &report, &error) && !error.empty());
    BarcodeSearch other;
    other.pageIndex = 5;
    CHECK(!findBarcodes(page(kBlack + ean()), other, {}, {}, &report, &error));
    BarcodeSearch outside;
    outside.hasArea = true;
    outside.areaPt[0] = outside.areaPt[1] = 900;
    outside.areaPt[2] = outside.areaPt[3] = 950;
    CHECK(!findBarcodes(page(kBlack + ean()), outside, {}, {}, &report, &error) && contains(error, "outside the page"));
    const auto broken = find(page(kBlack + ean() + "q 10 0 0 10 5 5 cm /Missing Do Q"));
    CHECK(broken.pageDamaged && broken.codes.size() == 1);

    test = "BC-18";
    const auto file = page(kBlack + ean());
    const auto before = read(file);
    find(file);
    CHECK(read(file) == before);

    test = "time";
    const auto start = std::chrono::steady_clock::now();
    CHECK(find(page(kBlack + ean() + "/R cs 1 scn 20 20 10 10 re f /B cs 1 scn 40 20 10 10 re f", 510, 180)).codes.size() == 1);
    std::printf("a label of 180 x 63 mm with 3 inks: %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
}

}  // namespace

int main(int argc, char** argv) {
#ifdef BARCODE_MUTANT
    (void)argc;
    (void)argv;
    BARCODE_PART();
    const int noticed = failuresOf[BARCODE_MUTANT];
    std::printf("%s noticed the mistake %d time(s)\n", BARCODE_MUTANT, noticed);
    return noticed > 0 ? 0 : 1;
#else
    const std::map<std::string, void (*)()> parts = {{"rules", rules}, {"kinds", kinds}, {"colours", colours}, {"sizes", sizes}, {"inks", severalInks}, {"readings", wrongReadings}, {"places", places}};
    if (argc > 1 && parts.count(argv[1])) {
        parts.at(argv[1])();
        std::printf(failures ? "%d checks failed\n" : "All checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (argc > 1) {  // barcode_check_test <pdf> [page] [x0 y0 x1 y1]: what is found in a file of your own
        BarcodeSearch search;
        if (argc > 2) search.pageIndex = std::atoi(argv[2]) - 1;
        search.hasArea = argc > 6;
        for (int i = 0; i < 4 && search.hasArea; ++i) search.areaPt[i] = std::atof(argv[3 + i]);
        BarcodeReport report;
        std::string error;
        const auto start = std::chrono::steady_clock::now();
        if (!findBarcodes(argv[1], search, {}, {}, &report, &error)) std::printf("%s\n", error.c_str());
        for (const auto& code : report.codes)
            std::printf("%s %s, at %.0f,%.0f to %.0f,%.0f, angle %.1f, module %.4f mm, reduction %.4f mm, quiet %.1f and %.1f, height %.2f mm, contrast %.0f%%\n  %s\n",
                        barcodeKindName(code.kind), code.text.c_str(), code.cornersPt[0], code.cornersPt[1], code.cornersPt[4], code.cornersPt[5], code.angle, code.moduleMm, code.reductionMm, code.left.modules,
                        code.right.modules, code.heightMm, code.contrast * 100, judged(code).c_str());
        std::printf("%zu codes, %.1f s\n", report.codes.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        return 0;
    }
    for (const auto& [name, part] : parts) {
        const auto start = std::chrono::steady_clock::now();
        part();
        std::printf("%s done after %.1f s\n", name.c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    }
    std::printf(failures ? "%d checks failed\n" : "All barcode checks passed\n", failures);
    return failures ? 1 : 0;
#endif
}
