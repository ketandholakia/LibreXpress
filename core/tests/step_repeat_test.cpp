// Step and repeat: acceptance tests SR-01 to SR-18 of docs/prepress/STEP_REPEAT_SPEC.md that need no window.
// Layouts that were damaged on purpose must not pass the check.
// Built again with a deliberate mistake in StepRepeat.cpp: STEP_REPEAT_MUTANT names the test that must notice it, and
// STEP_REPEAT_PART the only part that runs.
// step_repeat_test <folder> keeps the layouts and their originals there, to check them in another renderer.
#include "PdfCompare.h"
#include "PdfSeparationEngine.h"
#include "StepRepeat.h"
#include "export_tiff_test_support.h"

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>

#ifndef PDFFIX_TESTDATA_DIR
#error "PDFFIX_TESTDATA_DIR must name the testdata folder"
#endif

namespace {
using namespace pdffix;
namespace fs = std::filesystem;

std::string test = "setup", keepIn;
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
    fs::path path;
    Folder() {
        path = fs::temp_directory_path() / ("step_repeat_test_" + std::to_string(pexport::currentProcessId()));
        fs::remove_all(path);
        REQUIRE(fs::create_directory(path));
    }
    ~Folder() { std::error_code ignored; fs::remove_all(path, ignored); }
};
const Folder& folder() { static const Folder shared; return shared; }
std::string newPath() {
    static int number = 0;
    return (folder().path / ("file_" + std::to_string(++number) + ".pdf")).u8string();
}
std::string write(const std::string& bytes) {
    const auto path = newPath();
    std::ofstream(fs::u8path(path), std::ios::binary) << bytes;
    return path;
}
std::string read(const std::string& path) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
bool close(double a, double b) { return std::abs(a - b) < 0.01; }

const std::string kSpaces = "/ColorSpace << /R " + tt::sepCs("Brand Red", "0 .9 .7 .1") + " /B " + tt::sepCs("Brand Blue", "1 .6 0 0") +
                            " >> /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >> "
                            "/ExtGState << /O << /OP true /op true /OPM 1 >> /M << /BM /Multiply /ca .5 >> /N << /BM /Normal /ca 1 >> >>";
/** The label is 100 x 60 pt at view (20, 30): a red corner at its top-left, a blue one at its bottom-right. */
const std::string kLabel = "0 0 0 .1 k 10 100 120 80 re f /R cs 1 scn 20 150 20 20 re f /B cs 1 scn 110 110 10 10 re f\n"
                           "0 0 0 1 k BT /F 8 Tf 45 140 Td (Label Ag) Tj ET .2 w 22 130 m 118 134 l S\n";
/** Around the label, as on a job sheet. */
const std::string kSheet = "0 1 0 0 k 150 20 40 160 re f 0 0 1 0 k 10 10 120 60 re f\n";

std::string pdf(const std::string& content, const std::string& resources = kSpaces,
                const std::string& boxes = "/MediaBox [0 0 200 200]", const std::string& extra = "") {
    tt::MiniPdf file;
    file.page(content, resources, boxes, extra);
    return write(file.build());
}
StepRepeatOptions options(int columns = 3, int rows = 2, double gap = 10, double bleed = 5, int rotation = 0) {
    StepRepeatOptions o;
    const double label[4] = {20, 30, 120, 90};
    std::copy(label, label + 4, o.labelPt);
    o.columns = columns;
    o.rows = rows;
    o.gapAcrossPt = o.gapAroundPt = gap;
    o.sideMarginPt = gap / 2;
    o.bleedPt = bleed;
    o.rotation = rotation;
    return o;
}
StepRepeatPlan plan(const StepRepeatOptions& o) {
    StepRepeatPlan result;
    std::string error;
    if (!planStepRepeat(o, &result, &error)) failed(__LINE__, error);
    return result;
}
std::string planError(const StepRepeatOptions& o) {
    StepRepeatPlan result;
    std::string error;
    CHECK(!planStepRepeat(o, &result, &error));
    CHECK(result.copies.empty());
    return error;
}
std::string refused(const std::string& input, const StepRepeatOptions& o) {
    const auto output = newPath();
    std::string error;
    PdfPublishResult result;
    CHECK(!writeStepRepeat(input, output, o, nullptr, {}, {}, &result, &error));
    CHECK(!result.committed && !fs::exists(fs::u8path(output)) && !error.empty());
    return error;
}

