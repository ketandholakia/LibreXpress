// First-page rendering for the Explorer preview handler
// (docs/prepress/PREVIEW_HANDLER_SPEC.md, section 8).
#include "PreviewRender.h"
#include "MupdfContext.h"

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

using pdffix::PreviewBitmap;
using pdffix::PreviewDocument;
using pdffix::PreviewStatus;

static int failures = 0;
#define CHECK(condition)                                                   \
    do {                                                                   \
        if (!(condition)) {                                                \
            std::printf("FAIL line %d: %s\n", __LINE__, #condition);       \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

using Bytes = std::vector<std::uint8_t>;

// A one-page PDF, 200 x 100 points, with a black rectangle and black text.
static Bytes onePage(const std::string& mediaBox = "0 0 200 100") {
    const std::string content = "0 0 0 1 k 20 20 60 60 re f BT /F1 24 Tf 100 40 Td (Text) Tj ET";
    const std::string objects[] = {
        "<</Type/Catalog/Pages 2 0 R>>",
        "<</Type/Pages/Kids[3 0 R]/Count 1>>",
        "<</Type/Page/Parent 2 0 R/MediaBox[" + mediaBox +
            "]/Contents 4 0 R/Resources<</Font<</F1 5 0 R>>>>>>",
        "<</Length " + std::to_string(content.size()) + ">>stream\n" + content + "\nendstream",
        "<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>"};
    std::string pdf = "%PDF-1.7\n";
    std::vector<std::size_t> offsets;
    int number = 1;
    for (const std::string& object : objects) {
        offsets.push_back(pdf.size());
        pdf += std::to_string(number++) + " 0 obj" + object + "endobj\n";
    }
    const std::size_t xref = pdf.size();
    pdf += "xref\n0 6\n0000000000 65535 f \n";
    for (std::size_t offset : offsets) {
        char line[24];
        std::snprintf(line, sizeof(line), "%010zu 00000 n \n", offset);
        pdf += line;
    }
    pdf += "trailer<</Size 6/Root 1 0 R>>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return Bytes(pdf.begin(), pdf.end());
}

static Bytes readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// onePage() saved again with AES encryption and a password to open it.
static Bytes encrypted() {
    Bytes plain = onePage();
    Bytes result;
    fz_context* ctx = pdffix::newMupdfContext(FZ_STORE_DEFAULT);
    fz_stream* stream = nullptr;
    pdf_document* doc = nullptr;
    fz_buffer* buffer = nullptr;
    fz_output* out = nullptr;
    fz_var(stream);
    fz_var(doc);
    fz_var(buffer);
    fz_var(out);
    fz_try(ctx) {
        stream = fz_open_memory(ctx, plain.data(), plain.size());
        doc = pdf_open_document_with_stream(ctx, stream);
        buffer = fz_new_buffer(ctx, 4096);
        out = fz_new_output_with_buffer(ctx, buffer);
        pdf_write_options options = pdf_default_write_options;
        options.do_encrypt = PDF_ENCRYPT_AES_256;
        options.permissions = -1;
        fz_strlcpy(options.upwd_utf8, "secret", sizeof(options.upwd_utf8));
        fz_strlcpy(options.opwd_utf8, "owner", sizeof(options.opwd_utf8));
        pdf_write_document(ctx, doc, out, &options);
        fz_close_output(ctx, out);
        unsigned char* data = nullptr;
        const std::size_t size = fz_buffer_storage(ctx, buffer, &data);
        result.assign(data, data + size);
    }
    fz_always(ctx) {
        fz_drop_output(ctx, out);
        fz_drop_buffer(ctx, buffer);
        pdf_drop_document(ctx, doc);
        fz_drop_stream(ctx, stream);
    }
    fz_catch(ctx) {
        result.clear();
    }
    fz_drop_context(ctx);
    return result;
}

static const std::uint8_t* pixel(const PreviewBitmap& bitmap, int x, int y) {
    return bitmap.bgra.data() + (static_cast<std::size_t>(y) * bitmap.width + x) * 4;
}

int main() {
    PreviewBitmap bitmap;

    {  // White paper, black artwork, fitted to the pane.
        PreviewDocument document;
        CHECK(document.render(100, 100, bitmap) == PreviewStatus::NotLoaded);
        CHECK(document.load(onePage()) == PreviewStatus::Ok);
        CHECK(document.render(400, 400, bitmap) == PreviewStatus::Ok);
        CHECK(bitmap.width == 400 && bitmap.height == 200);
        CHECK(bitmap.bgra.size() == 400u * 200u * 4u);
        if (!bitmap.bgra.empty()) {
            const std::uint8_t* paper = pixel(bitmap, 2, 2);
            CHECK(paper[0] == 255 && paper[1] == 255 && paper[2] == 255 && paper[3] == 255);
            const std::uint8_t* ink = pixel(bitmap, 100, 100);  // inside the rectangle
            CHECK(ink[0] < 80 && ink[1] < 80 && ink[2] < 80);
        }
        // A new pane size, then none at all.
        CHECK(document.render(100, 400, bitmap) == PreviewStatus::Ok);
        CHECK(bitmap.width == 100 && bitmap.height == 50);
        CHECK(document.render(0, -5, bitmap) == PreviewStatus::Ok);
        CHECK(bitmap.bgra.empty());
    }

    {  // Files that cannot be shown.
        PreviewDocument document;
        CHECK(document.load({}) == PreviewStatus::Unreadable);
        CHECK(document.load(Bytes{'n', 'o', 't', ' ', 'a', ' ', 'P', 'D', 'F'}) ==
              PreviewStatus::Unreadable);
        CHECK(document.load(Bytes(pdffix::kPreviewMaxBytes + 1, 0)) == PreviewStatus::TooLarge);
        CHECK(document.render(100, 100, bitmap) == PreviewStatus::NotLoaded);

        const Bytes locked = encrypted();
        CHECK(!locked.empty());
        CHECK(document.load(locked) == PreviewStatus::Encrypted);

        // Cut short: MuPDF may repair it or not, but must not crash.
        Bytes half = onePage();
        half.resize(half.size() / 2);
        if (document.load(half) == PreviewStatus::Ok) document.render(100, 100, bitmap);

        // MuPDF substitutes a page size for an empty MediaBox.
        if (document.load(onePage("0 0 0 0")) == PreviewStatus::Ok)
            document.render(100, 100, bitmap);

        // A good file still opens after the bad ones.
        CHECK(document.load(onePage()) == PreviewStatus::Ok);
    }

    // CMYK, spot and transparency fixtures.
    for (const char* name : {"cmyk_spot_test.pdf", "transparency.pdf", "diecut_overprint.pdf"}) {
        PreviewDocument document;
        CHECK(document.load(readFile(std::string(PDFFIX_TESTDATA_DIR) + "/" + name)) ==
              PreviewStatus::Ok);
        CHECK(document.render(600, 800, bitmap) == PreviewStatus::Ok);
        CHECK(!bitmap.bgra.empty());
    }

    {  // Two handlers on two threads, as prevhost.exe may run them.
        bool ok[2] = {false, false};
        auto work = [](bool* result) {
            bool all = true;
            for (int i = 0; i < 50; ++i) {
                PreviewDocument document;
                PreviewBitmap own;
                all = all && document.load(onePage()) == PreviewStatus::Ok &&
                      document.render(200, 200, own) == PreviewStatus::Ok;
            }
            *result = all;
        };
        std::thread first(work, &ok[0]);
        std::thread second(work, &ok[1]);
        first.join();
        second.join();
        CHECK(ok[0] && ok[1]);
    }

    std::printf(failures ? "%d check(s) failed\n" : "preview_render_test passed\n", failures);
    return failures ? 1 : 0;
}
