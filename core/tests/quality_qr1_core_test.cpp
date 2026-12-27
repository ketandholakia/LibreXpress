#include "export_tiff_test_support.h"
#include "Bleed.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "detail/RowWorkers.h"

#include <atomic>
#include <limits>
#include <system_error>
#include <thread>
#include "export/ExportFileOps.h"  // currentProcessId(): portable process id

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace pdffix;
namespace fs = std::filesystem;

int main() {
    const auto dir = fs::temp_directory_path() / ("qr1-core-" + std::to_string(pdffix::pexport::currentProcessId()));
    fs::create_directories(dir);
    const auto path = (dir / "source.pdf").u8string();
    tt::MiniPdf pdf;
    // Small white text forces the actual all-pages preflight raster path.
    pdf.page("1 0 0 0 k 0 0 100 200 re f 0 0 0 1 k 100 0 100 200 re f "
             "0 0 0 0 k BT /F 4 Tf 20 80 Td (small reverse text) Tj ET",
             "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>");
    {
        std::ofstream file(fs::u8path(path), std::ios::binary);
        file << pdf.build();
        CHECK(file.good());
    }
    PdfSeparationEngine engine, after;
    std::string error;
    CHECK(engine.loadDocument(path, &error));
    PageSeparation display, scratch, region;
    CHECK(engine.extractPage(0, 1200, &display, &error));
    InkSample before, sample;
    CHECK(engine.sampleInk(display, 1100, 600, false, &before));
    CHECK(before.values[3] > 99.f);
    int rasterPhases = 0;
    const auto reports = preflightDocument(engine, labelFlexoProfile(), nullptr, {},
        [&](int, const char* phase, double) { if (std::string(phase) == "raster") ++rasterPhases; });
    CHECK(reports.size() == 1 && reports[0].scanned && rasterPhases == 1);
    CHECK(engine.sampleInk(display, 1100, 600, false, &sample));
    CHECK(sample.values[3] == before.values[3] && sample.tac == before.tac);
    CHECK(engine.extractPage(0, 600, &scratch, &error, false));
    CHECK(scratch.samplingId == 0);
    CHECK(engine.sampleInk(display, 1100, 600, false, &sample));
    CHECK(!engine.sampleInk(scratch, 10, 10, false, &sample));
    CHECK(engine.extractRegion(0, 100, 0, 200, 100, 2, &region, &error));
    CHECK(engine.sampleInk(region, 100, 100, true, &sample));
    CHECK(engine.extractPage(0, 600, &scratch, &error, false));
    CHECK(engine.sampleInk(region, 100, 100, true, &sample)); // background must preserve detail too
    CHECK(preflightDocument(engine, labelFlexoProfile(), nullptr, {}).size() == 1);
    CHECK(engine.sampleInk(region, 100, 100, true, &sample));
    CHECK(!engine.sampleInk(display, 100, 100, true, &sample));
    CHECK(!engine.sampleInk(region, 100, 100, false, &sample));
    const auto oldRegion = region;
    CHECK(engine.extractRegion(0, 0, 0, 100, 100, 2, &region, &error));
    CHECK(!engine.sampleInk(oldRegion, 100, 100, true, &sample)); // same dimensions, different origin
    CHECK(engine.sampleInk(region, 100, 100, true, &sample));
    CHECK(sample.values[0] > 99.f && sample.values[3] < 1.f);
    CHECK(after.loadDocument(path, &error));
    CHECK(after.extractPage(0, 1200, &scratch, &error));
    CHECK(!after.sampleInk(display, 10, 10, false, &sample)); // Before/After engine mismatch
    CHECK(engine.extractPage(0, 1200, &scratch, &error));
    CHECK(!engine.sampleInk(display, 10, 10, false, &sample)); // same-size rerender
    auto altered = scratch;
    altered.widthPx--;
    CHECK(!engine.sampleInk(altered, 10, 10, false, &sample));
    altered = scratch; altered.heightPx--;
    CHECK(!engine.sampleInk(altered, 10, 10, false, &sample));
    altered = scratch; altered.planes.pop_back();
    CHECK(!engine.sampleInk(altered, 10, 10, false, &sample));
    engine.closeDocument();
    CHECK(engine.loadDocument(path, &error));
    CHECK(engine.extractPage(0, 1200, &display, &error));
    CHECK(!engine.sampleInk(scratch, 10, 10, false, &sample)); // stale document

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    CHECK(!engine.extractRegion(0, 200, 0, 201, 100, 2, &region, &error));
    CHECK(!engine.extractRegion(0, 0, 200, 100, 201, 2, &region, &error));
    CHECK(!engine.extractRegion(0, 100, 0, 50, 100, 2, &region, &error));
    CHECK(!engine.extractRegion(0, nan, 0, 100, 100, 2, &region, &error));
    CHECK(!engine.extractRegion(0, 0, 0, inf, 100, 2, &region, &error));
    CHECK(!engine.extractRegion(0, 0, 0, 100, 100, nan, &region, &error));
    CHECK(!engine.extractRegion(0, 0, 0, 100, 100, inf, &region, &error));
    CHECK(engine.extractRegion(0, 0, 0, 1, 1, 1e30f, &region, &error));
    CHECK(region.widthPx == 4096 && region.heightPx == 4096);
    const auto tallPath = (dir / "tall.pdf").u8string();
    tt::MiniPdf tallPdf;
    tallPdf.page("", "", "/MediaBox [0 0 2 1000000000]");
    { std::ofstream f(fs::u8path(tallPath), std::ios::binary); f << tallPdf.build(); CHECK(f.good()); }
    PdfSeparationEngine tall;
    CHECK(tall.loadDocument(tallPath, &error));
    CHECK(!tall.extractPage(0, 4096, &scratch, &error));
    CHECK(error.find("representable") != std::string::npos);
    tall.closeDocument();
    const auto widePath = (dir / "wide.pdf").u8string();
    tt::MiniPdf widePdf;
    widePdf.page("", "", "/MediaBox [0 0 1000000000 200]");
    { std::ofstream f(fs::u8path(widePath), std::ios::binary); f << widePdf.build(); CHECK(f.good()); }
    PdfSeparationEngine wide;
    CHECK(wide.loadDocument(widePath, &error));
    // At this magnitude adding .001f does not advance a float; an explicit
    // edge comparison must reject the zero-width clamped interval.
    CHECK(!wide.extractRegion(0, 1e9f, 0, 1e9f + 256.f, 100, 1, &region, &error));
    wide.closeDocument();
    BleedPlan plan;
    const auto out = (dir / "invalid-bleed.pdf").u8string();
    CHECK(!writeBleed(path, out, plan, &error));
    CHECK(error.find("page count") != std::string::npos && !fs::exists(fs::u8path(out)));
    plan.pages.resize(2);
    CHECK(!writeBleed(path, out, plan, &error));
    CHECK(!fs::exists(fs::u8path(out)));
    plan.pages.resize(1);
    plan.pages[0].page = 1;
    CHECK(!writeBleed(path, out, plan, &error));
    CHECK(error.find("page index") != std::string::npos && !fs::exists(fs::u8path(out)));
    PageObjects objects;
    CHECK(engine.scanObjects(0, &objects, &error));
    bool textChecked = false;
    for (auto& object : objects.objects) if (object.kind == ObjKind::Text) {
        textChecked = true;
        object.x0 = nan;
        (void)runPreflight(objects, labelFlexoProfile(), nullptr, &display);
        object.x0 = -1e30f; object.x1 = 1e30f;
        object.y0 = -1e30f; object.y1 = 1e30f;
        (void)runPreflight(objects, labelFlexoProfile(), nullptr, &display);
    }
    CHECK(textChecked);
    for (int failAt : {0, 1, 3}) {
        std::atomic<int> finished{0};
        int launches = 0;
        const bool ok = detail::runRowWorkers(100, 4,
            [&](int, int) { ++finished; }, [&](auto task) {
                if (launches++ == failAt) throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
                return std::thread(std::move(task));
            });
        CHECK(!ok && finished.load() == failAt); // all started workers joined before returning
    }
    std::atomic<int> rows{0};
    CHECK(detail::runRowWorkers(101, 4, [&](int a, int b) { rows += b - a; },
                                [](auto task) { return std::thread(std::move(task)); }));
    CHECK(rows.load() == 101);
    engine.closeDocument();
    after.closeDocument();
    fs::remove(fs::u8path(path));
    fs::remove(fs::u8path(tallPath));
    fs::remove(fs::u8path(widePath));
    fs::remove(dir);
    std::puts("QR-1 core: cache identity/preflight, bounds, bleed plan and thread-failure checks passed.");
}