/** Ink levels at one point of a page. */
class Page {
public:
    explicit Page(const std::string& path, int page = 0) : page_(page) {
        std::string error;
        REQUIRE(engine_.loadDocument(path, &error));
    }
    int ink(const std::string& name, double x, double y) {
        PageSeparation at;
        std::string error;
        // 16 pt around the point, or less at the edge of the page: the sample keeps its place.
        const double x0 = std::max(0.0, x - 8), y0 = std::max(0.0, y - 8);
        REQUIRE(engine_.extractRegion(page_, float(x0), float(y0), float(x + 8), float(y + 8), 8, &at, &error, RenderUsage::Print, false));
        const int px = std::min(at.widthPx - 1, int((x - x0) * 8)), py = std::min(at.heightPx - 1, int((y - y0) * 8));
        for (const auto& plane : at.planes)
            if (plane.name == name) return plane.pixels[size_t(py) * at.widthPx + px];
        return -1;
    }
    bool isEmpty(const std::string& name) {
        PageSeparation whole;
        std::string error;
        REQUIRE(engine_.extractPage(page_, 2000, &whole, &error, false, RenderUsage::Print));
        for (const auto& plane : whole.planes)
            if (plane.name == name) return std::all_of(plane.pixels.begin(), plane.pixels.end(), [](std::uint8_t v) { return v == 0; });
        return true;
    }
private:
    PdfSeparationEngine engine_;
    int page_;
};

/** Changes a copy of a layout with MuPDF. */
template <class F>
std::string edited(const std::string& layout, F change) {
    const auto output = newPath();
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    bool ok = false;
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        pdf_document* doc = pdf_open_document(ctx, layout.c_str());
        change(ctx, doc, pdf_lookup_page_obj(ctx, doc, 0));
        pdf_write_options options = pdf_default_write_options;
        pdf_save_document(ctx, doc, output.c_str(), &options);
        fz_drop_document(ctx, &doc->super);
        ok = true;
    }
    fz_catch(ctx) std::fprintf(stderr, "%s\n", fz_caught_message(ctx));
    fz_drop_context(ctx);
    REQUIRE(ok);
    return output;
}
/** Stores a layout, the original label turned like its copies, and where the copies are. */
void keep(const std::string& input, const std::string& output, const StepRepeatOptions& o, const std::string& name) {
    const auto base = fs::u8path(keepIn);
    fs::copy_file(fs::u8path(output), base / (name + ".pdf"), fs::copy_options::overwrite_existing);
    const auto reference = edited(input, [&](fz_context* ctx, pdf_document* doc, pdf_obj*) {
        pdf_page* page = pdf_load_page(ctx, doc, o.pageIndex);
        fz_rect visible;
        fz_matrix view;
        pdf_page_transform(ctx, page, &visible, &view);
        const fz_rect label = fz_make_rect(float(o.labelPt[0]), float(o.labelPt[1]), float(o.labelPt[2]), float(o.labelPt[3]));
        const int turned = pdf_dict_get_inheritable_int(ctx, page->obj, PDF_NAME(Rotate));
        pdf_dict_put_rect(ctx, page->obj, PDF_NAME(CropBox), fz_transform_rect(label, fz_invert_matrix(view)));
        pdf_dict_put_int(ctx, page->obj, PDF_NAME(Rotate), (turned + o.rotation) % 360);
        fz_drop_page(ctx, &page->super);
    });
    fs::copy_file(fs::u8path(reference), base / (name + ".ref.pdf"), fs::copy_options::overwrite_existing);
    std::ofstream list(base / (name + ".txt"));
    list << o.pageIndex + 1 << "\n";
    for (const auto& copy : plan(o).copies)
        list << copy.labelPt[0] << " " << copy.labelPt[1] << " " << copy.labelPt[2] << " " << copy.labelPt[3] << "\n";
}
/** The path of the layout, or "" with a failure. */
std::string make(const std::string& input, const StepRepeatOptions& o, int line, const std::string& name = {}) {
    const auto before = read(input), output = newPath();
    std::string error;
    PdfPublishResult result;
    const auto start = std::chrono::steady_clock::now();
    const bool ok = writeStepRepeat(input, output, o, nullptr, {}, {}, &result, &error);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (seconds > 3) std::printf("line %d took %.1f s\n", line, seconds);
    if (!ok) failed(line, error);
    CHECK(read(input) == before);
    if (ok && !keepIn.empty() && !name.empty()) keep(input, output, o, name);
    return ok ? output : std::string();
}
/** Rewrites a stream of a layout as text. */
template <class F>
void rewrite(fz_context* ctx, pdf_document* doc, pdf_obj* stream, F change) {
    fz_buffer* data = pdf_load_stream(ctx, stream);
    unsigned char* bytes = nullptr;
    const size_t size = fz_buffer_storage(ctx, data, &bytes);
    std::string text(reinterpret_cast<char*>(bytes), size);
    const auto before = text;
    change(text);
    REQUIRE(text != before);
    fz_drop_buffer(ctx, data);
    data = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char*>(text.data()), text.size());
    pdf_update_stream(ctx, doc, stream, data, 0);
    fz_drop_buffer(ctx, data);
}
pdf_obj* labelForm(fz_context* ctx, pdf_obj* page) {
    return pdf_dict_getp(ctx, page, "Resources/XObject/Label");
}
std::string checkError(const std::string& input, const std::string& layout, const StepRepeatOptions& o) {
    std::string error;
    return checkStepRepeat(input, layout, o, {}, {}, &error) ? std::string() : error.empty() ? "?" : error;
}

