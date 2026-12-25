#pragma once

// Shared by step_repeat_test.cpp and layout_marks_test.cpp: small PDFs, layouts of them, and ink levels at a point.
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
    list << o.pageIndex + 1 << " " << o.heightFactor << "\n";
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

}  // namespace
