// Phase 8.2 development probe (NOT a CTest target, never packaged; the packaging scripts exclude "*probe*.exe").
//
// Runs one real composite TIFF export through ExportJob + TiffExportBackend and prints one machine-readable line:
// pages/pixels, bands, peak working set (process, from GetProcessMemoryInfo), render/write/verify/total times, file size, container.
// One process per measurement so the peak working set belongs to exactly that export.
//
//   phase8_2_export_probe <in.pdf> <outFolder> <dpi> [compression=lzw|none|deflate|packbits|lzwp|deflatep] [mode=cmyk|rgb|gray]
//                         [container=auto|classic|bigtiff] [bandRows=0] [cancelAfterBands=0] [pages=all|N] [layout=single|perpage]
//
// cancelAfterBands > 0: requests cancellation after that many bands and reports the latency from request to job return.
#include <windows.h>
#include <psapi.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include "export/ExportJob.h"
#include "export/TiffExportBackend.h"

using namespace pdffix;
using namespace pdffix::pexport;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    if (argc < 4) { std::fprintf(stderr, "usage: phase8_2_export_probe in.pdf outFolder dpi [compression] [mode] [container] [bandRows] [cancelAfterBands] [pages] [layout]\n"); return 2; }
    const std::string pdf = argv[1], out = argv[2];
    auto arg = [&](int i, const char* d) { return i < argc ? std::string(argv[i]) : std::string(d); };
    ExportSettings s;
    s.source.path = pdf;
    s.source.generation = 1;
    s.destination.folder = out;
    s.destination.baseName = "probe";
    s.dpi = std::atof(argv[3]);
    const std::string comp = arg(4, "lzw"), mode = arg(5, "cmyk"), cont = arg(6, "auto");
    s.compression = comp == "none" ? TiffCompression::None : comp == "deflate" ? TiffCompression::Deflate : comp == "packbits" ? TiffCompression::PackBits
                  : comp == "lzwp" ? TiffCompression::LzwPredictor : comp == "deflatep" ? TiffCompression::DeflatePredictor : TiffCompression::Lzw;
    s.colorMode = mode == "rgb" ? TiffColorMode::CompositeRgb : mode == "gray" ? TiffColorMode::Gray : TiffColorMode::CompositeCmyk;
    s.container = cont == "classic" ? TiffContainer::Classic : cont == "bigtiff" ? TiffContainer::BigTiff : TiffContainer::Auto;
    const int bandRows = std::atoi(arg(7, "0").c_str());
    const int cancelAfter = std::atoi(arg(8, "0").c_str());
    const std::string pg = arg(9, "all");
    if (pg != "all") { s.pages.kind = PageScopeKind::SinglePage; s.pages.singlePageIndex = std::atoi(pg.c_str()) - 1; }
    if (arg(10, "single") == "perpage") s.layout = TiffLayout::FilePerPage;
    fs::create_directories(fs::u8path(out));
    const std::string tmp = (fs::path(fs::u8path(out)) / "_tmp").u8string();
    fs::create_directories(fs::u8path(tmp));

    using clk = std::chrono::steady_clock;
    ExportJob* jp = nullptr;
    clk::time_point tCancel{};
    TiffExportBackend::Options bo;
    if (bandRows > 0) { bo.allowDiagnosticBanding = true; bo.bandRowsOverride = bandRows; }
    if (cancelAfter > 0) bo.afterBand = [&](int, int, int band) { static int n = 0; if (++n == cancelAfter && jp) { tCancel = clk::now(); jp->cancel(); } (void)band; };
    auto backend = std::make_shared<TiffExportBackend>(bo);
    ExportJobConfig cfg;
    cfg.settings = s;
    cfg.backend = backend;
    cfg.tempRoot = tmp;
    ExportJob job(cfg);
    jp = &job;
    const auto t0 = clk::now();
    ExportResult r = job.run();
    const auto t1 = clk::now();
    PROCESS_MEMORY_COUNTERS pmc{};
    GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc);

    std::uint64_t bytes = 0;
    for (auto& f : r.published) { std::error_code ec; bytes += fs::file_size(fs::u8path(f), ec); }
    const auto& st = backend->stats();
    const ExportFileStats f0 = st.empty() ? ExportFileStats{} : st[0];
    const char* term = r.terminal == ExportState::Completed ? "Completed" : r.terminal == ExportState::Cancelled ? "Cancelled" : "Failed";
    const double cancelLatMs = cancelAfter > 0 && tCancel.time_since_epoch().count() != 0 ? std::chrono::duration<double, std::milli>(t1 - tCancel).count() : -1.0;
    std::uint64_t w = 0, h = 0;
    if (!r.plan.pages.empty()) { w = r.plan.pages[0].raster.widthPx; h = r.plan.pages[0].raster.heightPx; }
    std::printf("RESULT terminal=%s code=%s strategy=%s dpi=%.0f comp=%s mode=%s files=%zu pages=%d px=%llux%llu bands=%llu bandRowsPlan=%d peakBandMiB=%.1f "
                "estPeakMiB=%.1f (raw=%.1f inter=%.1f cache=%.1f enc=%.1f ver=%.1f base=%.1f) peakWorkingSetMiB=%.1f "
                "renderMs=%.0f writeMs=%.0f verifyMs=%.0f totalMs=%.0f wallMs=%.0f fileBytes=%llu adjustedPdfBytes=%llu cancelLatencyMs=%.1f cleanup=%d\n",
                term, r.error.code.c_str(), toString(r.plan.selectedStrategy), s.dpi, comp.c_str(), mode.c_str(), r.published.size(), f0.pages, static_cast<unsigned long long>(w), static_cast<unsigned long long>(h),
                static_cast<unsigned long long>(f0.bands), r.plan.bandRows, static_cast<double>(f0.peakPixmapBytes) / 1048576.0,
                static_cast<double>(r.plan.estimatedPeakMemoryBytes) / 1048576.0,
                static_cast<double>(r.plan.memory.rawRasterBytes) / 1048576.0,
                static_cast<double>(r.plan.memory.intermediateAllocBytes) / 1048576.0,
                static_cast<double>(r.plan.memory.mupdfCacheBytes) / 1048576.0,
                static_cast<double>(r.plan.memory.encoderBufferBytes) / 1048576.0,
                static_cast<double>(r.plan.memory.verificationBufferBytes) / 1048576.0,
                static_cast<double>(r.plan.memory.baselineProcessBytes) / 1048576.0,
                static_cast<double>(pmc.PeakWorkingSetSize) / 1048576.0, f0.renderMs, f0.writeMs, f0.verifyMs, f0.totalMs,
                std::chrono::duration<double, std::milli>(t1 - t0).count(), static_cast<unsigned long long>(bytes),
                static_cast<unsigned long long>(f0.adjustedPdfBytes), cancelLatMs, r.cleanupComplete ? 1 : 0);
    if (!r.error.message.empty()) std::printf("ERROR %s\n", r.error.message.c_str());
    for (auto& i : r.issues) std::printf("ISSUE %s %s: %s\n", i.severity == IssueSeverity::Error ? "error" : "warn", i.code.c_str(), i.message.c_str());
    for (auto& f : r.published) std::printf("FILE %s\n", f.c_str());
    return r.terminal == ExportState::Completed ? 0 : 1;
}