void arithmetic() {
    test = "SR-02";
    auto o = options(3, 4, 0, 0);
    o.gapAcrossPt = 6;
    o.gapAroundPt = 8;
    o.sideMarginPt = 12;
    auto p = plan(o);
    CHECK(p.copies.size() == 12 && close(p.pageWidthPt, 24 + 300 + 12) && close(p.pageHeightPt, 4 * 68));
    const auto& last = p.copies.back();
    CHECK(last.row == 3 && last.column == 2 && close(last.labelPt[0], 12 + 2 * 106) && close(last.labelPt[1], 4 + 3 * 68) &&
          close(last.labelPt[2], 324) && close(last.labelPt[3], 268));
    o.rotation = 90;
    p = plan(o);
    CHECK(close(p.pageWidthPt, 24 + 180 + 12) && close(p.pageHeightPt, 4 * 108));

    test = "SR-04";
    o = options(1, 4, 99, 0);
    o.repeatPt = 300;
    p = plan(o);
    CHECK(close(p.pageHeightPt, 300) && close(p.gapAroundPt, 15) && close(p.copies[1].labelPt[1], 7.5 + 75));
    o.repeatPt = 240;
    CHECK(close(plan(o).gapAroundPt, 0));
    o.repeatPt = 239;
    CHECK(contains(planError(o), "The smallest possible repeat is 84.67 mm."));

    test = "SR-05";
    p = plan(options(1, 3, 7, 0));
    const double join = p.pageHeightPt - p.copies.back().labelPt[3] + p.copies.front().labelPt[1];
    CHECK(close(join, p.copies[1].labelPt[1] - p.copies[0].labelPt[3]) && close(join, 7));

    test = "SR-06";
    const double mm = 72 / 25.4;
    for (const auto& [gap, room] : {std::pair{10.0, 3.0}, std::pair{4.0, 2.0}, std::pair{0.0, 0.0}}) {
        o = options(3, 3, gap * mm, 3 * mm);
        o.sideMarginPt = 20;
        p = plan(o);
        const auto& middle = p.copies[4];
        for (int side = 0; side < 4; ++side)
            CHECK(close(std::abs(middle.clipPt[side] - middle.labelPt[side]), room * mm));
        CHECK(close(p.copies[3].labelPt[0] - p.copies[3].clipPt[0], 3 * mm));  // the outer edge has room for all of it
        CHECK(p.notes.size() == (room < 3 ? 2u : 0u));
        for (const auto& note : p.notes) CHECK(contains(note, room > 0 ? "only 2 mm of bleed" : "no room for bleed"));
        for (size_t i = 0; i < p.copies.size(); ++i)
            for (size_t j = 0; j < i; ++j) {
                const auto &a = p.copies[i].clipPt, &b = p.copies[j].clipPt;
                CHECK(std::min(a[2], b[2]) - std::max(a[0], b[0]) < 1e-6 || std::min(a[3], b[3]) - std::max(a[1], b[1]) < 1e-6);
            }
    }
    o.sideMarginPt = 1 * mm;
    CHECK(plan(o).notes.size() == 3 && contains(plan(o).notes.back(), "only 1 mm of bleed at the left and right edge"));

    test = "SR-16";
    CHECK(contains(planError(options(145, 1, 0, 0)), "at most 5080 mm"));
    CHECK(contains(planError(options(1, 241, 0, 0)), "at most 5080 mm"));
    CHECK(contains(planError(options(50, 41, 0, 0)), "at most 2000"));
    CHECK(plan(options(144, 1, 0, 0)).copies.size() == 144);
    CHECK(contains(planError(options(0, 1)), "at least one"));
    CHECK(contains(planError(options(1, 1, -1)), "negative"));
    CHECK(contains(planError(options(1, 1, 10, 200)), "at most 50 mm"));
    o = options();
    o.labelPt[2] = o.labelPt[0];
    CHECK(contains(planError(o), "Choose the label area"));
    o.labelPt[2] = o.labelPt[0] + 2;
    CHECK(contains(planError(o), "too small"));
    o = options();
    o.rotation = 45;
    CHECK(!planError(o).empty());
    o.rotation = 0;
    o.gapAcrossPt = std::nan("");
    CHECK(!planError(o).empty());
}

