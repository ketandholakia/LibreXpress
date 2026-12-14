// Baseline-only reproduction. Compile against b2bb143's ORIGINAL header/library,
// not the corrected sampleInk API. Never a production or CTest target.
#include "export_tiff_test_support.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include <windows.h>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
int main() {
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / ("qr1-baseline-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    const auto path = (dir / "cache.pdf").u8string();
    tt::MiniPdf pdf;
    pdf.page("1 0 0 0 k 0 0 100 200 re f 0 0 0 1 k 100 0 100 200 re f "
             "0 0 0 0 k BT /F 4 Tf 20 80 Td (small reverse text) Tj ET",
             "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>");
    { std::ofstream file(fs::u8path(path), std::ios::binary); file << pdf.build(); CHECK(file.good()); }
    pdffix::PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(path, &error));
    pdffix::PageSeparation display;
    CHECK(engine.extractPage(0, 1200, &display, &error));
    pdffix::InkSample before, after;
    CHECK(engine.sampleInk(0, 400, 400, false, &before));
    const auto reports = pdffix::preflightDocument(engine, pdffix::labelFlexoProfile(), nullptr, {});
    CHECK(reports.size() == 1 && reports[0].scanned);
    CHECK(engine.sampleInk(0, 400, 400, false, &after));
    std::printf("b2bb143 same display pixel (400,400): before C=%.1f K=%.1f; after preflight C=%.1f K=%.1f\n",
                before.values[0], before.values[3], after.values[0], after.values[3]);
    CHECK(before.values[0] > 99 && before.values[3] < 1);
    CHECK(after.values[0] < 1 && after.values[3] > 99);
    engine.closeDocument();
    fs::remove(fs::u8path(path)); fs::remove(dir);
    std::puts("H9 REPRODUCED: displayed cyan is reported as black after actual all-pages preflight.");
}
