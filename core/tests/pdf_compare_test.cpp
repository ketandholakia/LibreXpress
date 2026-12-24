// Comparing two PDFs plate by plate: acceptance tests PC-01 to PC-22 of docs/prepress/PDF_COMPARE_SPEC.md.
// The pages are built here; each variant differs from its base page by one known change.
// Built again with a deliberate mistake in PdfCompare.cpp (PDF_COMPARE_MUTANT names the test that must
// notice it); those builds pass only when that test fails.
#include "InkMerge.h"
#include "PdfCompare.h"
#include "export_tiff_test_support.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>

#ifndef PDFFIX_TESTDATA_DIR
#error "PDFFIX_TESTDATA_DIR must name the testdata folder"
#endif

namespace {
using namespace pdffix;
namespace fs = std::filesystem;
using State = PageCompareResult::State;
using Names = std::vector<std::string>;

std::string test = "setup";
std::map<std::string, int> failures;
void failed(int line, const char* what) {
    ++failures[test];
    std::fprintf(stderr, "FAIL %s, line %d: %s\n", test.c_str(), line, what);
}
#define CHECK(x) do { if (!(x)) failed(__LINE__, #x); } while (0)
#define REQUIRE(x) do { if (!(x)) { failed(__LINE__, #x); std::exit(1); } } while (0)

struct Folder {
    fs::path path;
    Folder() {
        path = fs::temp_directory_path() / ("pdf_compare_test_" + std::to_string(pexport::currentProcessId()));
        fs::remove_all(path);
        REQUIRE(fs::create_directory(path));
    }
    ~Folder() { std::error_code ignored; fs::remove_all(path, ignored); }
};
const Folder& folder() { static const Folder shared; return shared; }

std::string write(const std::string& bytes, const std::string& extension = ".pdf") {
    static int number = 0;
    const auto path = folder().path / ("file_" + std::to_string(++number) + extension);
    std::ofstream(path, std::ios::binary) << bytes;
    return path.u8string();
}
std::string read(const std::string& path) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

const std::string kRed = "Brand Red", kBlue = "Brand Blue";
std::string red() { return "/R " + tt::sepCs(kRed, "0 .9 .7 .1"); }
std::string blue() { return "/B " + tt::sepCs(kBlue, "1 .6 0 0"); }
std::string spaces(const std::string& list) {
    return "/ColorSpace << " + list + " >> /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
}
std::string box(double width, double height) {
    char text[80];
    std::snprintf(text, sizeof(text), "/MediaBox [0 0 %.3f %.3f]", width, height);
    return text;
}
std::string pdf(const std::string& content, const std::string& list = red() + blue(), const std::string& boxes = box(200, 200)) {
    tt::MiniPdf file;
    file.page(content, spaces(list), boxes);
    return write(file.build());
}
std::string number(double value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.4f", value);
    return text;
}
std::string rect(double x, double y, double w, double h) {
    return number(x) + " " + number(y) + " " + number(w) + " " + number(h) + " re f\n";
}

/** Two spots, process colours, hairlines and small text. */
std::string label(const std::string& extra = "", const std::string& weight = "Net weight 250 g", bool hairline = true) {
    return "/R cs .5 scn 20 20 60 40 re f /B cs 1 scn 100 20 40 40 re f\n0 0 0 1 k BT /F 6 Tf 20 100 Td (Ingredients) Tj ET\n"
           "BT /F 4 Tf 20 90 Td (" + weight + ") Tj ET .2 .4 .1 0 k 20 110 30.3 20.7 re f\n0 0 0 1 K .25 w 20 158 m 180 158 l S\n" +
           (hairline ? ".1 w 20 150 m 180 150 l S\n" : "") + extra;
}

PdfCompareReport compare(const std::string& current, const std::string& reference, PdfCompareOptions options = {}) {
    PdfCompareReport report;
    std::string error;
    if (!comparePdfs(current, reference, options, &report, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        REQUIRE(!"comparePdfs");
    }
    return report;
}
PageCompareResult page(const std::string& current, const std::string& reference, PdfCompareOptions options = {}) {
    const auto report = compare(current, reference, options);
    REQUIRE(report.pages.size() == 1);
    const auto& result = report.pages[0];
    if (result.state == State::NotCompared) std::fprintf(stderr, "%s: %s\n", test.c_str(), result.reason.c_str());
    return result;
}
std::string refused(const std::string& current, const std::string& reference) {
    PdfCompareReport report;
    std::string error;
    CHECK(!comparePdfs(current, reference, {}, &report, &error));
    CHECK(report.pages.empty());
    return error;
}
bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
bool noted(const Names& notes, const std::string& part) {
    for (const auto& note : notes) if (contains(note, part)) return true;
    return false;
}
Names changed(const PageCompareResult& result) {
    Names names;
    for (const auto& ink : result.changedInks) names.push_back(ink.ink);
    return names;
}
bool same(const PageCompareResult& r) {
    return r.state == State::NoDifferenceFound && r.areas.empty() && r.changedInks.empty() && r.addedInks.empty() &&
           r.removedInks.empty() && r.reason.empty();
}
/** Exactly one area; its edges are where expected, within one pixel. */
bool oneAreaAt(const PageCompareResult& r, double x0, double y0, double x1, double y1) {
    const double px = 72.0 / r.ppi + 1e-3;
    if (r.areas.size() != 1) return false;
    const auto& a = r.areas[0];
    const bool ok = std::abs(a.x0Pt - x0) <= px && std::abs(a.y0Pt - y0) <= px && std::abs(a.x1Pt - x1) <= px && std::abs(a.y1Pt - y1) <= px;
    if (!ok) std::fprintf(stderr, "area %.3f %.3f %.3f %.3f, expected %.3f %.3f %.3f %.3f\n", a.x0Pt, a.y0Pt, a.x1Pt, a.y1Pt, x0, y0, x1, y1);
    return ok;
}

void inks() {
    const auto base = pdf(label());
    test = "PC-01";
    CHECK(same(page(write(read(base)), base)));
    CHECK(compare(write(read(base)), base).complete());

    test = "PC-02";
    CHECK(same(page(pdf(label(), blue() + red()), base)));

    test = "PC-03";
    const auto unused = pdf(label(), red() + blue() + "/U " + tt::sepCs("Unused", "0 0 1 0"));
    for (const bool added : {true, false}) {
        const auto result = added ? page(unused, base) : page(base, unused);
        CHECK(same(result) && noted(result.notes, "Unused is defined only in"));
    }
    CHECK(same(page(unused, write(read(unused)))) && page(unused, write(read(unused))).notes.empty());
    const auto preview = page(pdf(label(), "/R " + tt::sepCs(kRed, "1 0 0 0") + blue()), base);
    CHECK(same(preview) && noted(preview.notes, "Brand Red has another preview colour"));

    test = "PC-04";
    const std::string redOnly = "/R cs .5 scn 20 20 60 40 re f\n", both = redOnly + "/B cs .5 scn 20 120 60 40 re f\n";
    const auto one = pdf(redOnly, red()), two = pdf(both, red() + blue());
    auto result = page(one, two);
    CHECK(result.state == State::Different && result.removedInks == Names{kBlue} && result.addedInks.empty() && changed(result).empty());
    CHECK(oneAreaAt(result, 20, 40, 80, 80) && result.areas[0].inks.size() == 1 && result.areas[0].inks[0].ink == kBlue);
    result = page(two, one);
    CHECK(result.addedInks == Names{kBlue} && result.removedInks.empty() && changed(result).empty());
    result = page(pdf(redOnly, "/R " + tt::sepCs("BRAND RED", "0 .9 .7 .1")), one);
    CHECK(result.addedInks == Names{"BRAND RED"} && result.removedInks == Names{kRed});

    test = "PC-05";
    const auto tint = [&](int ink, double value) {
        std::string setup = "/R cs " + number(ink == 4 ? value : .5) + " scn " + rect(20, 120, 40, 40);
        for (int i = 0; i < 4; ++i) setup += number(ink == i ? value : .5) + " ";
        return pdf(setup + "k " + rect(20, 20, 60, 40));
    };
    const char* const names[] = {"Cyan", "Magenta", "Yellow", "Black", "Brand Red"};
    for (int ink = 0; ink < 5; ++ink) {
        result = page(tint(ink, .515), tint(ink, .5));
        CHECK(result.state == State::Different && changed(result) == Names{names[ink]} && result.areas.size() == 1);
        CHECK(result.changedInks.size() == 1 && result.changedInks[0].largestLevels >= 3 && result.changedInks[0].largestLevels <= 5);
        PdfCompareOptions coarse;
        coarse.allowedLevels = 13;
        CHECK(same(page(tint(ink, .515), tint(ink, .5), coarse)));
        CHECK(!same(page(tint(ink, .6), tint(ink, .5), coarse)));
    }
}

void details() {
    const auto base = pdf(label());
    test = "PC-06";
    const auto without = pdf(label("", "Net weight 250 g", false));
    for (const auto& result : {page(base, without), page(without, base)})
        CHECK(changed(result) == Names{"Black"} && oneAreaAt(result, 20, 49.9, 180, 50.1));

    test = "PC-07";
    auto result = page(pdf(label("", "Net weight 260 g")), base);
    CHECK(changed(result) == Names{"Black"} && result.areas.size() == 1);
    if (result.areas.size() == 1) {
        const auto& a = result.areas[0];  // the baseline is 110 pt from the top; the digit is under 3 pt high
        CHECK(a.y0Pt > 106 && a.y1Pt < 110.5 && a.x0Pt > 40 && a.x1Pt < 55 && a.x1Pt - a.x0Pt < 3);
    }

    test = "PC-08";
    // 800 pt are 3333 pixels: two tiles a side, with an edge at pixel 1666.
    const double edge = 1666 * 800.0 / 3333;
    const auto large = box(800, 800);
    const auto empty = pdf("0 0 0 1 k 10 10 20 20 re f\n", "", large);
    for (const auto& [x, y] : {std::pair(100.0, 100.0), std::pair(edge, 100.0), std::pair(100.0, edge), std::pair(edge, edge)}) {
        const auto dot = pdf("0 0 0 1 k 10 10 20 20 re f\n" + rect(x - .15, 800 - y - .15, .3, .3), "", large);
        CHECK(oneAreaAt(page(dot, empty), x - .15, y - .15, x + .15, y + .15));
        CHECK(oneAreaAt(page(empty, dot), x - .15, y - .15, x + .15, y + .15));
    }

    test = "PC-09";
    const auto moved = [](double by) { return pdf("/B cs 1 scn " + rect(100 + by, 20, 40, 40)); };
    CHECK(same(page(moved(.05), moved(0))));
    CHECK(changed(page(moved(.25), moved(0))) == Names{kBlue});

    test = "PC-10";
    result = page(pdf(label("0 0 0 0 k 30 30 5 5 re f\n")), base);
    CHECK(changed(result) == Names{kRed} && oneAreaAt(result, 30, 165, 35, 170));

    test = "PC-11";
    const auto overprint = [](bool on) {
        tt::MiniPdf file;
        file.page("/R cs 1 scn 20 20 100 100 re f /G gs 0 0 0 1 k 40 40 20 20 re f\n",
                  spaces(red()) + " /ExtGState << /G << /op " + (on ? "true" : "false") + " /OPM 1 >> >>");
        return write(file.build());
    };
    result = page(overprint(false), overprint(true));
    CHECK(changed(result) == Names{kRed} && oneAreaAt(result, 40, 140, 60, 160));

    test = "PC-12";
    const auto layer = [](const char* usage, double width) {
        tt::MiniPdf file;
        const auto group = std::to_string(file.add(std::string("<< /Type /OCG /Name (Notes) ") + usage + " >>")) + " 0 R";
        file.rootExtra = "/OCProperties << /OCGs [" + group + "] /D << /BaseState /ON >> >>";
        file.page("0 0 0 1 k 10 10 20 20 re f /OC /L BDC " + rect(100, 100, width, 20) + "EMC\n",
                  "/Properties << /L " + group + " >>");
        return write(file.build());
    };
    const char* const screenOnly = "/Usage << /Print << /PrintState /OFF >> >>";
    CHECK(same(page(layer(screenOnly, 40), layer(screenOnly, 20))));
    CHECK(!same(page(layer("", 40), layer("", 20))));
}

void pages() {
    test = "PC-13";
    const auto sized = [](double by) { return pdf(label(), red() + blue(), box(200 + by, 200)); };
    CHECK(same(page(sized(.05), sized(0))));
    CHECK(same(page(sized(0), sized(.05))));
    auto result = page(sized(1), sized(0));
    CHECK(result.state == State::NotCompared && contains(result.reason, "70.91 x 70.56 mm") && contains(result.reason, "70.56 x 70.56 mm"));
    CHECK(result.areas.empty() && !compare(sized(1), sized(0)).complete());
    result = page(pdf(label(), red() + blue(), box(200, 200) + " /TrimBox [10 10 190 190]"), sized(0));
    CHECK(same(result) && noted(result.notes, "The trim boxes differ"));

    test = "PC-14";
    const auto many = [](int count, int marked = -1) {
        tt::MiniPdf file;
        for (int i = 0; i < count; ++i)
            file.page(label(i == marked ? "0 0 0 1 k 150 150 10 10 re f\n" : ""), spaces(red() + blue()));
        return write(file.build());
    };
    auto report = compare(many(3), many(2));
    CHECK(report.pages.size() == 3 && same(report.pages[0]) && same(report.pages[1]) && report.complete());
    CHECK(report.pages[2].state == State::Different && report.pages[2].onlyInCurrent && !report.pages[2].onlyInReference);
    CHECK(noted(report.notes, "has 3 pages and the reference has 2"));
    report = compare(many(2), many(3));
    CHECK(report.pages.size() == 3 && report.pages[2].onlyInReference && !report.pages[2].onlyInCurrent);
    PdfCompareOptions second;
    second.pageIndex = 1;
    report = compare(many(3, 1), many(3), second);
    CHECK(report.pages.size() == 1 && report.pages[0].pageIndex == 1 && report.pages[0].state == State::Different);
    second.pageIndex = 0;
    CHECK(same(page(many(3, 1), many(3), second)));

    test = "PC-15";
    // The same mark, 10 pt wide and 6 pt high, 30 pt from the left and 40 pt from the bottom of a 200 x 100 pt page.
    const auto placed = [](const std::string& boxes, double x, double y, bool mark) {
        return pdf("0 0 0 1 k " + rect(x + 5, y + 5, 3, 3) + (mark ? rect(x + 30, y + 40, 10, 6) : ""), "", boxes);
    };
    CHECK(oneAreaAt(page(placed(box(200, 100), 0, 0, true), placed(box(200, 100), 0, 0, false)), 30, 54, 40, 60));
    const std::string cropped = box(400, 400) + " /CropBox [50 70 250 170]";
    CHECK(oneAreaAt(page(placed(cropped, 50, 70, true), placed(cropped, 50, 70, false)), 30, 54, 40, 60));
    const std::string turned = box(200, 100) + " /Rotate 90";  // clockwise: bottom-left becomes top-left
    CHECK(oneAreaAt(page(placed(turned, 0, 0, true), placed(turned, 0, 0, false)), 40, 30, 46, 40));
    const std::string scaled = box(200, 100) + " /UserUnit 2";
    CHECK(oneAreaAt(page(placed(scaled, 0, 0, true), placed(scaled, 0, 0, false)), 60, 108, 80, 120));

    test = "PC-16";
    // 5000 pixels in three tiles, with edges at pixels 1666 and 3333. Two sides of the artwork are in the last
    // pixel before an edge and in the first one after it, and move by a fifth of a pixel.
    const double pt = 1200.0 / 5000;
    const auto wide = [&](double by) {
        return pdf("0 0 0 1 k " + rect(1600 * pt, 50, 65.6 * pt + by, 100) + rect(3333.4 * pt + by, 50, 60 * pt, 100), "", box(1200, 200));
    };
    result = page(wide(.05), wide(0));
    CHECK(same(result) && std::abs(result.ppi - 300) < .5);
    result = page(wide(.5), wide(0));
    CHECK(result.areas.size() == 3 && std::abs(result.ppi - 300) < .5);
    // Word's A4 is 2480.5 pixels wide; a very small page is compared at a higher resolution, a huge one at a lower.
    CHECK(same(page(pdf(label(), red() + blue(), box(595.32, 841.92)), pdf(label(), red() + blue(), box(595.32, 841.92)))));
    result = page(pdf("0 0 0 1 k 2 2 3 3 re f\n", "", box(8, 30)), pdf("0 0 0 1 k 2 2 4 3 re f\n", "", box(8, 30)));
    CHECK(result.state == State::Different && result.ppi > 570);
    PdfCompareOptions limited;
    limited.maxPagePixels = 160000;
    result = page(pdf(label("0 0 0 1 k 150 150 10 10 re f\n")), pdf(label()), limited);
    CHECK(result.state == State::Different && std::abs(result.ppi - 144) < 1 && noted(result.notes, "compared at 144 ppi"));
}

void failuresAndLimits() {
    test = "PC-17";
    const auto damaged = [](const char* extra) {
        tt::MiniPdf file;
        file.page(label(), spaces(red() + blue()));
        file.page(label(extra), spaces(red() + blue()));
        return write(file.build());
    };
    const auto good = damaged(""), bad = damaged("/Missing Do\n");
    for (const bool first : {true, false}) {
        const auto report = first ? compare(bad, good) : compare(good, bad);
        CHECK(report.pages.size() == 2 && same(report.pages[0]) && report.pages[1].state == State::NotCompared && !report.complete());
        CHECK(contains(report.pages[1].reason, first ? "This PDF: " : "Reference: ") && contains(report.pages[1].reason, "damaged"));
    }
    CHECK(!compare(bad, write(read(bad))).complete());  // damaged in the same way is not "no difference"
    const auto hidden = [] {
        tt::MiniPdf file;
        const auto group = std::to_string(file.add("<< /Type /OCG /Name (P) /Usage << /Print << /PrintState /ON >> >> >>")) + " 0 R";
        file.rootExtra = "/OCProperties << /OCGs [" + group + "] /D << /BaseState /ON /OFF [" + group + "] >> >>";
        file.page("0 0 0 1 k 10 10 20 20 re f\n");
        return write(file.build());
    };
    CHECK(page(hidden(), hidden()).state == State::NotCompared);

    test = "PC-18";
    for (const bool currentChanges : {true, false}) {
        const auto a = damaged(""), b = damaged("");
        PdfCompareReport report;
        std::string error;
        bool done = false;
        CHECK(!comparePdfs(a, b, {}, &report, &error, {}, [&](double) {
            if (!done) std::ofstream(fs::u8path(currentChanges ? a : b), std::ios::binary | std::ios::app) << "\n";
            done = true;
        }));
        CHECK(done && report.pages.empty() && contains(error, currentChanges ? "This PDF changed" : "The reference changed"));
    }

    test = "PC-19";
    const auto a = damaged("0 0 0 1 k 150 150 10 10 re f\n"), b = damaged("");
    const auto bytesA = read(a), bytesB = read(b);
    for (int stopAfter = 0; stopAfter <= 2; ++stopAfter) {
        CancellationSource source;
        if (stopAfter == 0) source.requestCancel();
        int steps = 0;
        PdfCompareReport report;
        std::string error;
        CHECK(comparePdfs(a, b, {}, &report, &error, source.token(), [&](double) { if (++steps == stopAfter) source.requestCancel(); }));
        CHECK(report.pages.size() == 2);
        // Cancelling when everything has been compared changes nothing.
        CHECK(report.cancelled == (stopAfter < 2) && report.complete() == (stopAfter == 2));
        CHECK(report.count(State::NotCompared) == 2 - stopAfter);
        if (stopAfter > 0) CHECK(same(report.pages[0]));
        if (stopAfter < 2) CHECK(report.pages[1].reason == "Cancelled.");
    }
    CHECK(read(a) == bytesA && read(b) == bytesB);

    test = "PC-20";
    std::string dots = "0 0 0 1 k ";
    for (int i = 0; i < 33 * 33; ++i) dots += rect(10 + 20 * (i % 33), 10 + 20 * (i / 33), 2, 2);
    auto result = page(pdf(dots, "", box(680, 680)), pdf("", "", box(680, 680)));
    CHECK(result.state == State::Different && result.moreAreas && result.areas.size() == size_t(kMaxCompareAreas));
    CHECK(result.addedInks == Names{"Black"});
    for (size_t i = 1; i < result.areas.size(); ++i) CHECK(result.areas[i - 1].y0Pt <= result.areas[i].y0Pt);

    test = "PC-21";
    const std::string original = std::string(PDFFIX_TESTDATA_DIR) + "/phase3_spot_merge.pdf";
    const auto merged = (folder().path / "merged.pdf").u8string();
    InkMergeRequest request;
    request.sourceToTarget["Pantone 185C"] = "PANTONE 185 C";
    InkMergeReport mergeReport;
    std::string error;
    REQUIRE(applyInkMerge(original, merged, request, {}, pexport::makeWinFileOps(), nullptr, &mergeReport, nullptr, &error));
    result = page(merged, original);
    CHECK(result.removedInks == Names{"Pantone 185C"} && result.addedInks.empty() && changed(result) == Names{"PANTONE 185 C"});

    test = "PC-22";
    const auto intent = [](const char* name) {
        tt::MiniPdf file;
        const auto icc = tt::makeCmykProfile(name);
        const int profile = file.stream("/N 4", std::string(icc.begin(), icc.end()));
        file.rootExtra = "/OutputIntents [<< /Type /OutputIntent /S /GTS_PDFX /OutputConditionIdentifier (T) /DestOutputProfile " +
                         std::to_string(profile) + " 0 R >>]";
        file.page("0 .5 1 rg 20 20 60 60 re f\n");
        return write(file.build());
    };
    CHECK(noted(compare(intent("One"), intent("Two")).notes, "output intents differ"));
    CHECK(noted(compare(intent("One"), pdf("0 .5 1 rg 20 20 60 60 re f\n", "")).notes, "output intents differ"));
    CHECK(compare(intent("One"), intent("One")).notes.empty());

    test = "files";
    const auto plain = pdf(label());
    CHECK(contains(refused(plain, plain), "the open PDF itself"));
    CHECK(contains(refused(plain, (folder().path / "missing.pdf").u8string()), "The reference cannot be read"));
    CHECK(contains(refused(plain, write("this is not a PDF")), "The reference cannot be opened"));
    CHECK(contains(refused(plain, write("<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'/>", ".svg")), "not a PDF"));
    auto broken = read(plain);
    broken.replace(broken.rfind("startxref"), std::string::npos, "startxref\n7\n%%EOF\n");
    const auto repaired = compare(plain, write(broken));
    CHECK(same(repaired.pages[0]) && noted(repaired.notes, "The reference is damaged"));
    const std::string longName(120, 'x');
    result = page(pdf("/L cs 1 scn 9 9 9 9 re f\n", "/L " + tt::sepCs(longName + "1", "0 0 0 1")),
                  pdf("/L cs 1 scn 9 9 9 9 re f\n", "/L " + tt::sepCs(longName + "2", "0 0 0 1")));
    CHECK(result.state != State::Different && noted(result.notes, "very long"));
    result = page(pdf("/L cs 1 scn 9 9 9 9 re f /M cs 1 scn 50 9 9 9 re f\n",
                      "/L " + tt::sepCs(longName + "1", "0 0 0 1") + "/M " + tt::sepCs(longName + "2", "0 0 0 1")), pdf("", ""));
    CHECK(result.state == State::NotCompared && contains(result.reason, "same name"));
}
}  // namespace

int main() {
    inks();
    details();
    pages();
    failuresAndLimits();
#ifdef PDF_COMPARE_MUTANT
    const int noticed = failures[PDF_COMPARE_MUTANT];
    std::printf("%s noticed the mistake %d time(s)\n", PDF_COMPARE_MUTANT, noticed);
    return noticed > 0 ? 0 : 1;
#else
    int total = 0;
    for (const auto& [name, count] : failures) total += count;
    std::printf("%d failure(s)\n", total);
    return total == 0 ? 0 : 1;
#endif
}