void artwork() {
    const auto label = pdf(kSheet + kLabel);
    test = "SR-01";
    auto single = options(1, 1, 0, 0);
    if (const auto layout = make(label, single, __LINE__); !layout.empty()) {
        PdfCompareReport report;
        std::string error;
        const auto original = pdf(kSheet + kLabel, kSpaces, "/MediaBox [0 0 200 200] /CropBox [20 110 120 170]");
        CHECK(comparePdfs(layout, original, {}, &report, &error));
        CHECK(report.pages.size() == 1 && report.pages[0].state == PageCompareResult::State::NoDifferenceFound);
    }

    test = "SR-03";
    for (const int rotation : {0, 90, 180, 270}) {
        const auto o = options(3, 2, 10, 5, rotation);
        const auto layout = make(label, o, __LINE__, "turned_" + std::to_string(rotation));
        if (layout.empty()) continue;
        Page page(layout);
        for (const auto& copy : plan(o).copies) {
            // Red is in the top-left corner of the label and blue in the bottom-right one.
            const double l[4] = {copy.labelPt[0] + 5, copy.labelPt[1] + 5, copy.labelPt[2] - 5, copy.labelPt[3] - 5};
            const double corners[4][2] = {{l[0], l[1]}, {l[2], l[1]}, {l[2], l[3]}, {l[0], l[3]}};
            const auto& red = corners[rotation / 90];
            const auto& blue = corners[(rotation / 90 + 2) % 4];
            CHECK(page.ink("Brand Red", red[0], red[1]) == 255 && page.ink("Brand Red", blue[0], blue[1]) == 0);
            CHECK(page.ink("Brand Blue", blue[0], blue[1]) == 255 && page.ink("Brand Blue", red[0], red[1]) == 0);
        }
    }

    test = "SR-07";
    {
        // Bleed that ends in the middle of the gap; the job sheet and the rest of the page stay away.
        auto o = options(2, 2, 6, 8);
        o.sideMarginPt = 20;
        if (const auto layout = make(label, o, __LINE__, "bleed_cut"); !layout.empty()) {
            Page page(layout);
            CHECK(page.ink("Black", 121.5, 30) > 20);   // bleed of the left label
            CHECK(page.ink("Black", 13, 30) > 20);      // 7 pt outside the label: bleed at the outer edge
            CHECK(page.ink("Black", 11, 30) == 0);      // 9 pt outside
            CHECK(page.isEmpty("Magenta") && page.isEmpty("Yellow") && !page.isEmpty("Black"));
        }
        // The same artwork without room around it.
        CHECK(!make(label, options(4, 3, 0, 8), __LINE__).empty());
        // The bleed reaches beyond the page: there is no artwork to take it from.
        auto edge = options(2, 2, 40, 15);
        edge.labelPt[0] = 0;
        edge.labelPt[1] = 0;
        for (const int rotation : {0, 90}) {
            edge.rotation = rotation;
            CHECK(!make(pdf("0 0 0 1 k -50 -50 400 400 re f 1 0 0 0 k 30 150 20 20 re f"), edge, __LINE__).empty());
        }
        // Positions between two pixels, a tiny label and one that is larger than one tile.
        auto odd = options(3, 3, 7.77, 2.1, 270);
        odd.labelPt[0] = 20.13;
        odd.labelPt[3] = 89.71;
        CHECK(!make(label, odd, __LINE__).empty());
        auto tiny = options(3, 3, 1, 5);
        const double corner[4] = {20, 30, 26, 35};
        std::copy(corner, corner + 4, tiny.labelPt);
        CHECK(!make(label, tiny, __LINE__).empty());
        StepRepeatOptions big = options(2, 1, 0, 9, 90);
        const double all[4] = {10, 10, 890, 790};
        std::copy(all, all + 4, big.labelPt);
        CHECK(!make(pdf("0 1 1 0 k 0 0 900 800 re f 4 0 0 4 20 20 cm " + kLabel, kSpaces, "/MediaBox [0 0 900 800]"), big, __LINE__).empty());
    }

    test = "SR-10";
    struct Variant { const char* name; const char* boxes; double scale; int turned; };
    for (const Variant& v : {Variant{"crop", "/MediaBox [-30 -40 300 300] /CropBox [0 0 200 200]", 1, 0},
                             Variant{"unit", "/MediaBox [0 0 200 200] /UserUnit 2.5", 2.5, 0},
                             Variant{"rotate", "/MediaBox [0 0 200 200] /Rotate 90", 1, 1},
                             Variant{"all", "/MediaBox [-30 -40 300 300] /CropBox [0 0 200 200] /Rotate 90 /UserUnit 1.5", 1.5, 1}}) {
        const auto input = pdf(kSheet + kLabel, kSpaces, v.boxes);
        auto o = options(2, 2, 10, 4, 90);
        if (v.turned) {  // the same label on the turned page
            const double turned[4] = {200 - 90, 20, 200 - 30, 120};
            std::copy(turned, turned + 4, o.labelPt);
            o.rotation = 0;
        }
        for (double& value : o.labelPt) value *= v.scale;
        const auto layout = make(input, o, __LINE__, std::string("page_") + v.name);
        if (layout.empty()) continue;
        Page page(layout);
        const auto p = plan(o);
        CHECK(close(p.copies[0].labelPt[2] - p.copies[0].labelPt[0], 60 * v.scale));
        for (const auto& copy : p.copies) {  // turned clockwise once in all four cases: red is top-right
            CHECK(page.ink("Brand Red", copy.labelPt[2] - 5, copy.labelPt[1] + 5) == 255);
            CHECK(page.ink("Brand Blue", copy.labelPt[0] + 5, copy.labelPt[3] - 5) == 255);
        }
    }
    auto outside = options();
    outside.labelPt[2] = 201;
    CHECK(contains(refused(label, outside), "not completely on the page"));
    outside = options();
    outside.pageIndex = 1;
    CHECK(!refused(label, outside).empty());
}

const std::string kMixed = "0 .3 .3 0 k 10 100 120 80 re f /O gs /R cs .8 scn 30 120 50 30 re f /B cs 1 scn 60 115 30 40 re f\n"
                           "/M gs /R cs 1 scn 50 130 60 30 re f 1 0 0 0 k 80 112 20 50 re f /N gs\n";

void artworkKinds() {
    test = "SR-11";
    for (const std::string& group : {std::string(), std::string("/Group << /S /Transparency /CS /DeviceCMYK >>"),
                                     std::string("/Group << /S /Transparency /CS /DeviceRGB /I true >>")})
        for (const int rotation : {0, 90})
            CHECK(!make(pdf(kMixed + kLabel, kSpaces, "/MediaBox [0 0 200 200]", group), options(3, 2, 10, 5, rotation), __LINE__,
                        "mixed_" + std::to_string(group.size()) + "_" + std::to_string(rotation)).empty());

    // Fixtures of the ink merge; page 1 or 2 has the artwork that the name says.
    const std::string data = std::string(PDFFIX_TESTDATA_DIR) + "/";
    auto whole = options(2, 2, 4.8, 0, 90);
    const double area[4] = {4.8, 4.8, 194.4, 194.4};
    std::copy(area, area + 4, whole.labelPt);
    test = "SR-12";
    for (const char* name : {"artwork", "source_in_gradient", "source_in_image", "source_in_soft_mask", "source_in_type3",
                             "source_in_indexed", "mix_table", "nchannel", "overlap_multiply", "overlap_opacity", "overlap_knockout"}) {
        PdfSeparationEngine engine;
        std::string error;
        const auto path = data + "ink_merge/" + name + ".pdf";
        REQUIRE(engine.loadDocument(path, &error));
        for (int page = 0; page < std::min(2, engine.pageCount()); ++page) {
            PageSeparation size;
            REQUIRE(engine.extractPage(page, 100, &size, &error, false));
            auto o = whole;
            o.pageIndex = page;
            o.labelPt[2] = std::min<double>(o.labelPt[2], size.pageWidthPt);
            o.labelPt[3] = std::min<double>(o.labelPt[3], size.pageHeightPt);
            if (make(path, o, __LINE__, std::string(name) + "_" + std::to_string(page)).empty())
                std::fprintf(stderr, "  %s, page %d\n", name, page + 1);
        }
    }

    test = "SR-13";
    {
        tt::MiniPdf file;
        const int borrowing = file.stream("/Type /XObject /Subtype /Form /BBox [0 0 200 200]", kLabel);
        const auto input = [&] { auto f = file; f.page("/X Do", kSpaces + " /XObject << /X " + std::to_string(borrowing) + " 0 R >>"); return write(f.build()); }();
        const auto layout = make(input, options(), __LINE__, "borrowed_resources");
        if (!layout.empty()) {
            bool own = false;
            edited(layout, [&](fz_context* ctx, pdf_document*, pdf_obj* page) {
                own = pdf_is_dict(ctx, pdf_dict_getp(ctx, labelForm(ctx, page), "Resources/XObject/X/Resources/ColorSpace"));
            });
            CHECK(own);
        }
        auto nested = file;
        const int outer = nested.stream("/Type /XObject /Subtype /Form /BBox [0 0 200 200] /Resources << /XObject << /X " +
                                        std::to_string(borrowing) + " 0 R >> >>", "/X Do");
        nested.page("/Y Do", kSpaces + " /XObject << /Y " + std::to_string(outer) + " 0 R >>");
        CHECK(contains(refused(write(nested.build()), options()), "borrows"));
        tt::MiniPdf type3;
        const int glyph = type3.stream("", "500 0 0 0 500 500 d1 0 0 500 500 re f");
        const std::string font = "/Font << /T << /Type /Font /Subtype /Type3 /FontBBox [0 0 500 500] /FontMatrix [.001 0 0 .001 0 0] /FirstChar 65 "
                                 "/LastChar 65 /Widths [500] /Encoding << /Differences [65 /a] >> /CharProcs << /a " + std::to_string(glyph) + " 0 R >> >> >>";
        type3.page("0 0 0 1 k BT /T 20 Tf 40 130 Td (A) Tj ET", font);
        CHECK(contains(refused(write(type3.build()), options()), "Type 3"));
    }

    test = "SR-14";
    {
        tt::MiniPdf file;
        const int on = file.add("<< /Type /OCG /Name (On) >>"), hidden = file.add("<< /Type /OCG /Name (Hidden) >>");
        const int screen = file.add("<< /Type /OCG /Name (Notes) /Usage << /Print << /PrintState /OFF >> /View << /ViewState /ON >> >> >>");
        const auto ref = [](int n) { return std::to_string(n) + " 0 R "; };
        file.page("/OC /A BDC 1 0 0 0 k 30 120 20 20 re f EMC /OC /B BDC 0 1 0 0 k 60 120 20 20 re f EMC /OC /C BDC 0 0 1 0 k 90 120 20 20 re f EMC",
                  "/Properties << /A " + ref(on) + "/B " + ref(hidden) + "/C " + ref(screen) + ">>");
        file.rootExtra = "/OCProperties << /OCGs [" + ref(on) + ref(hidden) + ref(screen) + "] /D << /ON [" + ref(on) + ref(screen) + "] /OFF [" + ref(hidden) +
                         "] /AS [<< /Event /Print /Category [/Print] /OCGs [" + ref(screen) + "] >>] >> >>";
        const auto input = write(file.build());
        const auto o = options(2, 1, 10, 0);
        if (const auto layout = make(input, o, __LINE__, "layers"); !layout.empty()) {
            Page before(input), after(layout);
            for (const auto& copy : plan(o).copies)
                for (const auto& [ink, x] : {std::pair{"Cyan", 40}, std::pair{"Magenta", 70}, std::pair{"Yellow", 100}}) {
                    const int expected = before.ink(ink, x, 70);
                    CHECK(after.ink(ink, copy.labelPt[0] + x - 20, copy.labelPt[1] + 40) == expected);
                    CHECK(std::string(ink) == "Yellow" || expected == (std::string(ink) == "Cyan" ? 255 : 0));
                }
        }
    }

    test = "SR-15";
    {
        tt::MiniPdf file;
        const int pattern = file.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 5 5] /XStep 5 /YStep 5 /Resources << >>",
                                        "1 0 0 0 k 0 0 3 3 re f");
        const std::string resources = kSpaces + " /Pattern << /P " + std::to_string(pattern) + " 0 R >>";
        auto inside = file, away = file;
        inside.page(kLabel + "/Pattern cs /P scn 40 120 30 20 re f", resources);
        CHECK(contains(refused(write(inside.build()), options()), "pattern"));
        away.page(kLabel + "/Pattern cs /P scn 140 10 50 50 re f", resources);
        CHECK(!make(write(away.build()), options(), __LINE__).empty());
        const auto annotated = [&](const std::string& rectangle, int flags) {
            tt::MiniPdf a;
            const int look = a.stream("/Type /XObject /Subtype /Form /BBox [0 0 10 10]", "0 1 0 0 k 0 0 10 10 re f");
            const int annot = a.add("<< /Type /Annot /Subtype /Stamp /F " + std::to_string(flags) + " /Rect [" + rectangle + "] /AP << /N " + std::to_string(look) + " 0 R >> >>");
            a.page(kLabel, kSpaces, "/MediaBox [0 0 200 200]", "/Annots [" + std::to_string(annot) + " 0 R]");
            return write(a.build());
        };
        CHECK(contains(refused(annotated("50 120 60 130", 4), options()), "annotation"));
        CHECK(contains(refused(annotated("121 120 131 130", 4), options()), "annotation"));  // in the bleed
        CHECK(!make(annotated("150 120 160 130", 4), options(), __LINE__).empty());
        CHECK(!make(annotated("50 120 60 130", 0), options(), __LINE__).empty());  // does not print
        CHECK(!make(annotated("50 120 60 130", 6), options(), __LINE__).empty());  // hidden
    }
    test = "content";
    CHECK(contains(refused(pdf(kLabel + " /Missing Do"), options()), "damaged"));
    CHECK(!make(pdf(""), options(), __LINE__).empty());  // an empty label is a label
}

void safety() {
    test = "SR-17";
    const auto label = pdf(kSheet + kLabel);
    const auto before = read(label);
    std::string error;
    PdfPublishResult result;
    const auto ops = pexport::makeWinFileOps();
    pexport::FileStat stamp;
    REQUIRE(ops->stat(label, &stamp).ok);
    CHECK(!writeStepRepeat(label, label, options(), nullptr, {}, {}, &result, &error));
    CHECK(read(label) == before);
    const auto taken = write("mine");
    CHECK(!writeStepRepeat(label, taken, options(), nullptr, {}, {}, &result, &error));
    CHECK(result.status == PdfPublishStatus::DestinationCollision && read(taken) == "mine");
    auto other = stamp;
    ++other.mtime100ns;
    auto output = newPath();
    CHECK(!writeStepRepeat(label, output, options(), &other, {}, {}, &result, &error));
    CHECK(result.status == PdfPublishStatus::SourceChanged && !fs::exists(fs::u8path(output)));

    const auto files = [] { return std::distance(fs::directory_iterator(folder().path), fs::directory_iterator()); };
    const auto count = files();
    for (const double at : {-1.0, 0.0, 0.3, 0.7, 0.95}) {
        CancellationSource cancel;
        if (at < 0) cancel.requestCancel();
        CHECK(!writeStepRepeat(label, output, options(), &stamp, cancel.token(), [&](double done) { if (done >= at) cancel.requestCancel(); },
                               &result, &error));
        CHECK(result.status == PdfPublishStatus::CancelledBeforePublish && !result.committed);
        CHECK(!fs::exists(fs::u8path(output)) && files() == count);
    }
    double last = 0;
    bool rising = true;
    CHECK(writeStepRepeat(label, output, options(), &stamp, {}, [&](double done) { rising &= done >= last && done <= 1; last = done; }, &result, &error));
    CHECK(rising && last == 1 && files() == count + 1 && read(label) == before);

    // Only what the label needs is taken along.
    tt::MiniPdf file;
    file.page(kLabel, kSpaces, "/MediaBox [0 0 200 200]", "/StructParents 0 /Annots [<< /Type /Annot /Subtype /Link /Rect [30 120 50 130] /A << /S /URI /URI (http://example.com/) >> >>]");
    file.rootExtra = "/Outlines << /Count 0 >> /StructTreeRoot << /Type /StructTreeRoot >> /Names << >> /OpenAction << /S /JavaScript /JS (1) >>";
    if (const auto layout = make(write(file.build()), options(), __LINE__); !layout.empty())
        edited(layout, [&](fz_context* ctx, pdf_document* doc, pdf_obj* page) {
            pdf_obj* root = pdf_dict_get(ctx, pdf_trailer(ctx, doc), PDF_NAME(Root));
            for (const char* key : {"Outlines", "StructTreeRoot", "Names", "OpenAction"}) CHECK(!pdf_dict_gets(ctx, root, key));
            CHECK(!pdf_dict_get(ctx, page, PDF_NAME(Annots)));
            CHECK(!pdf_dict_get(ctx, pdf_trailer(ctx, doc), PDF_NAME(Info)));
        });
}

void damagedLayouts() {
    test = "mutations";
    // Blending in RGB: without the page's transparency group the label prints differently.
    const auto input = pdf(kMixed + kLabel, kSpaces, "/MediaBox [0 0 200 200]", "/Group << /S /Transparency /CS /DeviceRGB /I true >>");
    const auto o = options(3, 2, 10, 5, 90);
    const auto layout = make(input, o, __LINE__);
    REQUIRE(!layout.empty());
    CHECK(checkError(input, layout, o).empty());
    const auto page = [&](auto change) {
        return checkError(input, edited(layout, [&](fz_context* ctx, pdf_document* doc, pdf_obj* p) {
            rewrite(ctx, doc, pdf_dict_get(ctx, p, PDF_NAME(Contents)), change);
        }), o);
    };
    const auto form = [&](auto change) { return checkError(input, edited(layout, [&](fz_context* ctx, pdf_document* doc, pdf_obj* p) {
        rewrite(ctx, doc, labelForm(ctx, p), change); }), o); };
    const auto replaceOnce = [](std::string& text, const std::string& a, const std::string& b, size_t from = 0) {
        const auto at = text.find(a, from);
        REQUIRE(at != std::string::npos);
        text.replace(at, a.size(), b);
    };
    const auto fourth = [](const std::string& text) {
        size_t at = 0;
        for (int i = 0; i < 3; ++i) at = text.find("q\n", at + 1);
        return at;
    };
    CHECK(contains(page([&](std::string& t) { replaceOnce(t, "cm", "1 0 0 1 .5 0 cm cm", fourth(t)); }), "row 2, column 1"));
    CHECK(contains(page([&](std::string& t) {
        const auto end = t.find(" cm", fourth(t)), start = t.rfind(' ', end - 1);  // the last number
        t.replace(start + 1, end - start - 1, std::to_string(std::stod(t.substr(start + 1)) + 0.5));
    }), "row 2, column 1"));
    CHECK(contains(page([&](std::string& t) { t.erase(t.rfind("q\n")); }), "row 2, column 3"));
    CHECK(contains(page([&](std::string& t) { t += "0 1 0 0 k 0 0 5 5 re f\n"; }), "more than the planned"));
    CHECK(contains(page([&](std::string& t) { replaceOnce(t, "W n", "n"); }), "row 1, column 1"));
    CHECK(contains(checkError(input, make(input, options(3, 2, 10, 5, 270), __LINE__), o), "row 1, column 1"));
    CHECK(contains(checkError(input, make(input, options(2, 3, 10, 5, 90), __LINE__), o), "not built as planned"));
    // From here on the structure is right and only the plates can tell.
    CHECK(contains(checkError(input, edited(layout, [](fz_context* ctx, pdf_document*, pdf_obj* p) { pdf_dict_del(ctx, p, PDF_NAME(Group)); }), o), "would not print like the original"));
    CHECK(contains(form([](std::string& t) { t = "1 0 0 1 .5 0 cm " + t; }), "would not print like the original"));
    CHECK(contains(form([](std::string& t) { t += " 0 0 0 0 k 70 125 .5 20 re f"; }), "would not print like the original"));
    const auto ink = checkError(input, edited(layout, [](fz_context* ctx, pdf_document* doc, pdf_obj* p) {
        pdf_obj* space = pdf_dict_getp(ctx, labelForm(ctx, p), "Resources/ColorSpace/R");
        pdf_array_put_drop(ctx, space, 1, pdf_new_name(ctx, "Other Red"));
        (void)doc;
    }), o);
    CHECK(contains(ink, "Brand Red") && contains(ink, "Other Red"));
    // Artwork in the bleed counts too, and so does its cut-off by the form.
    CHECK(contains(form([](std::string& t) { t += " 0 1 0 0 k 122 125 2 20 re f"; }), "Magenta"));
    CHECK(contains(checkError(input, edited(layout, [](fz_context* ctx, pdf_document*, pdf_obj* p) {
        pdf_dict_put_rect(ctx, labelForm(ctx, p), PDF_NAME(BBox), fz_make_rect(20, 110, 100, 170)); }), o), "would not print like the original"));
}

void speed() {
    test = "SR-18";
    std::string dense = "0 0 0 .1 k 10 10 530 200 re f /R cs 1 scn 0 0 0 1 k\n";
    for (int i = 0; i < 2500; ++i) {
        const double x = 20 + (i % 50) * 10, y = 25 + (i / 50) * 3.4;
        dense += "BT /F 3 Tf " + std::to_string(x) + " " + std::to_string(y) + " Td (Agx) Tj ET\n";
    }
    auto o = options(4, 25, 8.5, 4, 90);
    const double area[4] = {15, 15, 525, 193};
    std::copy(area, area + 4, o.labelPt);
    const auto start = std::chrono::steady_clock::now();
    CHECK(!make(pdf(dense, kSpaces, "/MediaBox [0 0 560 220]"), o, __LINE__).empty());
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("100 dense labels of 180 x 63 mm: %.1f s\n", seconds);
    CHECK(seconds < 120);  // the target is 20 s; a busy computer must not fail the test
}

}  // namespace

int main(int argc, char** argv) {
#ifdef STEP_REPEAT_MUTANT
    (void)argc;
    (void)argv;
    STEP_REPEAT_PART();
    const int noticed = failuresOf[STEP_REPEAT_MUTANT];
    std::printf("%s noticed the mistake %d time(s)\n", STEP_REPEAT_MUTANT, noticed);
    return noticed > 0 ? 0 : 1;
#else
    if (argc > 1) keepIn = argv[1];
    for (void (*part)() : {arithmetic, artwork, artworkKinds, safety, damagedLayouts, speed}) {
        const auto start = std::chrono::steady_clock::now();
        part();
        std::printf("%s done after %.1f s\n", test.c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    }
    std::printf(failures ? "%d checks failed\n" : "All step and repeat checks passed\n", failures);
    return failures ? 1 : 0;
#endif
}
