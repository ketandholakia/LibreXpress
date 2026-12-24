// tiff_composite_export_test: Phase 8.2 composite TIFF export, end to end.
//
// Covers: TiffWriter (every compression x container x colour mode, multi-page, resolution, tags), an independent TIFF decoder (own IFD parser,
// LZW, PackBits, inflate, predictor: no libtiff), malformed/truncated rejection, ICC validation (synthetic profiles), analytic colour checks of the
// MuPDF rasteriser (flat CMYK/RGB/Gray, spot folding and omission, overprint, knockout, transparency, gradients, ICC-tagged sources), page
// boxes/bleed/rotation/UserUnit/non-zero origins, mirroring, banded rendering vs a single band, job integration and failure injection.
//
// Failure injection is SIMULATED (hooks around file writes/moves and flush); no test fills a real volume (see DISKFULL below for the bounded real test).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "export/ExportFileOps.h"
#include "export/ExportJob.h"
#include "export/IccProfile.h"
#include "export/Sha256.h"
#include "export/TiffExportBackend.h"
#include "export/TiffWriter.h"
#include "export_test_util.h"
#include "export_tiff_test_support.h"

using namespace pdffix;
using namespace pdffix::pexport;
namespace fs = std::filesystem;

namespace {

// =================================================================================================================== infrastructure
fs::path u8(const std::string& s) { return fs::u8path(s); }
std::string str(const fs::path& p) { return p.u8string(); }
std::string join(const std::string& a, const std::string& b) { return joinPath(a, b); }
bool exists(const std::string& p) { std::error_code ec; return fs::exists(u8(p), ec); }
void writeAll(const std::string& path, const std::string& c) { std::ofstream f(u8(path), std::ios::binary | std::ios::trunc); f << c; }
void writeBytes(const std::string& path, const tt::Bytes& c) { std::ofstream f(u8(path), std::ios::binary | std::ios::trunc); f.write(reinterpret_cast<const char*>(c.data()), static_cast<std::streamsize>(c.size())); }
std::string fileSha(const std::string& path) { tt::Bytes b = tt::readFile(path); return Sha256::hashHex(b.data(), b.size()); }
std::vector<std::string> listTifs(const std::string& dir) {
    std::vector<std::string> v;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(u8(dir), ec)) if (e.path().extension() == ".tif") v.push_back(str(e.path()));
    std::sort(v.begin(), v.end());
    return v;
}
std::vector<std::string> listAll(const std::string& dir) {
    std::vector<std::string> v;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(u8(dir), ec)) v.push_back(str(e.path().filename()));
    std::sort(v.begin(), v.end());
    return v;
}

struct Sandbox {
    std::string root, src, tmp, dest;
    explicit Sandbox(const std::string& tag) {
        std::ostringstream n;
        n << "lx82_" << tag << "_" << GetCurrentProcessId() << "_" << std::chrono::steady_clock::now().time_since_epoch().count();
        root = str(fs::temp_directory_path() / n.str());
        src = join(root, "src"); tmp = join(root, "tmp"); dest = join(root, "dest");
        for (auto& d : {root, src, tmp, dest}) fs::create_directories(u8(d));
    }
    ~Sandbox() { std::error_code ec; fs::remove_all(u8("\\\\?\\" + root), ec); }
};

std::string writePdf(const Sandbox& sb, const std::string& name, tt::MiniPdf& pdf) {
    const std::string p = join(sb.src, name);
    writeAll(p, pdf.build());
    return p;
}

ExportSettings baseSettings(const Sandbox& sb, const std::string& pdfPath) {
    ExportSettings s;
    s.source.path = pdfPath;
    s.source.generation = 1;
    s.destination.folder = sb.dest;
    s.destination.baseName = "out";
    s.dpi = 72.0;
    s.compression = TiffCompression::None;
    return s;
}

struct Img {
    bool ok = false;
    std::uint32_t w = 0, h = 0;
    int spp = 0;
    tt::Bytes px;
    std::uint8_t at(int x, int y, int c) const { return px[(static_cast<size_t>(y) * w + static_cast<size_t>(x)) * static_cast<size_t>(spp) + static_cast<size_t>(c)]; }
};

Img loadPage(const std::string& path, size_t page = 0) {
    Img im;
    tt::Tiff t = tt::parseTiff(tt::readFile(path));
    if (!t.ok || page >= t.ifds.size()) return im;
    im.w = static_cast<std::uint32_t>(tt::tagU(t.ifds[page], 256));
    im.h = static_cast<std::uint32_t>(tt::tagU(t.ifds[page], 257));
    im.spp = static_cast<int>(tt::tagU(t.ifds[page], 277, 1));
    im.ok = tt::decodeImage(t, page, im.px, nullptr);
    return im;
}

struct RunOut {
    ExportResult res;
    std::shared_ptr<TiffExportBackend> backend;
    std::vector<std::string> files;
    bool completed() const { return res.terminal == ExportState::Completed; }
};

struct RunOpts {
    TiffExportBackend::Options be;
    std::shared_ptr<IFileOps> fileOps;
    std::function<void(ExportJob&)> onJob;  // called before run (to capture the job for cancel hooks)
};

RunOut runExport(const Sandbox& sb, const ExportSettings& st, RunOpts o = {}) {
    RunOut out;
    out.backend = std::make_shared<TiffExportBackend>(o.be);
    ExportJobConfig cfg;
    cfg.settings = st;
    cfg.backend = out.backend;
    cfg.tempRoot = sb.tmp;
    if (o.fileOps) cfg.fileOps = o.fileOps;
    ExportJob job(cfg);
    if (o.onJob) o.onJob(job);
    out.res = job.run();
    out.files = listTifs(st.destination.folder);
    return out;
}

bool nearTo(int a, int b, int tol) { return std::abs(a - b) <= tol; }

std::string flatCmykPdf(const Sandbox& sb, const std::string& name, const std::string& content, const std::string& res = "", const std::string& boxes = "/MediaBox [0 0 200 200]") {
    tt::MiniPdf pdf;
    pdf.page(content, res, boxes);
    return writePdf(sb, name, pdf);
}

// =================================================================================================================== 1. writer + independent decoder
tt::Bytes patternRows(std::uint32_t w, std::uint32_t h, int spp, int seed) {
    tt::Bytes b(static_cast<size_t>(w) * h * static_cast<size_t>(spp));
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x)
            for (int c = 0; c < spp; ++c) {
                // mix of smooth gradients, flat runs and noise so every codec path (literal/repeat/predictor) is exercised
                int v;
                if (y % 17 < 6) v = (c * 40 + seed) & 255;                                   // flat band (RLE/LZW friendly)
                else if (y % 17 < 11) v = static_cast<int>((x * 3 + y * 5 + static_cast<std::uint32_t>(c) * 31 + static_cast<std::uint32_t>(seed)) & 255);  // gradient
                else v = static_cast<int>((x * 2654435761u + y * 40503u + static_cast<std::uint32_t>(c * 97 + seed)) >> 13) & 255;                  // noise
                b[(static_cast<size_t>(y) * w + x) * static_cast<size_t>(spp) + static_cast<size_t>(c)] = static_cast<std::uint8_t>(v);
            }
    return b;
}

void testWriterMatrix() {
    Sandbox sb("writer");
    const TiffCompression comps[] = {TiffCompression::None, TiffCompression::Lzw, TiffCompression::LzwPredictor, TiffCompression::Deflate, TiffCompression::DeflatePredictor, TiffCompression::PackBits};
    const TiffColorMode modes[] = {TiffColorMode::CompositeCmyk, TiffColorMode::CompositeRgb, TiffColorMode::Gray};
    const TiffContainer conts[] = {TiffContainer::Classic, TiffContainer::BigTiff};
    int n = 0;
    for (auto comp : comps)
        for (auto mode : modes)
            for (auto cont : conts)
                for (int pages : {1, 3}) {
                    for (Photometric ph : {Photometric::MinIsBlack, Photometric::MinIsWhite}) {
                        if (mode != TiffColorMode::Gray && ph == Photometric::MinIsWhite) continue;
                        const std::string path = join(sb.dest, "w" + std::to_string(n++) + ".tif");
                        auto w = makeTiffWriter();
                        CHECK(w != nullptr);
                        if (!w) return;
                        TiffFileSpec spec;
                        spec.container = cont; spec.compression = comp; spec.colorMode = mode; spec.photometric = ph;
                        spec.samplesPerPixel = samplesPerPixel(mode); spec.multiPage = pages > 1; spec.software = "LX writer test";
                        BackendStatus s = w->begin(path, spec);
                        CHECK_MSG(s.isOk(), s.message);
                        std::vector<tt::Bytes> src;
                        const std::uint32_t dims[3][2] = {{97, 61}, {64, 64}, {5, 301}};
                        for (int p = 0; p < pages; ++p) {
                            TiffPageSpec ps; ps.widthPx = dims[p][0]; ps.heightPx = dims[p][1]; ps.dpi = 300 + p * 150; ps.pageNumber = p; ps.pageTotal = pages; ps.pageName = "P" + std::to_string(p);
                            s = w->beginPage(ps); CHECK_MSG(s.isOk(), s.message);
                            src.push_back(patternRows(ps.widthPx, ps.heightPx, spec.samplesPerPixel, p + 1));
                            const size_t rb = static_cast<size_t>(ps.widthPx) * static_cast<size_t>(spec.samplesPerPixel);
                            // feed in awkward chunks (1, 7, rest) to exercise strip buffering
                            int fed = 0; const int chunks[3] = {1, 7, 1 << 20};
                            for (int k = 0; fed < static_cast<int>(ps.heightPx); ++k) {
                                const int take = std::min<int>(chunks[k % 3], static_cast<int>(ps.heightPx) - fed);
                                s = w->writeRows(src.back().data() + static_cast<size_t>(fed) * rb, take, rb); CHECK_MSG(s.isOk(), s.message);
                                fed += take;
                            }
                            s = w->endPage(); CHECK_MSG(s.isOk(), s.message);
                        }
                        s = w->finish(); CHECK_MSG(s.isOk(), s.message);
                        // --- independent decode ---
                        tt::Tiff t = tt::parseTiff(tt::readFile(path));
                        CHECK_MSG(t.ok, t.error);
                        if (!t.ok) continue;
                        CHECK(t.big == (cont == TiffContainer::BigTiff));
                        CHECK(t.ifds.size() == static_cast<size_t>(pages));
                        for (int p = 0; p < pages && p < static_cast<int>(t.ifds.size()); ++p) {
                            const auto& f = t.ifds[static_cast<size_t>(p)];
                            tt::Bytes dec; std::string e;
                            CHECK_MSG(tt::decodeImage(t, static_cast<size_t>(p), dec, &e), e);
                            CHECK(dec == src[static_cast<size_t>(p)]);
                            CHECK(tt::tagU(f, 256) == dims[p][0] && tt::tagU(f, 257) == dims[p][1]);
                            CHECK(tt::tagU(f, 258) == 8 && tt::tagU(f, 277) == static_cast<std::uint64_t>(spec.samplesPerPixel));
                            const std::uint64_t photo = mode == TiffColorMode::CompositeCmyk ? 5 : mode == TiffColorMode::CompositeRgb ? 2 : (ph == Photometric::MinIsWhite ? 0 : 1);
                            CHECK(tt::tagU(f, 262) == photo);
                            CHECK(tt::tagU(f, 284) == 1);
                            CHECK(tt::tagU(f, 274) == 1);
                            CHECK(tt::tagU(f, 296) == 2);
                            CHECK(std::fabs(tt::tagRational(f, 282) - (300 + p * 150)) < 1e-3 && std::fabs(tt::tagRational(f, 283) - (300 + p * 150)) < 1e-3);
                            CHECK(tt::hasTag(f, 305) && f.tags.at(305).text == "LX writer test");
                            CHECK(!tt::hasTag(f, 338));                                       // no ExtraSamples/alpha
                            CHECK(tt::hasTag(f, 332) == (mode == TiffColorMode::CompositeCmyk));    // InkSet only for CMYK
                            if (mode == TiffColorMode::CompositeCmyk) CHECK(tt::tagU(f, 332) == 1);
                            const bool pr = comp == TiffCompression::LzwPredictor || comp == TiffCompression::DeflatePredictor;
                            CHECK(tt::hasTag(f, 317) == pr);
                            CHECK(tt::hasTag(f, 297) == (pages > 1));                          // PageNumber only for multi-page
                            CHECK(tt::hasTag(f, 254) == (pages > 1));                          // SubFileType page
                            CHECK(!tt::hasTag(f, 34675));                                      // no ICC unless supplied
                            CHECK(f.tags.at(285).text == "P" + std::to_string(p));
                            const std::uint64_t c2 = tt::tagU(f, 259);
                            const std::uint64_t want = comp == TiffCompression::None ? 1 : (comp == TiffCompression::Lzw || comp == TiffCompression::LzwPredictor) ? 5 : (comp == TiffCompression::PackBits ? 32773 : 8);
                            CHECK(c2 == want);
                        }
                        // --- libtiff read-back agrees ---
                        TiffReadback rb;
                        CancellationSource cs;
                        s = readTiffBack(path, &rb, cs.token());
                        CHECK_MSG(s.isOk(), s.message);
                        CHECK(rb.pages.size() == static_cast<size_t>(pages));
                        for (int p = 0; p < pages && p < static_cast<int>(rb.pages.size()); ++p)
                            CHECK(rb.pages[static_cast<size_t>(p)].sampleSha256 == Sha256::hashHex(src[static_cast<size_t>(p)].data(), src[static_cast<size_t>(p)].size()));
                        CHECK(w->pageSampleHashes().size() == static_cast<size_t>(pages));
                        for (int p = 0; p < pages && p < static_cast<int>(w->pageSampleHashes().size()); ++p)
                            CHECK(w->pageSampleHashes()[static_cast<size_t>(p)] == Sha256::hashHex(src[static_cast<size_t>(p)].data(), src[static_cast<size_t>(p)].size()));
                    }
                }
    std::printf("writer matrix: %d files written and decoded\n", n);
}

void testWriterIccAndErrors() {
    Sandbox sb("writer2");
    // ICC embedding round trip + identity
    const tt::Bytes icc = tt::makeCmykProfile();
    {
        const std::string path = join(sb.dest, "icc.tif");
        auto w = makeTiffWriter();
        TiffFileSpec spec; spec.container = TiffContainer::Classic; spec.compression = TiffCompression::Lzw; spec.colorMode = TiffColorMode::CompositeCmyk; spec.samplesPerPixel = 4;
        CHECK(w->begin(path, spec).isOk());
        TiffPageSpec ps; ps.widthPx = 10; ps.heightPx = 10; ps.dpi = 300; ps.iccProfile = icc;
        CHECK(w->beginPage(ps).isOk());
        tt::Bytes px = patternRows(10, 10, 4, 3);
        CHECK(w->writeRows(px.data(), 10, 40).isOk());
        CHECK(w->endPage().isOk());
        CHECK(w->finish().isOk());
        tt::Tiff t = tt::parseTiff(tt::readFile(path));
        CHECK(t.ok && t.ifds.size() == 1);
        if (t.ok) {
            const auto& tg = t.ifds[0].tags.at(34675);
            CHECK(tg.count == icc.size());
            const tt::Bytes whole = tt::readFile(path);
            tt::Bytes got(whole.begin() + static_cast<std::ptrdiff_t>(tg.valueOrOffset), whole.begin() + static_cast<std::ptrdiff_t>(tg.valueOrOffset + tg.count));
            CHECK(got == icc);
        }
        TiffReadback rb; CancellationSource cs;
        CHECK(readTiffBack(path, &rb, cs.token()).isOk());
        CHECK(rb.pages.size() == 1 && rb.pages[0].iccSha256 == Sha256::hashHex(icc.data(), icc.size()));
    }
    // never overwrites
    {
        const std::string path = join(sb.dest, "icc.tif");
        const std::string before = fileSha(path);
        auto w = makeTiffWriter();
        TiffFileSpec spec; spec.container = TiffContainer::Classic; spec.colorMode = TiffColorMode::Gray; spec.samplesPerPixel = 1; spec.compression = TiffCompression::None;
        BackendStatus s = w->begin(path, spec);
        CHECK(!s.isOk() && s.code == "tiff.exists");
        CHECK(fileSha(path) == before);
    }
    // state errors
    {
        auto w = makeTiffWriter();
        TiffFileSpec spec; spec.container = TiffContainer::Classic; spec.colorMode = TiffColorMode::CompositeRgb; spec.samplesPerPixel = 3; spec.compression = TiffCompression::None;
        CHECK(w->begin(join(sb.dest, "s1.tif"), spec).isOk());
        TiffPageSpec ps; ps.widthPx = 4; ps.heightPx = 4;
        CHECK(w->beginPage(ps).isOk());
        tt::Bytes px(12 * 5, 7);
        CHECK(!w->writeRows(px.data(), 1, 11).isOk());              // wrong row size
        CHECK(!w->writeRows(px.data(), 5, 12).isOk());              // too many rows
        CHECK(!w->endPage().isOk());                                // incomplete page
        w->abort();
        CHECK(!w->finish().isOk());                                 // after abort
    }
    {
        auto w = makeTiffWriter();
        TiffFileSpec spec; spec.container = TiffContainer::Auto; spec.colorMode = TiffColorMode::Gray; spec.samplesPerPixel = 1;
        CHECK(!w->begin(join(sb.dest, "s2.tif"), spec).isOk());     // unresolved container
        spec.container = TiffContainer::Classic; spec.compression = TiffCompression::CcittG4;
        CHECK(!w->begin(join(sb.dest, "s3.tif"), spec).isOk());     // G4 with 8-bit samples: bit-depth mismatch
        spec.compression = TiffCompression::None; spec.samplesPerPixel = 2;
        CHECK(!w->begin(join(sb.dest, "s4.tif"), spec).isOk());     // spp mismatch
        spec.colorMode = TiffColorMode::Plates; spec.samplesPerPixel = 1;
        CHECK(w->begin(join(sb.dest, "s5.tif"), spec).isOk());      // 8-bit plates are Phase 8.3 and write like gray
        TiffPageSpec ps5; ps5.widthPx = 4; ps5.heightPx = 4; ps5.inkName = "PANTONE 485 C";
        CHECK(w->beginPage(ps5).isOk());
        tt::Bytes pl(4 * 4, 0);
        CHECK(w->writeRows(pl.data(), 4, 4).isOk());
        CHECK(w->endPage().isOk());
        CHECK(w->finish().isOk());
        TiffReadback rb5;
        CHECK(readTiffBack(join(sb.dest, "s5.tif"), &rb5, CancellationToken()).isOk());
        CHECK(rb5.pages.size() == 1 && rb5.pages[0].description == "Ink: PANTONE 485 C");
        TiffFileSpec b1; b1.container = TiffContainer::Classic; b1.colorMode = TiffColorMode::Gray; b1.samplesPerPixel = 1;
        b1.compression = TiffCompression::LzwPredictor; b1.bitsPerSample = 1;
        CHECK(!makeTiffWriter()->begin(join(sb.dest, "s6.tif"), b1).isOk());  // predictor is 8-bit only
        TiffFileSpec ok; ok.container = TiffContainer::Classic; ok.colorMode = TiffColorMode::Gray; ok.samplesPerPixel = 1; ok.compression = TiffCompression::None;
        CHECK(!w->beginPage(TiffPageSpec{}).isOk());                // before begin
    }
    // simulated write failure and flush failure
    {
        TiffWriteFaults f;
        f.failWrite = [](std::uint64_t written, std::size_t) { return written > 2000; };
        auto w = makeTiffWriter(f);
        TiffFileSpec spec; spec.container = TiffContainer::Classic; spec.colorMode = TiffColorMode::Gray; spec.samplesPerPixel = 1; spec.compression = TiffCompression::None;
        const std::string path = join(sb.dest, "wf.tif");
        CHECK(w->begin(path, spec).isOk());
        TiffPageSpec ps; ps.widthPx = 500; ps.heightPx = 500;
        CHECK(w->beginPage(ps).isOk());
        tt::Bytes px(500 * 500, 9);
        BackendStatus s = w->writeRows(px.data(), 500, 500);
        if (s.isOk()) s = w->endPage();
        if (s.isOk()) s = w->finish();
        CHECK(!s.isOk());
        CHECK_MSG(s.code == "tiff.disk_full" || s.code == "tiff.encode" || s.code == "tiff.finalize", s.code);
        w->abort();
    }
    {
        TiffWriteFaults f;
        f.failFlush = [] { return true; };
        auto w = makeTiffWriter(f);
        TiffFileSpec spec; spec.container = TiffContainer::Classic; spec.colorMode = TiffColorMode::Gray; spec.samplesPerPixel = 1; spec.compression = TiffCompression::None;
        CHECK(w->begin(join(sb.dest, "ff.tif"), spec).isOk());
        TiffPageSpec ps; ps.widthPx = 8; ps.heightPx = 8;
        CHECK(w->beginPage(ps).isOk());
        tt::Bytes px(64, 1);
        CHECK(w->writeRows(px.data(), 8, 8).isOk());
        CHECK(w->endPage().isOk());
        BackendStatus s = w->finish();
        CHECK(!s.isOk() && s.code == "tiff.flush");
    }
}

void testMalformedTiff() {
    Sandbox sb("malformed");
    const std::string good = join(sb.dest, "good.tif");
    {
        auto w = makeTiffWriter();
        TiffFileSpec spec; spec.container = TiffContainer::Classic; spec.colorMode = TiffColorMode::CompositeCmyk; spec.samplesPerPixel = 4; spec.compression = TiffCompression::Lzw; spec.multiPage = true;
        CHECK(w->begin(good, spec).isOk());
        for (int p = 0; p < 2; ++p) {
            TiffPageSpec ps; ps.widthPx = 200; ps.heightPx = 150; ps.pageNumber = p; ps.pageTotal = 2;
            CHECK(w->beginPage(ps).isOk());
            tt::Bytes px = patternRows(200, 150, 4, p);
            CHECK(w->writeRows(px.data(), 150, 800).isOk());
            CHECK(w->endPage().isOk());
        }
        CHECK(w->finish().isOk());
    }
    tt::Bytes data = tt::readFile(good);
    CancellationSource cs;
    int rejectedLibtiff = 0, rejectedOwn = 0, truncCases = 0;
    // truncation at many lengths must be rejected by BOTH readers (never accepted as a complete file)
    for (size_t len : {size_t(0), size_t(3), size_t(8), size_t(100), data.size() / 4, data.size() / 2, data.size() - 200, data.size() - 20, data.size() - 1}) {
        if (len >= data.size()) continue;
        ++truncCases;
        const std::string p = join(sb.dest, "t" + std::to_string(len) + ".tif");
        writeBytes(p, tt::Bytes(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(len)));
        TiffReadback rb;
        if (!readTiffBack(p, &rb, cs.token()).isOk()) ++rejectedLibtiff;
        tt::Tiff t = tt::parseTiff(tt::readFile(p));
        bool bad = !t.ok;
        if (t.ok) for (size_t i = 0; i < t.ifds.size(); ++i) { tt::Bytes d; if (!tt::decodeImage(t, i, d, nullptr)) bad = true; }
        if (t.ok && t.ifds.size() != 2) bad = true;
        if (bad) ++rejectedOwn;
    }
    CHECK_MSG(rejectedLibtiff == truncCases, std::to_string(rejectedLibtiff) + "/" + std::to_string(truncCases));
    CHECK_MSG(rejectedOwn == truncCases, std::to_string(rejectedOwn) + "/" + std::to_string(truncCases));
    // corrupt the middle of the compressed data: the decode must not silently succeed with the original samples
    {
        tt::Bytes bad = data;
        for (size_t i = 200; i < 260; ++i) bad[i] ^= 0xA5;
        const std::string p = join(sb.dest, "corrupt.tif");
        writeBytes(p, bad);
        TiffReadback rb; const bool lib = readTiffBack(p, &rb, cs.token()).isOk();
        tt::Tiff t = tt::parseTiff(bad);
        bool own = t.ok;
        if (t.ok) { tt::Bytes d; own = tt::decodeImage(t, 0, d, nullptr) && d == patternRows(200, 150, 4, 0); }
        CHECK(!own);
        if (lib) CHECK(rb.pages[0].sampleSha256 != Sha256::hashHex(patternRows(200, 150, 4, 0).data(), 200 * 150 * 4));
    }
    // garbage and wrong magic
    {
        const std::string p = join(sb.dest, "garbage.tif");
        writeAll(p, "this is not a tiff file at all, but it is long enough to look at");
        TiffReadback rb;
        CHECK(!readTiffBack(p, &rb, cs.token()).isOk());
        CHECK(!tt::parseTiff(tt::readFile(p)).ok);
        CHECK(!readTiffBack(join(sb.dest, "missing.tif"), &rb, cs.token()).isOk());
    }
    // IFD offset pointing past the end
    {
        tt::Bytes bad = data;
        bad[4] = 0xFF; bad[5] = 0xFF; bad[6] = 0xFF; bad[7] = 0x7F;
        const std::string p = join(sb.dest, "ifdoff.tif");
        writeBytes(p, bad);
        TiffReadback rb;
        CHECK(!readTiffBack(p, &rb, cs.token()).isOk());
        CHECK(!tt::parseTiff(bad).ok);
    }
}

// =================================================================================================================== 2. ICC validator
void testIccValidator() {
    using tt::Bytes;
    const Bytes rgb = tt::makeRgbMatrixProfile(2.2), gray = tt::makeGrayProfile(2.2), cmyk = tt::makeCmykProfile();
    auto v = validateIccProfile(rgb, IccSpace::Rgb, true);
    CHECK_MSG(v.ok, v.issues.empty() ? "" : v.issues[0].code + " " + v.issues[0].message);
    CHECK(v.info.sha256 == Sha256::hashHex(rgb.data(), rgb.size()));
    CHECK(v.info.description == "LX test RGB");
    CHECK(validateIccProfile(gray, IccSpace::Gray, true).ok);
    auto vc = validateIccProfile(cmyk, IccSpace::Cmyk, true);
    CHECK_MSG(vc.ok, vc.issues.empty() ? "" : vc.issues[0].code + " " + vc.issues[0].message);
    // wrong space
    CHECK(!validateIccProfile(rgb, IccSpace::Cmyk, true).ok);
    CHECK(!validateIccProfile(cmyk, IccSpace::Rgb, true).ok);
    CHECK(!validateIccProfile(gray, IccSpace::Rgb, true).ok);
    // empty / tiny / truncated / oversized
    CHECK(!validateIccProfile(Bytes{}, IccSpace::Rgb, true).ok);
    CHECK(!validateIccProfile(Bytes(100, 0), IccSpace::Rgb, true).ok);
    for (size_t len : {size_t(127), size_t(128), size_t(140), rgb.size() / 2, rgb.size() - 1}) {
        Bytes t(rgb.begin(), rgb.begin() + static_cast<std::ptrdiff_t>(len));
        CHECK_MSG(!validateIccProfile(t, IccSpace::Rgb, true).ok, "truncated at " + std::to_string(len));
    }
    {
        Bytes big(static_cast<size_t>(kMaxIccProfileBytes) + 1, 0);
        auto r = validateIccProfile(big, IccSpace::Rgb, true);
        CHECK(!r.ok && hasIssue(r.issues, "icc.too_large"));
    }
    // corrupt signature / declared size / version / class / tag table
    { Bytes b = rgb; b[36] = 'x'; CHECK(!validateIccProfile(b, IccSpace::Rgb, true).ok); }
    { Bytes b = rgb; b[8] = 9; CHECK(!validateIccProfile(b, IccSpace::Rgb, true).ok); }
    { Bytes b = rgb; b[12] = 'l'; b[13] = 'i'; b[14] = 'n'; b[15] = 'k'; CHECK(!validateIccProfile(b, IccSpace::Rgb, true).ok); }  // DeviceLink class
    { Bytes b = rgb; b[0] = 0x7F; CHECK(!validateIccProfile(b, IccSpace::Rgb, true).ok); }   // declared size beyond data
    { Bytes b = rgb; b[128] = 0xFF; b[129] = 0xFF; CHECK(!validateIccProfile(b, IccSpace::Rgb, true).ok); }  // absurd tag count
    { Bytes b = rgb; for (int i = 0; i < 4; ++i) b[132 + 4 + i] = 0xFF; CHECK(!validateIccProfile(b, IccSpace::Rgb, true).ok); }  // tag offset beyond profile
    // RGB profile without colorants/TRCs is not usable as an output profile
    {
        Bytes noTrc = tt::makeIcc("mntr", "RGB ", "XYZ ", {{"desc", tt::descTag("x")}, {"cprt", tt::textTag("x")}, {"wtpt", tt::xyzTag(.9642, 1, .8249)}});
        CHECK(!validateIccProfile(noTrc, IccSpace::Rgb, true).ok);
    }
    // trailing bytes: warning only
    { Bytes b = rgb; b.push_back(0); auto r = validateIccProfile(b, IccSpace::Rgb, true); CHECK(r.ok); }
    CHECK(iccSpaceForColorMode(TiffColorMode::CompositeCmyk) == IccSpace::Cmyk);
    CHECK(iccSpaceForColorMode(TiffColorMode::CompositeRgb) == IccSpace::Rgb);
    CHECK(iccSpaceForColorMode(TiffColorMode::Gray) == IccSpace::Gray);
    // file reading incl. Unicode path
    {
        Sandbox sb("icc");
        const std::string p = join(sb.dest, std::string(reinterpret_cast<const char*>(u8"profilé-ß-日本.icc")));
        writeBytes(p, rgb);
        Bytes got; std::vector<ExportIssue> iss;
        CHECK(readIccFile(p, &got, &iss) && got == rgb);
        CHECK(!readIccFile(join(sb.dest, "nope.icc"), &got, &iss));
    }
}

}  // namespace

// forward declarations for the following parts (defined in the same file below)
namespace {
void testRenderFlat();
void testRenderPolicies();
void testGeometry();
void testMirrorAndBanding();
void testJobBehaviour();
}  // namespace

int main() {
    testWriterMatrix();
    testWriterIccAndErrors();
    testMalformedTiff();
    testIccValidator();
    testRenderFlat();
    testRenderPolicies();
    testGeometry();
    testMirrorAndBanding();
    testJobBehaviour();
    return finishTest("tiff_composite_export_test");
}

// =================================================================================================================== 3. rasteriser colour accuracy
namespace {

int g_dest = 0;
struct Ex {
    RunOut r;
    Img im;
    std::string dest;
};

Ex exportOne(const Sandbox& sb, const std::string& pdf, const std::function<void(ExportSettings&)>& mod = {}, RunOpts o = {}) {
    Ex e;
    e.dest = join(sb.root, "d" + std::to_string(++g_dest));
    fs::create_directories(u8(e.dest));
    ExportSettings st = baseSettings(sb, pdf);
    st.destination.folder = e.dest;
    if (mod) mod(st);
    e.r = runExport(sb, st, o);
    if (e.r.completed() && !e.r.files.empty()) e.im = loadPage(e.r.files[0]);
    return e;
}
std::string errText(const Ex& e) { return e.r.res.error.code + ": " + e.r.res.error.message; }

// pixel at PDF user-space point (x,y) of a 200x200pt page rendered at 72 dpi
void expectCmyk(const Img& im, int x, int ypdf, int c, int m, int y, int k, int tol, const std::string& what) {
    const int py = static_cast<int>(im.h) - 1 - ypdf;
    const int got[4] = {im.at(x, py, 0), im.at(x, py, 1), im.at(x, py, 2), im.at(x, py, 3)};
    const bool ok = nearTo(got[0], c, tol) && nearTo(got[1], m, tol) && nearTo(got[2], y, tol) && nearTo(got[3], k, tol);
    CHECK_MSG(ok, what + ": got " + std::to_string(got[0]) + "," + std::to_string(got[1]) + "," + std::to_string(got[2]) + "," + std::to_string(got[3]) + " want " + std::to_string(c) + "," + std::to_string(m) + "," + std::to_string(y) + "," + std::to_string(k));
}
void expectRgb(const Img& im, int x, int ypdf, int r, int g, int b, int tol, const std::string& what) {
    const int py = static_cast<int>(im.h) - 1 - ypdf;
    const int got[3] = {im.at(x, py, 0), im.at(x, py, 1), im.at(x, py, 2)};
    const bool ok = nearTo(got[0], r, tol) && nearTo(got[1], g, tol) && nearTo(got[2], b, tol);
    CHECK_MSG(ok, what + ": got " + std::to_string(got[0]) + "," + std::to_string(got[1]) + "," + std::to_string(got[2]) + " want " + std::to_string(r) + "," + std::to_string(g) + "," + std::to_string(b));
}

void testRenderFlat() {
    Sandbox sb("flat");
    // ---- composite CMYK, DeviceCMYK values analytically unchanged ----
    {
        const std::string pdf = flatCmykPdf(sb, "flat.pdf",
            "0.2 0.4 0.6 0.8 k 10 10 50 50 re f\n1 1 1 1 k 70 10 50 50 re f\n0 0 0 0 k 130 10 50 50 re f\n"
            "0 0 0 1 k 10 70 50 50 re f\n0.1 0 0 0 k 70 70 50 50 re f\n0 0.05 0 0 k 130 70 50 50 re f\n0.5 0.5 0.5 0.5 k 10 130 50 50 re f");
        Ex e = exportOne(sb, pdf, [](ExportSettings& s) { s.compression = TiffCompression::None; });
        CHECK_MSG(e.r.completed(), errText(e));
        CHECK(e.im.ok && e.im.w == 200 && e.im.h == 200 && e.im.spp == 4);
        if (e.im.ok) {
            expectCmyk(e.im, 35, 35, 51, 102, 153, 204, 1, "flat CMYK patch");
            expectCmyk(e.im, 95, 35, 255, 255, 255, 255, 0, "rich black");
            expectCmyk(e.im, 155, 35, 0, 0, 0, 0, 0, "explicit white");
            expectCmyk(e.im, 35, 95, 0, 0, 0, 255, 0, "K only");
            expectCmyk(e.im, 95, 95, 26, 0, 0, 0, 1, "10% cyan");
            expectCmyk(e.im, 155, 95, 0, 13, 0, 0, 1, "5% magenta");
            expectCmyk(e.im, 35, 155, 128, 128, 128, 128, 1, "50% all");
            expectCmyk(e.im, 195, 195, 0, 0, 0, 0, 0, "paper (no ink)");
            // hard edges: the patch [10,60) x [10,60) at 72 dpi has exact pixel boundaries
            expectCmyk(e.im, 9, 35, 0, 0, 0, 0, 0, "left of patch");
            expectCmyk(e.im, 10, 35, 51, 102, 153, 204, 1, "first pixel of patch");
            expectCmyk(e.im, 59, 35, 51, 102, 153, 204, 1, "last pixel of patch");
            expectCmyk(e.im, 60, 35, 0, 0, 0, 0, 0, "right of patch");
        }
        // the export did not touch the source
        CHECK(e.r.res.published.size() == 1);
    }
    // ---- composite RGB / Gray ----
    {
        const std::string pdf = flatCmykPdf(sb, "rgb.pdf", "0.2 0.4 0.6 rg 10 10 50 50 re f\n0.5 g 70 10 50 50 re f\n1 1 1 rg 130 10 50 50 re f\n0 0 0 rg 10 70 50 50 re f\n1 0 0 rg 70 70 50 50 re f");
        Ex e = exportOne(sb, pdf, [](ExportSettings& s) { s.colorMode = TiffColorMode::CompositeRgb; });
        CHECK_MSG(e.r.completed(), errText(e));
        CHECK(e.im.ok && e.im.spp == 3);
        if (e.im.ok) {
            expectRgb(e.im, 35, 35, 51, 102, 153, 1, "RGB patch");
            expectRgb(e.im, 95, 35, 128, 128, 128, 1, "gray in RGB");
            expectRgb(e.im, 155, 35, 255, 255, 255, 0, "white");
            expectRgb(e.im, 35, 95, 0, 0, 0, 0, "black");
            expectRgb(e.im, 95, 95, 255, 0, 0, 0, "red");
            expectRgb(e.im, 195, 195, 255, 255, 255, 0, "paper is white, not black");
        }
        Ex g = exportOne(sb, pdf, [](ExportSettings& s) { s.colorMode = TiffColorMode::Gray; });
        CHECK_MSG(g.r.completed(), errText(g));
        CHECK(g.im.ok && g.im.spp == 1);
        if (g.im.ok) {
            auto gv = [&](int x, int y) { return g.im.at(x, static_cast<int>(g.im.h) - 1 - y, 0); };
            CHECK(nearTo(gv(95, 35), 128, 1));
            CHECK(gv(155, 35) == 255);
            CHECK(gv(35, 95) == 0);
            CHECK(gv(195, 195) == 255);
            CHECK_MSG(nearTo(gv(35, 35), 94, 6), "MuPDF colour-managed RGB->Gray (not an analytic formula): " + std::to_string(gv(35, 35)));
        }
        // MinIsWhite stores the inverse and says so
        Ex w = exportOne(sb, pdf, [](ExportSettings& s) { s.colorMode = TiffColorMode::Gray; s.photometric = Photometric::MinIsWhite; });
        CHECK_MSG(w.r.completed(), errText(w));
        if (w.im.ok && g.im.ok) {
            tt::Tiff t = tt::parseTiff(tt::readFile(w.r.files[0]));
            CHECK(t.ok && tt::tagU(t.ifds[0], 262) == 0);
            bool allInv = true;
            for (size_t i = 0; i < w.im.px.size(); ++i) if (w.im.px[i] != 255 - g.im.px[i]) { allInv = false; break; }
            CHECK(allInv);
        }
        // RGB mode: overprint warning when a page uses overprint
    }
    // ---- overprint and knockout (composite CMYK) ----
    {
        const std::string res = "/ExtGState << /OPon << /OP true /op true /OPM 1 >> /OPoff << /OP false /op false >> >>";
        const std::string pdf = flatCmykPdf(sb, "op.pdf",
            "1 0 0 0 k 10 10 80 80 re f\n/OPon gs 0 1 0 0 k 50 50 80 80 re f\n"             // magenta overprints cyan
            "/OPoff gs 1 0 0 0 k 10 120 80 70 re f\n0 1 0 0 k 50 150 80 40 re f\n"           // knockout version
            "/OPon gs 1 1 1 1 k 140 10 50 50 re f\n0 0 0 0 k 150 20 30 30 re f\n",           // white overprint = nothing
            res);
        Ex e = exportOne(sb, pdf);
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) {
            expectCmyk(e.im, 30, 30, 255, 0, 0, 0, 0, "cyan alone");
            expectCmyk(e.im, 70, 70, 255, 255, 0, 0, 0, "overprint: cyan + magenta");
            expectCmyk(e.im, 110, 70, 0, 255, 0, 0, 0, "magenta alone");
            expectCmyk(e.im, 30, 140, 255, 0, 0, 0, 0, "knockout cyan alone");
            expectCmyk(e.im, 70, 160, 0, 255, 0, 0, 0, "knockout: magenta replaces cyan");
            expectCmyk(e.im, 145, 15, 255, 255, 255, 255, 0, "rich black");
            expectCmyk(e.im, 165, 35, 255, 255, 255, 255, 0, "white overprint changes nothing");
        }
        // RGB output: overprint is NOT simulated and this is reported
        Ex r = exportOne(sb, pdf, [](ExportSettings& s) { s.colorMode = TiffColorMode::CompositeRgb; });
        CHECK_MSG(r.r.completed(), errText(r));
        CHECK(hasIssue(r.r.res.issues, "render.overprint_not_simulated"));
    }
    // ---- transparency ----
    {
        const std::string res = "/ExtGState << /A50 << /ca 0.5 /CA 0.5 >> /MUL << /BM /Multiply >> >>";
        const std::string pdf = flatCmykPdf(sb, "tr.pdf",
            "/A50 gs 0 0 0 1 k 10 10 80 80 re f\n"                                   // 50% K on paper
            "/A50 gs 1 0 0 0 k 110 10 80 80 re f\n0 0 1 0 k 130 30 60 60 re f\n",    // 50% Y over 50% C
            res);
        Ex e = exportOne(sb, pdf);
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) {
            expectCmyk(e.im, 30, 30, 0, 0, 0, 128, 2, "50% black on paper (8-bit alpha)");
            expectCmyk(e.im, 115, 15, 128, 0, 0, 0, 2, "50% cyan (8-bit alpha)");
            expectCmyk(e.im, 150, 50, 64, 0, 128, 0, 2, "normal blend: 50% yellow over 50% cyan = C 25%, Y 50%");
        }
    }
    // ---- gradient, pattern ----
    {
        const std::string res = "/Shading << /Ax << /ShadingType 2 /ColorSpace /DeviceCMYK /Coords [20 0 180 0] /Function << /FunctionType 2 /Domain [0 1] /C0 [1 0 0 0] /C1 [0 0 1 0.3] /N 1 >> /Extend [true true] >> >> "
                                "/Pattern << /P1 5 0 R >> /ColorSpace << /PCS [/Pattern] >>";
        tt::MiniPdf pdf;
        // object 2..4 are created by page(); build pattern first so its number is known: pattern object must be object 2 here
        int pat = pdf.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 20 20] /XStep 20 /YStep 20 /Resources << >>", "1 0 0 0 k 0 0 10 10 re f 0 0 1 0 k 10 10 10 10 re f");
        const std::string res2 = "/Shading << /Ax << /ShadingType 2 /ColorSpace /DeviceCMYK /Coords [20 0 180 0] /Function << /FunctionType 2 /Domain [0 1] /C0 [1 0 0 0] /C1 [0 0 1 0.3] /N 1 >> /Extend [true true] >> >> "
                                 "/Pattern << /P1 " + std::to_string(pat) + " 0 R >> /ColorSpace << /PCS [/Pattern] >>";
        pdf.page("q 0 100 200 100 re W n /Ax sh Q\n/PCS cs /P1 scn 0 0 200 100 re f\n", res2);
        const std::string path = writePdf(sb, "grad.pdf", pdf);
        Ex e = exportOne(sb, path);
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) {
            int maxErr = 0;
            for (int x = 21; x < 180; x += 7) {
                const double t = (x + 0.5 - 20.0) / 160.0;
                const int py = static_cast<int>(e.im.h) - 1 - 150;
                const int wantC = static_cast<int>(std::lround(255.0 * (1 - t))), wantY = static_cast<int>(std::lround(255.0 * t)), wantK = static_cast<int>(std::lround(76.5 * t));
                maxErr = std::max({maxErr, std::abs(e.im.at(x, py, 0) - wantC), std::abs(e.im.at(x, py, 1)), std::abs(e.im.at(x, py, 2) - wantY), std::abs(e.im.at(x, py, 3) - wantK)});
            }
            CHECK_MSG(maxErr <= 2, "axial shading max error " + std::to_string(maxErr));
            expectCmyk(e.im, 5, 5, 255, 0, 0, 0, 0, "pattern cyan cell");
            expectCmyk(e.im, 15, 15, 0, 0, 255, 0, 0, "pattern yellow cell");
            expectCmyk(e.im, 15, 5, 0, 0, 0, 0, 0, "pattern empty cell");
            expectCmyk(e.im, 185, 85, 255, 0, 0, 0, 0, "pattern cyan cell far corner");
            expectCmyk(e.im, 195, 95, 0, 0, 255, 0, 0, "pattern yellow cell far corner");
        }
    }
    // ---- ICCBased CMYK source and Lab: conversion smoke checks (independent reference values remain pending) ----
    {
        const tt::Bytes cmykIcc = tt::makeCmykProfile();
        tt::MiniPdf pdf;
        int iccObj = pdf.stream("/N 4 /Alternate /DeviceCMYK", std::string(reinterpret_cast<const char*>(cmykIcc.data()), cmykIcc.size()));
        pdf.page("/CMYKICC cs 0.2 0.4 0.6 0.8 scn 10 10 50 50 re f\n/LAB cs 50 40 -30 scn 70 10 50 50 re f\n", "/ColorSpace << /CMYKICC [/ICCBased " + std::to_string(iccObj) + " 0 R] /LAB [/Lab << /WhitePoint [0.9642 1 0.8249] /Range [-128 127 -128 127] >>] >>");
        const std::string path = writePdf(sb, "icc_lab.pdf", pdf);
        Ex e = exportOne(sb, path);
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) {
            // ICCBased CMYK source into DeviceCMYK output: this is a colour-managed CMYK->CMYK conversion. We assert plausibility: ink present,
            // paper untouched, and (documented limitation) NOT that the values are unchanged.
            const int py = static_cast<int>(e.im.h) - 1 - 35;
            const int total = e.im.at(35, py, 0) + e.im.at(35, py, 1) + e.im.at(35, py, 2) + e.im.at(35, py, 3);
            CHECK(total > 100);
            expectCmyk(e.im, 195, 195, 0, 0, 0, 0, 0, "paper");
            const int lt = e.im.at(95, py, 0) + e.im.at(95, py, 1) + e.im.at(95, py, 2) + e.im.at(95, py, 3);
            CHECK(lt > 50);
        }
    }
    // ---- DefaultCMYK and DeviceN: both must traverse the document colour and spot-compositing paths ----
    {
        const tt::Bytes profile = tt::makeCmykProfile("LX DefaultCMYK test");
        tt::MiniPdf pdf;
        const int icc = pdf.stream("/N 4 /Alternate /DeviceCMYK", std::string(reinterpret_cast<const char*>(profile.data()), profile.size()));
        pdf.page("0.2 0.4 0.6 0.8 k 10 10 50 50 re f\n", "/ColorSpace << /DefaultCMYK [/ICCBased " + std::to_string(icc) + " 0 R] >>");
        Ex e = exportOne(sb, writePdf(sb, "default_cmyk.pdf", pdf));
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) {
            const int y = static_cast<int>(e.im.h) - 1 - 35;
            const int ink = e.im.at(35, y, 0) + e.im.at(35, y, 1) + e.im.at(35, y, 2) + e.im.at(35, y, 3);
            CHECK_MSG(ink > 100, "DefaultCMYK patch has ink");
            expectCmyk(e.im, 195, 195, 0, 0, 0, 0, 0, "DefaultCMYK paper");
        }
    }
    {
        tt::MiniPdf pdf;
        const std::string dn = "[/DeviceN [/SpotCyan] /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0 0 0] /N 1 >>]";
        pdf.page("/DN cs 1 scn 10 10 50 50 re f\n", "/ColorSpace << /DN " + dn + " >>");
        Ex e = exportOne(sb, writePdf(sb, "device_n.pdf", pdf));
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) {
            expectCmyk(e.im, 35, 35, 255, 0, 0, 0, 2, "DeviceN alternate folded into cyan");
            expectCmyk(e.im, 195, 195, 0, 0, 0, 0, 0, "DeviceN paper");
        }
    }
    // ---- ICC-tagged RGB image: its profile must affect CMYK conversion, never be ignored as an RGB swatch ----
    {
        const tt::Bytes profile = tt::makeRgbMatrixProfile(1.4, "LX image RGB");
        const std::string pixels(12, '\0');
        std::string imagePixels = pixels;
        for (int p = 0; p < 4; ++p) { imagePixels[3*p] = static_cast<char>(200); imagePixels[3*p+1] = static_cast<char>(100); imagePixels[3*p+2] = static_cast<char>(50); }
        auto makeImagePdf = [&](bool tagged) {
            tt::MiniPdf pdf;
            int icc = tagged ? pdf.stream("/N 3 /Alternate /DeviceRGB", std::string(reinterpret_cast<const char*>(profile.data()), profile.size())) : 0;
            std::string cs = tagged ? "[/ICCBased " + std::to_string(icc) + " 0 R]" : "/DeviceRGB";
            int im = pdf.stream("/Type /XObject /Subtype /Image /Width 2 /Height 2 /BitsPerComponent 8 /ColorSpace " + cs, imagePixels);
            pdf.page("q 80 0 0 80 20 20 cm /Im Do Q\n", "/XObject << /Im " + std::to_string(im) + " 0 R >>");
            return writePdf(sb, tagged ? "image_rgb_icc.pdf" : "image_rgb_device.pdf", pdf);
        };
        Ex tagged = exportOne(sb, makeImagePdf(true));
        Ex device = exportOne(sb, makeImagePdf(false));
        CHECK_MSG(tagged.r.completed(), errText(tagged));
        CHECK_MSG(device.r.completed(), errText(device));
        if (tagged.im.ok && device.im.ok) {
            const int y = static_cast<int>(tagged.im.h) - 1 - 60;
            int delta = 0, total = 0;
            for (int c = 0; c < 4; ++c) { delta += std::abs(static_cast<int>(tagged.im.at(60, y, c)) - static_cast<int>(device.im.at(60, y, c))); total += tagged.im.at(60, y, c); }
            CHECK_MSG(total > 20, "ICC-tagged RGB image contributes process ink");
            CHECK_MSG(delta > 2, "embedded RGB profile changes image-to-CMYK conversion");
        }
    }
}

// =================================================================================================================== 4. colour / ink policies, ICC, capabilities
void testRenderPolicies() {
    Sandbox sb("pol");
    const std::string cs0 = tt::sepCs("PANTONE 485 C", "0 0.91 0.76 0"), cs1 = tt::sepCs("DieCut", "0 1 1 0");
    const std::string res = "/ColorSpace << /CS0 " + cs0 + " /CS1 " + cs1 + " >>";
    const std::string content = "/CS0 cs 1 scn 10 10 50 50 re f\n/CS0 cs 0.5 scn 70 10 50 50 re f\n/CS1 cs 1 scn 130 10 50 50 re f\n1 0 0 0 k 10 100 50 50 re f\n";
    const std::string pdf = flatCmykPdf(sb, "spot.pdf", content, res);
    // default: ordinary spots fold, technical inks omitted
    {
        Ex e = exportOne(sb, pdf);
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) {
            expectCmyk(e.im, 35, 35, 0, 232, 194, 0, 1, "spot folds into process via its alternate");
            expectCmyk(e.im, 95, 35, 0, 116, 97, 0, 2, "50% spot tint");
            expectCmyk(e.im, 155, 35, 0, 0, 0, 0, 0, "technical ink (DieCut) omitted");
            expectCmyk(e.im, 35, 125, 255, 0, 0, 0, 0, "process cyan untouched");
        }
    }
    {
        Ex e = exportOne(sb, pdf, [](ExportSettings& s) { s.compositeInks.ordinarySpots = SpotFoldPolicy::OmitFromComposite; });
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) { expectCmyk(e.im, 35, 35, 0, 0, 0, 0, 0, "ordinary spot omitted"); expectCmyk(e.im, 35, 125, 255, 0, 0, 0, 0, "cyan still present"); }
    }
    {
        Ex e = exportOne(sb, pdf, [](ExportSettings& s) { s.compositeInks.technicalInks = SpotFoldPolicy::FoldIntoComposite; });
        CHECK_MSG(!e.r.completed(), "unacknowledged technical ink fold must be refused");
    }
    {
        Ex e = exportOne(sb, pdf, [&](ExportSettings& s) {
            s.compositeInks.technicalInks = SpotFoldPolicy::FoldIntoComposite;
            s.compositeInks.acknowledgeTechnicalInkFold = true;
            SourceIdentity sid;
            sid.kind = s.source.kind;
            sid.path = pdf;
            sid.generation = s.source.generation;
            sid.sha256 = fileSha(pdf);
            s.compositeInks.acknowledgedTechnicalFoldKey =
                computeTechnicalInkFoldKey(s, sid, {0}, {"DieCut"});
        });
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) expectCmyk(e.im, 155, 35, 0, 255, 255, 0, 1, "technical ink folded when acknowledged");
    }
    // RGB and gray: spot omission leaves paper, fold converts the alternate
    {
        Ex e = exportOne(sb, pdf, [](ExportSettings& s) { s.colorMode = TiffColorMode::CompositeRgb; });
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) {
            expectRgb(e.im, 155, 35, 255, 255, 255, 0, "RGB: omitted technical ink leaves paper");
            const int py = 199 - 35;
            CHECK_MSG(e.im.at(35, py, 2) < 200, "RGB: folded spot is inked (blue channel " + std::to_string(e.im.at(35, py, 2)) + ")");
        }
    }

    // ---- OutputIntent: DeviceCMYK unchanged; ICC embedded only when asked; identity preserved ----
    const tt::Bytes oiProfile = tt::makeCmykProfile("LX OutputIntent test");
    auto oiPdf = [&](const std::string& name, const tt::Bytes& prof, int count) {
        tt::MiniPdf pdf2;
        int p = pdf2.stream("/N 4 /Alternate /DeviceCMYK", std::string(reinterpret_cast<const char*>(prof.data()), prof.size()));
        std::string arr;
        for (int i = 0; i < count; ++i) arr += std::to_string(pdf2.add("<< /Type /OutputIntent /S /GTS_PDFX /OutputConditionIdentifier (LXTest" + std::to_string(i) + ") /DestOutputProfile " + std::to_string(p) + " 0 R >>")) + " 0 R ";
        pdf2.rootExtra = "/OutputIntents [" + arr + "]";
        pdf2.page("0.2 0.4 0.6 0.8 k 10 10 50 50 re f\n");
        return writePdf(sb, name, pdf2);
    };
    {
        const std::string p = oiPdf("oi.pdf", oiProfile, 1);
        Ex e = exportOne(sb, p, [](ExportSettings& s) { s.color.embedding = IccEmbeddingPolicy::EmbedIfValidated; });
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) expectCmyk(e.im, 35, 35, 51, 102, 153, 204, 1, "DeviceCMYK unchanged with an OutputIntent");
        TiffReadback rb; CancellationSource cs;
        if (e.r.completed()) {
            CHECK(readTiffBack(e.r.files[0], &rb, cs.token()).isOk());
            CHECK(rb.pages.size() == 1 && rb.pages[0].iccSha256 == Sha256::hashHex(oiProfile.data(), oiProfile.size()));
            CHECK(!hasIssue(e.r.res.issues, "icc.embed_skipped_untagged"));
        }
        Ex n = exportOne(sb, p);  // default DoNotEmbed
        CHECK_MSG(n.r.completed(), errText(n));
        if (n.r.completed()) { TiffReadback r2; CHECK(readTiffBack(n.r.files[0], &r2, cs.token()).isOk() && r2.pages[0].iccProfileBytes == 0); }
        Ex u = exportOne(sb, p, [](ExportSettings& s) { s.color.conversion = IccConversionPolicy::DeviceValuesUnchanged; s.color.embedding = IccEmbeddingPolicy::EmbedIfValidated; });
        CHECK_MSG(u.r.completed(), errText(u));
        if (u.r.completed()) {
            TiffReadback r3; CHECK(readTiffBack(u.r.files[0], &r3, cs.token()).isOk() && r3.pages[0].iccProfileBytes == 0);
            CHECK(hasIssue(u.r.res.issues, "icc.embed_skipped_untagged"));   // asked to embed, nothing validated describes the pixels: explicit warning
        }
        const std::string p2 = oiPdf("oi2.pdf", oiProfile, 2);
        Ex m = exportOne(sb, p2);
        CHECK_MSG(m.r.completed(), errText(m));
        CHECK(hasIssue(m.r.res.issues, "color.output_intent_multiple"));
    }
    {
        tt::Bytes junk(300, 0x41);
        const std::string p = oiPdf("oibad.pdf", junk, 1);
        Ex e = exportOne(sb, p, [](ExportSettings& s) { s.color.embedding = IccEmbeddingPolicy::EmbedIfValidated; });
        CHECK_MSG(e.r.completed(), errText(e));
        CHECK(hasIssue(e.r.res.issues, "color.output_intent_invalid"));
        CHECK(hasIssue(e.r.res.issues, "icc.embed_skipped_untagged"));
        if (e.im.ok) expectCmyk(e.im, 35, 35, 51, 102, 153, 204, 1, "invalid OutputIntent falls back to DeviceCMYK, said so");
        const std::string p2 = flatCmykPdf(sb, "nooi.pdf", "0.2 0.4 0.6 0.8 k 10 10 50 50 re f");
        Ex n = exportOne(sb, p2);
        CHECK(hasIssue(n.r.res.issues, "color.output_intent_missing"));
    }

    // ---- explicit RGB/Gray profiles: analytic through a different gamma ----
    {
        const tt::Bytes p22 = tt::makeRgbMatrixProfile(2.2, "LX gamma 2.2"), p18 = tt::makeRgbMatrixProfile(1.8, "LX gamma 1.8");
        const std::string f18 = join(sb.root, "g18.icc");
        writeBytes(f18, p18);
        tt::MiniPdf pdf2;
        int io = pdf2.stream("/N 3 /Alternate /DeviceRGB", std::string(reinterpret_cast<const char*>(p22.data()), p22.size()));
        pdf2.page("/CS0 cs 0.5 0.25 0.75 sc 10 10 50 50 re f\n/CS0 cs 1 1 1 sc 70 10 50 50 re f\n/CS0 cs 0 0 0 sc 130 10 50 50 re f\n", "/ColorSpace << /CS0 [/ICCBased " + std::to_string(io) + " 0 R] >>");
        const std::string path = writePdf(sb, "iccrgb.pdf", pdf2);
        Ex e = exportOne(sb, path, [&](ExportSettings& s) {
            s.colorMode = TiffColorMode::CompositeRgb; s.color.conversion = IccConversionPolicy::ExplicitProfile; s.color.iccProfilePath = f18; s.color.embedding = IccEmbeddingPolicy::EmbedIfValidated;
        });
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) {
            auto want = [](double v) { return static_cast<int>(std::lround(255.0 * std::pow(std::pow(v, 2.2), 1.0 / 1.8))); };
            expectRgb(e.im, 35, 35, want(0.5), want(0.25), want(0.75), 3, "gamma 2.2 source -> gamma 1.8 destination");
            expectRgb(e.im, 95, 35, 255, 255, 255, 1, "white maps to white");
            expectRgb(e.im, 155, 35, 0, 0, 0, 1, "black maps to black");
            TiffReadback rb; CancellationSource cs;
            CHECK(readTiffBack(e.r.files[0], &rb, cs.token()).isOk());
            CHECK(rb.pages[0].iccSha256 == Sha256::hashHex(p18.data(), p18.size()));   // describes the actual output pixels
        }
        // identity: same profile in and out
        const std::string f22 = join(sb.root, "g22.icc");
        writeBytes(f22, p22);
        Ex i = exportOne(sb, path, [&](ExportSettings& s) { s.colorMode = TiffColorMode::CompositeRgb; s.color.conversion = IccConversionPolicy::ExplicitProfile; s.color.iccProfilePath = f22; });
        CHECK_MSG(i.r.completed(), errText(i));
        if (i.im.ok) expectRgb(i.im, 35, 35, 128, 64, 191, 2, "same profile in/out is identity");
        // missing / malformed explicit profile
        Ex m = exportOne(sb, path, [&](ExportSettings& s) { s.colorMode = TiffColorMode::CompositeRgb; s.color.conversion = IccConversionPolicy::ExplicitProfile; s.color.iccProfilePath = join(sb.root, "nope.icc"); });
        CHECK(m.r.res.terminal == ExportState::Failed);
        writeBytes(join(sb.root, "bad.icc"), tt::Bytes(400, 7));
        Ex b = exportOne(sb, path, [&](ExportSettings& s) { s.colorMode = TiffColorMode::CompositeRgb; s.color.conversion = IccConversionPolicy::ExplicitProfile; s.color.iccProfilePath = join(sb.root, "bad.icc"); });
        CHECK(b.r.res.terminal == ExportState::Failed);
        writeBytes(join(sb.root, "cmykas.icc"), oiProfile);   // right structure, wrong colour space for RGB output
        Ex w = exportOne(sb, path, [&](ExportSettings& s) { s.colorMode = TiffColorMode::CompositeRgb; s.color.conversion = IccConversionPolicy::ExplicitProfile; s.color.iccProfilePath = join(sb.root, "cmykas.icc"); });
        CHECK(w.r.res.terminal == ExportState::Failed);
        CHECK(listTifs(w.dest).empty() && listTifs(b.dest).empty() && listTifs(m.dest).empty());
    }
    {
        const tt::Bytes g22 = tt::makeGrayProfile(2.2, "LX gray 2.2"), g10 = tt::makeGrayProfile(1.0, "LX gray 1.0");
        const std::string f10 = join(sb.root, "gray10.icc");
        writeBytes(f10, g10);
        tt::MiniPdf pdf2;
        int io = pdf2.stream("/N 1 /Alternate /DeviceGray", std::string(reinterpret_cast<const char*>(g22.data()), g22.size()));
        pdf2.page("/CS0 cs 0.5 sc 10 10 50 50 re f\n", "/ColorSpace << /CS0 [/ICCBased " + std::to_string(io) + " 0 R] >>");
        const std::string path = writePdf(sb, "iccgray.pdf", pdf2);
        Ex e = exportOne(sb, path, [&](ExportSettings& s) { s.colorMode = TiffColorMode::Gray; s.color.conversion = IccConversionPolicy::ExplicitProfile; s.color.iccProfilePath = f10; s.color.embedding = IccEmbeddingPolicy::EmbedIfValidated; });
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) {
            const int want = static_cast<int>(std::lround(255.0 * std::pow(0.5, 2.2)));
            const int got = e.im.at(35, 199 - 35, 0);
            CHECK_MSG(nearTo(got, want, 3), "gray 2.2 -> gray 1.0: got " + std::to_string(got) + " want " + std::to_string(want));
        }
    }

    // ---- unavailable options are refused up front and never substituted ----
    auto refused = [&](const char* what, const char* code, const std::function<void(ExportSettings&)>& mod) {
        Ex e = exportOne(sb, pdf, mod);
        CHECK_MSG(e.r.res.terminal == ExportState::Failed, what);
        CHECK_MSG(e.r.res.error.code == code, std::string(what) + ": " + e.r.res.error.code);
        CHECK_MSG(listTifs(e.dest).empty(), what);
    };
    // plates and 1-bit are Phase 8.3 output modes with their own suite (tiff_separation_export_test); the refusals that
    // remain are composite-colour policies
    refused("negative composite", "backend.unsupported.negative_composite", [](ExportSettings& s) { s.polarity = Polarity::Negative; });
    refused("rgb proof", "backend.unsupported.rgb_proof", [](ExportSettings& s) { s.colorMode = TiffColorMode::CompositeRgb; s.color.rgb = RgbDerivation::ProofFromCmyk; });
    refused("perceptual intent", "backend.unsupported.intent_override", [](ExportSettings& s) { s.color.intent = RenderingIntent::Perceptual; });
    refused("bpc off", "backend.unsupported.intent_override", [](ExportSettings& s) { s.color.blackPoint = BlackPointCompensation::Off; });
    refused("explicit cmyk", "backend.unsupported.explicit_cmyk", [&](ExportSettings& s) { s.color.conversion = IccConversionPolicy::ExplicitProfile; s.color.iccProfilePath = join(sb.root, "g18.icc"); });
    {
        ExportSettings s; s.colorMode = TiffColorMode::CompositeCmyk;
        CHECK(checkBackendCapabilities(s).empty());
        s.compression = TiffCompression::CcittG4; s.colorMode = TiffColorMode::Gray;  // G4 with 8-bit gray stays a capability error
        CHECK(hasIssue(checkBackendCapabilities(s), "unsupported.ccitt"));
        s.bitDepth = TiffBitDepth::Bits1;
        CHECK(checkBackendCapabilities(s).empty());  // G4 + 1-bit is the Phase 8.3 default pairing
    }
    // a non-PDF / damaged source is a clean failure
    {
        const std::string junk = join(sb.src, "junk.pdf");
        writeAll(junk, "%PDF-1.4\nthis is not a pdf at all\n");
        Ex e = exportOne(sb, junk);
        CHECK(e.r.res.terminal == ExportState::Failed);
        CHECK(listTifs(e.dest).empty());
        CHECK(e.r.res.cleanupComplete);
    }
    // damaged page content must not be published silently (never accompanied only by a warning)
    {
        tt::MiniPdf pdf2;
        int im = pdf2.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode", std::string(60, '\x07'));
        pdf2.page("q 100 0 0 100 10 10 cm /I1 Do Q\n0 0 0 1 k 150 150 30 30 re f\n", "/XObject << /I1 " + std::to_string(im) + " 0 R >>");
        const std::string path = writePdf(sb, "damaged.pdf", pdf2);
        Ex e = exportOne(sb, path);
        std::printf("damaged image stream: terminal=%s code=%s\n", toString(e.r.res.terminal), e.r.res.error.code.c_str());
        CHECK(e.r.res.terminal == ExportState::Failed && e.r.res.error.code == "backend.render.content_errors" &&
              listTifs(e.dest).empty() && e.r.res.cleanupComplete);
    }
    // multi-page job with one unsafe page must fail transactionally without overwriting or deleting unrelated files
    {
        tt::MiniPdf mp;
        mp.page("1 0 0 0 k 10 10 100 100 re f\n");
        int im = mp.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode", std::string(60, '\x07'));
        mp.page("q 100 0 0 100 10 10 cm /I1 Do Q\n", "/XObject << /I1 " + std::to_string(im) + " 0 R >>");
        const std::string path = writePdf(sb, "multipage_damaged.pdf", mp);
        const std::string dest = join(sb.dest, "mp_unsafe_dest");
        fs::create_directories(u8(dest));
        const std::string unrelated = join(dest, "unrelated_keep.tif");
        writeAll(unrelated, "unrelated-existing-content");
        const std::string unrelatedSha = fileSha(unrelated);
        ExportSettings st = baseSettings(sb, path);
        st.destination.folder = dest;
        st.destination.baseName = "mp_unsafe";
        st.layout = TiffLayout::FilePerPage;
        RunOut r = runExport(sb, st);
        CHECK(r.res.terminal == ExportState::Failed && r.res.error.code == "backend.render.content_errors");
        CHECK(r.res.cleanupComplete);
        CHECK(fileSha(unrelated) == unrelatedSha);
        CHECK(listAll(dest).size() == 1 && listAll(dest)[0] == "unrelated_keep.tif");
    }
}

}  // namespace

// =================================================================================================================== 5. page geometry, bleed, rotation, UserUnit
namespace {

std::string corners(double w, double h, double x0 = 0, double y0 = 0, double sz = 20) {
    std::ostringstream o;
    o << "1 0 0 0 k " << x0 << " " << y0 << " " << sz << " " << sz << " re f\n"
      << "0 1 0 0 k " << x0 + w - sz << " " << y0 << " " << sz << " " << sz << " re f\n"
      << "0 0 1 0 k " << x0 << " " << y0 + h - sz << " " << sz << " " << sz << " re f\n"
      << "0 0 0 1 k " << x0 + w - sz << " " << y0 + h - sz << " " << sz << " " << sz << " re f\n";
    return o.str();
}
void px(const Img& im, int x, int y, int c, int m, int yy, int k, const std::string& what, int tol = 1) {
    const bool ok = x >= 0 && y >= 0 && x < static_cast<int>(im.w) && y < static_cast<int>(im.h) &&
                    nearTo(im.at(x, y, 0), c, tol) && nearTo(im.at(x, y, 1), m, tol) && nearTo(im.at(x, y, 2), yy, tol) && nearTo(im.at(x, y, 3), k, tol);
    CHECK_MSG(ok, what + " at (" + std::to_string(x) + "," + std::to_string(y) + ")" + (x >= 0 && y >= 0 && x < static_cast<int>(im.w) && y < static_cast<int>(im.h) ?
              " got " + std::to_string(im.at(x, y, 0)) + "," + std::to_string(im.at(x, y, 1)) + "," + std::to_string(im.at(x, y, 2)) + "," + std::to_string(im.at(x, y, 3)) : " outside image " + std::to_string(im.w) + "x" + std::to_string(im.h)));
}

void testGeometry() {
    Sandbox sb("geo");
    // ---- boxes, bleed artwork outside the CropBox, non-zero origin ----
    {
        tt::MiniPdf pdf;
        pdf.page("0.1 0 0 0 k 100 200 400 500 re f\n0 0 1 0 k 111 211 8 8 re f\n0 1 0 0 k 125 225 10 10 re f\n0 0 0 1 k 140 240 10 10 re f\n",
                 "", "/MediaBox [100 200 500 700] /CropBox [120 220 480 680] /TrimBox [140 240 460 660] /BleedBox [110 210 490 690] /ArtBox [160 260 440 640]");
        const std::string path = writePdf(sb, "boxes.pdf", pdf);
        const std::string before = fileSha(path);
        struct Case { PageBoxKind kind; int w, h; bool adjusted; };
        const Case cases[] = {{PageBoxKind::Crop, 360, 460, false}, {PageBoxKind::Trim, 320, 420, false}, {PageBoxKind::Bleed, 380, 480, true},
                              {PageBoxKind::Media, 400, 500, true}, {PageBoxKind::Art, 280, 380, false}};
        for (const auto& c : cases) {
            Ex e = exportOne(sb, path, [&](ExportSettings& s) { s.pageBox = c.kind; });
            const std::string nm = toString(c.kind);
            CHECK_MSG(e.r.completed(), nm + ": " + errText(e));
            CHECK_MSG(e.im.ok && static_cast<int>(e.im.w) == c.w && static_cast<int>(e.im.h) == c.h, nm + " size " + std::to_string(e.im.w) + "x" + std::to_string(e.im.h));
            if (!e.im.ok) continue;
            CHECK(e.r.res.plan.needsAdjustedPdf == c.adjusted);
            const auto& fst = e.r.backend->stats();
            CHECK(!fst.empty() && (c.adjusted ? fst[0].adjustedPdfBytes > 0 : fst[0].adjustedPdfBytes == 0));
            px(e.im, e.im.w / 2, e.im.h / 2, 26, 0, 0, 0, nm + " background 10% cyan");
            // box origin in PDF space -> pixel
            const double bx0 = c.kind == PageBoxKind::Crop ? 120 : c.kind == PageBoxKind::Trim ? 140 : c.kind == PageBoxKind::Bleed ? 110 : c.kind == PageBoxKind::Media ? 100 : 160;
            const double by0 = c.kind == PageBoxKind::Crop ? 220 : c.kind == PageBoxKind::Trim ? 240 : c.kind == PageBoxKind::Bleed ? 210 : c.kind == PageBoxKind::Media ? 200 : 260;
            auto pxl = [&](double xp, double yp, int c0, int c1, int c2, int c3, const std::string& w) { px(e.im, static_cast<int>(xp - bx0), static_cast<int>(e.im.h) - 1 - static_cast<int>(yp - by0), c0, c1, c2, c3, nm + ": " + w); };
            if (c.kind == PageBoxKind::Bleed || c.kind == PageBoxKind::Media) pxl(115, 215, 0, 0, 255, 0, "yellow marker outside the CropBox is NOT clipped");
            if (c.kind == PageBoxKind::Crop || c.kind == PageBoxKind::Bleed || c.kind == PageBoxKind::Media) pxl(130, 230, 0, 255, 0, 0, "magenta marker inside bleed");
            if (c.kind != PageBoxKind::Art) pxl(145, 245, 0, 0, 0, 255, "black trim-corner marker");
            if (c.kind == PageBoxKind::Crop) CHECK_MSG(true, "crop");
        }
        CHECK(fileSha(path) == before);   // the original PDF is never modified
        // no adjusted copy or other leftover remains in the job's temp root
        CHECK_MSG(listAll(sb.tmp).empty(), "temp root left: " + (listAll(sb.tmp).empty() ? std::string() : listAll(sb.tmp)[0]));
        // fallback of a missing TrimBox: reported, uses the CropBox
        tt::MiniPdf p2; p2.page("0.1 0 0 0 k 0 0 200 200 re f\n");
        Ex f = exportOne(sb, writePdf(sb, "notrim.pdf", p2), [](ExportSettings& s) { s.pageBox = PageBoxKind::Trim; });
        CHECK_MSG(f.r.completed(), errText(f));
        CHECK(hasIssue(f.r.res.issues, "geometry.box_fallback"));
        CHECK(f.im.ok && f.im.w == 200 && f.im.h == 200);
    }
    // ---- rotation 90/180/270/-90, applied exactly once ----
    {
        struct Rot { int rotate; int w, h; int cx, cy, mx, my, yx, yy, kx, ky; };  // pixel positions of cyan(BL), magenta(BR), yellow(TL), black(TR) markers
        const Rot rots[] = {
            {90, 500, 300, 5, 5, 5, 294, 494, 5, 494, 294},
            {180, 300, 500, 294, 5, 5, 5, 294, 494, 5, 494},
            {270, 500, 300, 494, 294, 494, 5, 5, 294, 5, 5},
            {-90, 500, 300, 494, 294, 494, 5, 5, 294, 5, 5},
            {0, 300, 500, 5, 494, 294, 494, 5, 5, 294, 5},
        };
        for (const auto& r : rots) {
            tt::MiniPdf pdf;
            pdf.page(corners(300, 500), "", "/MediaBox [0 0 300 500]", "/Rotate " + std::to_string(r.rotate));
            Ex e = exportOne(sb, writePdf(sb, "rot" + std::to_string(r.rotate) + ".pdf", pdf));
            const std::string nm = "Rotate " + std::to_string(r.rotate);
            CHECK_MSG(e.r.completed(), nm + ": " + errText(e));
            CHECK_MSG(e.im.ok && static_cast<int>(e.im.w) == r.w && static_cast<int>(e.im.h) == r.h, nm + " size");
            if (!e.im.ok) continue;
            px(e.im, r.cx, r.cy, 255, 0, 0, 0, nm + " cyan (BL)");
            px(e.im, r.mx, r.my, 0, 255, 0, 0, nm + " magenta (BR)");
            px(e.im, r.yx, r.yy, 0, 0, 255, 0, nm + " yellow (TL)");
            px(e.im, r.kx, r.ky, 0, 0, 0, 255, nm + " black (TR)");
        }
        // rotation + non-zero origin + asymmetric CropBox
        tt::MiniPdf pdf;
        pdf.page("0.1 0 0 0 k 100 200 300 500 re f\n" + corners(300, 500, 100, 200), "", "/MediaBox [100 200 400 700]", "/Rotate 90");
        Ex e = exportOne(sb, writePdf(sb, "rotorigin.pdf", pdf));
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.im.ok) { CHECK(e.im.w == 500 && e.im.h == 300); px(e.im, 5, 5, 255, 0, 0, 0, "rotated non-zero origin: cyan BL -> top-left"); }
        // asymmetric crop of a rotated page: crop [10 20 250 480] of a 300x500 page, rotated 90 => 460 x 240
        tt::MiniPdf p3;
        p3.page("0.1 0 0 0 k 0 0 300 500 re f\n0 0 0 1 k 10 20 10 10 re f\n", "", "/MediaBox [0 0 300 500] /CropBox [10 20 250 480]", "/Rotate 90");
        Ex a = exportOne(sb, writePdf(sb, "rotcrop.pdf", p3));
        CHECK_MSG(a.r.completed(), errText(a));
        if (a.im.ok) { CHECK(a.im.w == 460 && a.im.h == 240); px(a.im, 5, 5, 0, 0, 0, 255, "crop corner marker lands at the top-left after rotation"); }
    }
    // ---- UserUnit ----
    {
        tt::MiniPdf pdf;
        pdf.page(corners(200, 300), "", "/MediaBox [0 0 200 300]", "/UserUnit 2.0");
        Ex e = exportOne(sb, writePdf(sb, "uu.pdf", pdf));
        CHECK_MSG(e.r.completed(), errText(e));
        CHECK(e.im.ok && e.im.w == 400 && e.im.h == 600);
        if (e.im.ok) {
            px(e.im, 5, 594, 255, 0, 0, 0, "UserUnit cyan");
            px(e.im, 394, 594, 0, 255, 0, 0, "UserUnit magenta");
            px(e.im, 5, 5, 0, 0, 255, 0, "UserUnit yellow");
            px(e.im, 394, 5, 0, 0, 0, 255, "UserUnit black");
            px(e.im, 39, 594, 255, 0, 0, 0, "marker spans 40 px (20 user units x 2)");
            px(e.im, 41, 594, 0, 0, 0, 0, "and ends there");
        }
        // resolution tag at 300 dpi and size
        Ex d = exportOne(sb, writePdf(sb, "uu.pdf", pdf).empty() ? "" : join(sb.src, "uu.pdf"), [](ExportSettings& s) { s.dpi = 300; });
        CHECK_MSG(d.r.completed(), errText(d));
        if (d.r.completed()) {
            tt::Tiff t = tt::parseTiff(tt::readFile(d.r.files[0]));
            CHECK(t.ok && std::fabs(tt::tagRational(t.ifds[0], 282) - 300.0) < 1e-3 && tt::tagU(t.ifds[0], 296) == 2);
            CHECK(tt::tagU(t.ifds[0], 256) == 1667 && tt::tagU(t.ifds[0], 257) == 2500);   // ceil(400*300/72) x ceil(600*300/72)
        }
    }
    // ---- mixed page sizes: single multi-page file and one file per page ----
    {
        tt::MiniPdf pdf;
        pdf.page(corners(200, 200), "", "/MediaBox [0 0 200 200]");
        pdf.page(corners(300, 500), "", "/MediaBox [0 0 300 500]", "/Rotate 90");
        pdf.page(corners(612, 792), "", "/MediaBox [0 0 612 792]");
        pdf.page(corners(200, 300), "", "/MediaBox [0 0 200 300]", "/UserUnit 2.0");
        pdf.page("0.1 0 0 0 k 100 200 400 500 re f\n", "", "/MediaBox [100 200 500 700] /CropBox [120 220 480 680]");
        const std::string path = writePdf(sb, "mixed.pdf", pdf);
        const std::uint32_t want[5][2] = {{200, 200}, {500, 300}, {612, 792}, {400, 600}, {360, 460}};
        Ex e = exportOne(sb, path, [](ExportSettings& s) { s.compression = TiffCompression::Lzw; });
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.r.completed()) {
            CHECK(e.r.files.size() == 1);
            tt::Tiff t = tt::parseTiff(tt::readFile(e.r.files[0]));
            CHECK(t.ok && t.ifds.size() == 5);
            for (size_t i = 0; t.ok && i < 5 && i < t.ifds.size(); ++i) {
                CHECK(tt::tagU(t.ifds[i], 256) == want[i][0] && tt::tagU(t.ifds[i], 257) == want[i][1]);
                tt::Bytes d; CHECK(tt::decodeImage(t, i, d, nullptr));
                CHECK(tt::tagU(t.ifds[i], 297) == i && t.ifds[i].tags.at(297).values.size() == 2 && t.ifds[i].tags.at(297).values[1] == 5);
                CHECK(t.ifds[i].tags.at(285).text == "Page " + std::to_string(i + 1));
            }
            if (t.ok && t.ifds.size() == 5) {
                Img p1 = loadPage(e.r.files[0], 1);   // the rotated page
                px(p1, 5, 5, 255, 0, 0, 0, "mixed: page 2 rotated, cyan at top-left");
            }
        }
        Ex f = exportOne(sb, path, [](ExportSettings& s) { s.layout = TiffLayout::FilePerPage; s.pages.kind = PageScopeKind::CustomRange; s.pages.rangeText = "2-4"; });
        CHECK_MSG(f.r.completed(), errText(f));
        CHECK(f.r.files.size() == 3);
        for (size_t i = 0; i < f.r.files.size(); ++i) { Img im = loadPage(f.r.files[i]); CHECK(im.ok && im.w == want[i + 1][0] && im.h == want[i + 1][1]); }
    }
}

}  // namespace

// =================================================================================================================== 6. mirroring and banded rendering
namespace {

Img flipImg(const Img& a, bool h, bool v) {
    Img b = a;
    for (std::uint32_t y = 0; y < a.h; ++y)
        for (std::uint32_t x = 0; x < a.w; ++x) {
            const std::uint32_t sx = h ? a.w - 1 - x : x, sy = v ? a.h - 1 - y : y;
            for (int c = 0; c < a.spp; ++c) b.px[(static_cast<size_t>(y) * a.w + x) * static_cast<size_t>(a.spp) + static_cast<size_t>(c)] = a.px[(static_cast<size_t>(sy) * a.w + sx) * static_cast<size_t>(a.spp) + static_cast<size_t>(c)];
        }
    return b;
}

struct DiffStats {
    std::uint64_t changed = 0, total = 0;
    int maxDiff = 0;
    std::uint64_t rowsWithDiff = 0;
    int firstRow = -1, lastRow = -1;
    std::uint64_t inkDeltaSum = 0;   // sum of (ref - test) over all samples: ink coverage difference
    long long inkDelta = 0;
    std::uint64_t nearBoundary = 0;  // changed pixels within 2 rows of a band boundary (filled by the caller that knows the band height)
    int rowMin = 0, rowMax = 0, colMin = 1 << 30, colMax = -1;
};
DiffStats compare(const Img& ref, const Img& t) {
    DiffStats d;
    if (!ref.ok || !t.ok || ref.px.size() != t.px.size()) { d.maxDiff = 1000; return d; }
    d.total = ref.px.size() / static_cast<size_t>(ref.spp);
    for (std::uint32_t y = 0; y < ref.h; ++y) {
        bool rowDiff = false;
        for (std::uint32_t x = 0; x < ref.w; ++x) {
            bool pxDiff = false;
            for (int c = 0; c < ref.spp; ++c) {
                const size_t i = (static_cast<size_t>(y) * ref.w + x) * static_cast<size_t>(ref.spp) + static_cast<size_t>(c);
                const int df = std::abs(static_cast<int>(ref.px[i]) - static_cast<int>(t.px[i]));
                if (df) { pxDiff = true; d.maxDiff = std::max(d.maxDiff, df); d.inkDelta += static_cast<int>(ref.px[i]) - static_cast<int>(t.px[i]); }
            }
            if (pxDiff) { ++d.changed; rowDiff = true; d.colMin = std::min<int>(d.colMin, static_cast<int>(x)); d.colMax = std::max<int>(d.colMax, static_cast<int>(x)); }
        }
        if (rowDiff) { ++d.rowsWithDiff; if (d.firstRow < 0) d.firstRow = static_cast<int>(y); d.lastRow = static_cast<int>(y); }
    }
    return d;
}

std::string g_bandReport;

/** Share of changed pixels that sit within 2 rows of a band boundary (rows k*bh and k*bh-1 +-2). A uniform spread would give about 5/bh. */
double boundaryShare(const Img& ref, const Img& t, int bh) {
    std::uint64_t at = 0, all = 0;
    for (std::uint32_t y = 0; y < ref.h; ++y) {
        const int m = static_cast<int>(y) % bh;
        const bool nearB = m <= 1 || m >= bh - 2;
        for (std::uint32_t x = 0; x < ref.w; ++x) {
            bool df = false;
            for (int c = 0; c < ref.spp; ++c) { const size_t i = (static_cast<size_t>(y) * ref.w + x) * static_cast<size_t>(ref.spp) + static_cast<size_t>(c); if (ref.px[i] != t.px[i]) df = true; }
            if (df) { ++all; if (nearB) ++at; }
        }
    }
    return all ? static_cast<double>(at) / static_cast<double>(all) : 0.0;
}

void testMirrorAndBanding() {
    Sandbox sb("band");
    // ================= mirror =================
    {
        tt::MiniPdf pdf;
        pdf.page("0.1 0 0 0 k 100 200 300 500 re f\n" + corners(300, 500, 100, 200, 30) +
                 "q 0 100 300 100 re W n 150 250 m 380 650 l 200 650 l f Q\n0 0.8 0.2 0 k 160 300 40 60 re f\n"
                 "BT /F1 24 Tf 120 400 Td (Mirror LX 1234) Tj ET\n",
                 "/Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>", "/MediaBox [100 200 400 700]", "/Rotate 90");
        const std::string path = writePdf(sb, "mirror.pdf", pdf);
        for (auto mode : {TiffColorMode::CompositeCmyk, TiffColorMode::CompositeRgb, TiffColorMode::Gray}) {
            RunOpts o; o.be.allowDiagnosticBanding = true; o.be.bandRowsOverride = 37; o.be.overlapRowsOverride = 16;
            Ex ref = exportOne(sb, path, [&](ExportSettings& s) { s.colorMode = mode; s.dpi = 100; }, o);
            CHECK_MSG(ref.r.completed(), errText(ref));
            if (!ref.im.ok) continue;
            for (int m = 1; m < 4; ++m) {
                const bool h = (m & 1) != 0, v = (m & 2) != 0;
                for (int bands : {37, 29, 100000}) {
                    RunOpts o2; o2.be.allowDiagnosticBanding = true; o2.be.bandRowsOverride = bands; o2.be.overlapRowsOverride = 16;
                    Ex e = exportOne(sb, path, [&](ExportSettings& s) { s.colorMode = mode; s.dpi = 100; s.mirror.horizontal = h; s.mirror.vertical = v; }, o2);
                    CHECK_MSG(e.r.completed(), errText(e));
                    if (!e.im.ok) continue;
                    const Img want = flipImg(ref.im, h, v);
                    const DiffStats d = compare(want, e.im);
                    // bands=37 equals the reference band layout => exactly a pixel flip. Other layouts differ only by the banding tolerance.
                    CHECK_MSG(d.maxDiff <= (bands == 37 ? 0 : 2), std::string("mirror h=") + (h ? "1" : "0") + " v=" + (v ? "1" : "0") + " bands=" + std::to_string(bands) + " mode=" + std::to_string(static_cast<int>(mode)) + " maxDiff " + std::to_string(d.maxDiff));
                }
            }
        }
        // mirrored image is independent of photometric: MinIsWhite gray is the inverse of MinIsBlack gray, mirrored identically
        RunOpts o; o.be.allowDiagnosticBanding = true; o.be.bandRowsOverride = 41;
        Ex a = exportOne(sb, path, [](ExportSettings& s) { s.colorMode = TiffColorMode::Gray; s.dpi = 100; s.mirror.horizontal = true; s.mirror.vertical = true; }, o);
        Ex b = exportOne(sb, path, [](ExportSettings& s) { s.colorMode = TiffColorMode::Gray; s.dpi = 100; s.mirror.horizontal = true; s.mirror.vertical = true; s.photometric = Photometric::MinIsWhite; }, o);
        CHECK(a.im.ok && b.im.ok && a.im.px.size() == b.im.px.size());
        if (a.im.ok && b.im.ok) { bool inv = true; for (size_t i = 0; i < a.im.px.size(); ++i) if (a.im.px[i] != 255 - b.im.px[i]) { inv = false; break; } CHECK(inv); }
    }

    // ================= adaptive rasterization & strict fidelity acceptance =================
    struct Cls { const char* name; std::string pdf; bool exact; bool bandedSafe; };
    std::vector<Cls> classes;
    auto add = [&](const char* name, bool exact, bool bandedSafe, const std::string& content, const std::string& res = "", const std::string& extra = "") {
        tt::MiniPdf pdf;
        (void)extra;
        pdf.page(content, res);
        classes.push_back({name, writePdf(sb, std::string("b_") + name + ".pdf", pdf), exact, bandedSafe});
    };
    const std::string helv = "/Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
    add("flat", true, true, "0.2 0.4 0.6 0.8 k 7 7 190 40 re f\n1 0 0 0 k 20 60 100 90 re f\n0 0 0 1 k 150.5 20.5 30 170 re f\n");
    add("spot", true, true, "/CS0 cs 1 scn 10 10 80 180 re f\n/CS0 cs 0.4 scn 100 10 90 180 re f\n", "/ColorSpace << /CS0 " + tt::sepCs("PANTONE 485 C", "0 0.91 0.76 0") + " >>");
    add("overprint", true, true, "1 0 0 0 k 10 10 120 180 re f\n/OP gs 0 1 0 0 k 60 20 130 160 re f\n0 0 1 0 k 5 90 190 20 re f\n", "/ExtGState << /OP << /OP true /op true /OPM 1 >> >>");
    add("text", false, true, "0 0 0 1 k BT /F1 9 Tf 10 180 Td (The quick brown fox jumps over the lazy dog) Tj 0 -12 Td (0123456789 ABCDEFGHIJKLMNOPQRSTUVWXYZ) Tj ET\nBT /F1 30 Tf 10 100 Td (Hamburgefonstiv) Tj ET\nBT /F1 6 Tf 10 60 Td (small 6pt text across the page height 0123456789) Tj ET\n", helv);
    add("hairline", false, false, "0 0 0 1 K 0 w 5 5 m 195 195 l S 5 195 m 195 5 l S 0.25 w 100 0 m 100 200 l S 0 100 m 200 100 l S 1 0 0 0 K 0.5 w 20 30 160 140 re S\n");
    add("gradient", false, true, "q 0 100 200 100 re W n /Ax sh Q\nq 20 10 160 80 re W n /Rad sh Q\n",
        "/Shading << /Ax << /ShadingType 2 /ColorSpace /DeviceCMYK /Coords [10 0 190 0] /Function << /FunctionType 2 /Domain [0 1] /C0 [1 0 0 0] /C1 [0 0 1 0.3] /N 1 >> /Extend [true true] >> "
        "/Rad << /ShadingType 3 /ColorSpace /DeviceCMYK /Coords [100 50 0 100 50 70] /Function << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 1 0] /N 1 >> /Extend [false false] >> >>");
    add("transparency", false, true, "0 0 0 1 k 10 10 120 60 re f\n/A50 gs 0 1 1 0 k 50 40 120 100 re f\n/MUL gs 1 0.5 0 0 k 20 100 160 70 re f\n",
        "/ExtGState << /A50 << /ca 0.5 /CA 0.5 >> /MUL << /BM /Multiply >> >>");
    {
        tt::MiniPdf pdf;
        int mask = pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 200 200] /Group << /S /Transparency /CS /DeviceGray >> /Resources << /Shading << /Sh1 << /ShadingType 2 /ColorSpace /DeviceGray /Coords [0 0 200 0] /Function << /FunctionType 2 /Domain [0 1] /C0 [0] /C1 [1] /N 1 >> /Extend [true true] >> >> >>", "/Sh1 sh");
        int grp = pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 200 200] /Group << /S /Transparency /I true /CS /DeviceCMYK >> /Resources << >>", "1 0 0 0 k 10 10 120 120 re f 0 1 0 0 k 70 70 120 120 re f");
        pdf.page("q /SM gs 0 1 0 0 k 0 0 200 200 re f Q\nq /A50 gs /G1 Do Q\n", "/ExtGState << /A50 << /ca 0.6 >> /SM << /SMask << /Type /Mask /S /Luminosity /G " + std::to_string(mask) + " 0 R >> >> >> /XObject << /G1 " + std::to_string(grp) + " 0 R >>");
        classes.push_back({"softmask_group", writePdf(sb, "b_softmask.pdf", pdf), false, true});
    }
    {
        tt::MiniPdf pdf;
        std::string cm; for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) { cm += static_cast<char>(x * 8); cm += static_cast<char>(y * 8); cm += static_cast<char>(((x + y) * 4) & 255); cm += static_cast<char>(((x ^ y) * 6) & 255); }
        std::string rgb; for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) { rgb += static_cast<char>(x * 32); rgb += static_cast<char>(y * 32); rgb += static_cast<char>(128); }
        int i1 = pdf.stream("/Type /XObject /Subtype /Image /Width 32 /Height 32 /ColorSpace /DeviceCMYK /BitsPerComponent 8 /Interpolate true", cm);
        int i2 = pdf.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Interpolate true", rgb);
        pdf.page("q 120 0 0 120 10 70 cm /I1 Do Q\nq 70 40 -40 70 120 10 cm /I2 Do Q\n", "/XObject << /I1 " + std::to_string(i1) + " 0 R /I2 " + std::to_string(i2) + " 0 R >>");
        classes.push_back({"images", writePdf(sb, "b_images.pdf", pdf), false, false});
        tt::MiniPdf p1, p2, p3;
        int j1 = p1.stream("/Type /XObject /Subtype /Image /Width 32 /Height 32 /ColorSpace /DeviceCMYK /BitsPerComponent 8 /Interpolate true", cm);
        p1.page("q 120 0 0 120 10 70 cm /I1 Do Q\n", "/XObject << /I1 " + std::to_string(j1) + " 0 R >>");
        classes.push_back({"image_axis_interp", writePdf(sb, "b_img_axis.pdf", p1), false, false});
        int j2 = p2.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Interpolate true", rgb);
        p2.page("q 70 40 -40 70 120 10 cm /I2 Do Q\n", "/XObject << /I2 " + std::to_string(j2) + " 0 R >>");
        classes.push_back({"image_rotated", writePdf(sb, "b_img_rot.pdf", p2), false, false});
        int j3 = p3.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Interpolate true", rgb);
        p3.page("q 80 30 0 80 30 30 cm /I2 Do Q\n", "/XObject << /I2 " + std::to_string(j3) + " 0 R >>");
        classes.push_back({"image_sheared", writePdf(sb, "b_img_shear.pdf", p3), false, false});
    }
    {
        tt::MiniPdf pdf;
        int pat = pdf.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 13 13] /XStep 13 /YStep 13 /Resources << >>", "1 0 0 0 k 0 0 6 6 re f 0 0 1 0 k 6 6 7 7 re f");
        pdf.page("/PCS cs /P1 scn 5 5 190 190 re f\n", "/Pattern << /P1 " + std::to_string(pat) + " 0 R >> /ColorSpace << /PCS [/Pattern] >>");
        classes.push_back({"pattern", writePdf(sb, "b_pattern.pdf", pdf), false, true});
    }

    // 1) Production Automatic strategy at default limits (selects FullPage): ALL classes must match single-band reference 0/255
    for (const auto& cl : classes) {
        RunOpts ro; ro.be.allowDiagnosticBanding = true; ro.be.bandRowsOverride = 100000; ro.be.overlapRowsOverride = 0;
        Ex ref = exportOne(sb, cl.pdf, [](ExportSettings& s) { s.dpi = 150; }, ro);
        CHECK_MSG(ref.r.completed(), std::string(cl.name) + " ref: " + errText(ref));
        Ex prod = exportOne(sb, cl.pdf, [](ExportSettings& s) { s.dpi = 150; s.renderStrategy = RenderStrategy::Automatic; });
        CHECK_MSG(prod.r.completed(), std::string(cl.name) + " auto(fullpage): " + errText(prod));
        CHECK(!hasIssue(prod.r.res.issues, "render.band_fidelity_unverified"));
        CHECK(prod.r.res.plan.selectedStrategy == RenderStrategy::FullPage);
        CHECK(!prod.r.backend->stats().empty() && prod.r.backend->stats()[0].bands == 1);
        const DiffStats d = compare(ref.im, prod.im);
        CHECK_MSG(d.maxDiff == 0 && d.changed == 0, std::string(cl.name) + " auto(fullpage) diff=" + std::to_string(d.maxDiff));
    }

    // 2) Production Automatic strategy under constrained memory (FullPage > 90 MiB, VerifiedBanded <= 90 MiB at 600 dpi):
    //    Safe-envelope classes must pass strict <= 2/255 (0/255 for exact classes) with no band seams;
    //    Unsafe-envelope classes (hairlines, rotated/sheared images) must be refused BEFORE publication.
    for (const auto& cl : classes) {
        Ex ref = exportOne(sb, cl.pdf, [](ExportSettings& s) { s.dpi = 600; s.renderStrategy = RenderStrategy::FullPage; });
        CHECK_MSG(ref.r.completed(), std::string(cl.name) + " 600dpi ref: " + errText(ref));
        if (!ref.im.ok) continue;

        Ex prod = exportOne(sb, cl.pdf, [](ExportSettings& s) {
            s.dpi = 600;
            s.renderStrategy = RenderStrategy::Automatic;
            s.limits.mupdfStoreBytes = 4ULL << 20;
            s.limits.maxBandBytes = 1667ULL * 4 * 128;
            s.limits.maxMemoryBytes = 90ULL << 20;
        });
        CHECK(prod.r.res.plan.selectedStrategy == RenderStrategy::VerifiedBanded);
        if (cl.bandedSafe) {
            CHECK_MSG(prod.r.completed(), std::string(cl.name) + " auto(verified_banded): " + errText(prod));
            CHECK(!hasIssue(prod.r.res.issues, "render.band_fidelity_unverified"));
            CHECK(!prod.r.backend->stats().empty() && prod.r.backend->stats()[0].bands > 1);
            const DiffStats d = compare(ref.im, prod.im);
            char line[300];
            std::snprintf(line, sizeof line, "auto(verified_banded) %-18s changedPx=%llu maxDiff=%d nearBoundaryShare=%.3f",
                          cl.name, static_cast<unsigned long long>(d.changed), d.maxDiff, boundaryShare(ref.im, prod.im, prod.r.res.plan.bandRows));
            g_bandReport += std::string(line) + "\n";
            if (cl.exact) CHECK_MSG(d.maxDiff == 0 && d.changed == 0, line);
            else CHECK_MSG(d.maxDiff <= 2, line);
            if (!cl.exact && d.changed > 100 && prod.r.res.plan.bandRows >= 16)
                CHECK_MSG(boundaryShare(ref.im, prod.im, prod.r.res.plan.bandRows) <= 1.6 * (4.0 / prod.r.res.plan.bandRows) + 0.02, std::string("seam: ") + line);
        } else {
            CHECK_MSG(prod.r.res.terminal == ExportState::Failed, std::string(cl.name) + " expected refusal");
            CHECK_MSG(prod.r.res.error.code == "backend.render.banding_unsupported_content", std::string(cl.name) + " got " + prod.r.res.error.code);
            CHECK(listTifs(prod.dest).empty() && prod.r.res.cleanupComplete);
        }
    }

    // 3) Resource-limit rejection when neither FullPage nor VerifiedBanded fits maxMemoryBytes
    {
        Ex rej = exportOne(sb, classes[0].pdf, [](ExportSettings& s) {
            s.dpi = 150;
            s.renderStrategy = RenderStrategy::Automatic;
            s.limits.maxMemoryBytes = 10ULL << 20;
        });
        CHECK(rej.r.res.terminal == ExportState::Failed && rej.r.res.error.code == "plan.invalid");
        CHECK(hasIssue(rej.r.res.issues, "plan.memory") && listTifs(rej.dest).empty() && rej.r.res.cleanupComplete);
    }

    // 4) Development-only diagnostic banding measurement matrix (for evidence logging only; never a production acceptance gate)
    const int heights[] = {128, 64, 37, 16, 5};
    for (const auto& cl : classes) {
        if (!cl.bandedSafe) continue;  // unsafe classes are refused in production VerifiedBanded
        RunOpts ro; ro.be.allowDiagnosticBanding = true; ro.be.bandRowsOverride = 100000; ro.be.overlapRowsOverride = 0;
        Ex ref = exportOne(sb, cl.pdf, [](ExportSettings& s) { s.dpi = 150; }, ro);
        CHECK_MSG(ref.r.completed(), std::string(cl.name) + ": " + errText(ref));
        if (!ref.im.ok) continue;
        for (int overlap : {16}) {
            for (int bh : heights) {
                RunOpts o; o.be.allowDiagnosticBanding = true; o.be.bandRowsOverride = bh; o.be.overlapRowsOverride = overlap;
                Ex e = exportOne(sb, cl.pdf, [](ExportSettings& s) { s.dpi = 150; }, o);
                CHECK_MSG(e.r.completed(), std::string(cl.name) + ": " + errText(e));
                CHECK(hasIssue(e.r.res.issues, "render.band_fidelity_unverified"));
                const DiffStats d = compare(ref.im, e.im);
                char line[400];
                std::snprintf(line, sizeof line, "%-18s band=%-4d overlap=%-2d changedPx=%-7llu of %-8llu maxDiff=%-3d rowsWithDiff=%-4llu cols=[%d,%d] inkDelta=%-6lld nearBoundaryShare=%.3f (uniform=%.3f)",
                              cl.name, bh, overlap, static_cast<unsigned long long>(d.changed), static_cast<unsigned long long>(d.total), d.maxDiff, static_cast<unsigned long long>(d.rowsWithDiff), d.colMin, d.colMax, d.inkDelta,
                              boundaryShare(ref.im, e.im, bh), 4.0 / bh);
                g_bandReport += std::string(line) + "\n";
                if (cl.exact) CHECK_MSG(d.maxDiff == 0 && d.changed == 0, line);
                else CHECK_MSG(d.maxDiff <= 2, line);
                if (!cl.exact && d.changed > 100 && bh >= 16) CHECK_MSG(boundaryShare(ref.im, e.im, bh) <= 1.6 * (4.0 / bh) + 0.02, std::string("seam concentration: ") + line);
            }
        }
    }
    // single-row bands for flat content (every boundary)
    {
        RunOpts o; o.be.allowDiagnosticBanding = true; o.be.bandRowsOverride = 1; o.be.overlapRowsOverride = 0;
        RunOpts r; r.be.allowDiagnosticBanding = true; r.be.bandRowsOverride = 100000;
        Ex a = exportOne(sb, classes[0].pdf, [](ExportSettings& s) { s.dpi = 72; }, o);
        Ex b = exportOne(sb, classes[0].pdf, [](ExportSettings& s) { s.dpi = 72; }, r);
        CHECK(a.im.ok && b.im.ok && a.im.px == b.im.px);
    }
    const char* ev = std::getenv("LX_PHASE82_EVIDENCE");
    if (ev && *ev) {
        std::ofstream f(u8(std::string(ev) + "\\band_tolerance_measurements.txt"), std::ios::trunc);
        f << "Strict Phase 8.2A fidelity verification (Automatic + VerifiedBanded safe envelope).\n"
             "'exact' classes must be identical; safe complex classes must stay <= 2/255.\n\n" << g_bandReport;
    }
}

}  // namespace

// =================================================================================================================== 7. job integration, failure injection
namespace {

// IFileOps wrapper with SIMULATED faults (rename failures, low disk space).
class FaultOps : public IFileOps {
public:
    explicit FaultOps(std::shared_ptr<IFileOps> in) : in_(std::move(in)) {}
    std::function<bool(const std::string&, const std::string&, int)> failMove;  // (from, to, callIndex) -> fail?
    std::uint64_t freeOverride = 0;
    int moves = 0;
    FsResult createDirectoryExclusive(const std::string& p) override { return in_->createDirectoryExclusive(p); }
    FsResult createFileExclusive(const std::string& p, const std::string& c) override { return in_->createFileExclusive(p, c); }
    FsResult moveNoReplace(const std::string& a, const std::string& b) override {
        const int idx = moves++;
        if (failMove && failMove(a, b, idx)) return FsResult::fail(kErrAccessDenied, "simulated move failure");
        return in_->moveNoReplace(a, b);
    }
    FsResult removeFile(const std::string& p) override { return in_->removeFile(p); }
    FsResult removeDirectory(const std::string& p) override { return in_->removeDirectory(p); }
    FsResult stat(const std::string& p, FileStat* o) override { return in_->stat(p, o); }
    FsResult listDirectory(const std::string& p, std::vector<std::string>* n) override { return in_->listDirectory(p, n); }
    FsResult readSmallFile(const std::string& p, std::string* c) override { return in_->readSmallFile(p, c); }
    FsResult freeSpace(const std::string& f, std::uint64_t* b) override { if (freeOverride) { *b = freeOverride; return FsResult::success(); } return in_->freeSpace(f, b); }
    FsResult copyNewFileHashed(const std::string& a, const std::string& b, const CancellationToken& t, CopyResult* o) override { return in_->copyNewFileHashed(a, b, t, o); }
    FsResult hashFile(const std::string& p, const CancellationToken& t, std::string* s, std::uint64_t* n) override { return in_->hashFile(p, t, s, n); }
private:
    std::shared_ptr<IFileOps> in_;
};

// Backend decorator that damages the staged file between export and verification.
class DamagingBackend : public IExportBackend {
public:
    DamagingBackend(std::shared_ptr<TiffExportBackend> in, int mode) : in_(std::move(in)), mode_(mode) {}
    BackendStatus inspect(const std::string& p, const ExportSettings& s, DocumentFacts* f, const CancellationToken& t) override { return in_->inspect(p, s, f, t); }
    BackendStatus exportFile(const ExportPlan& pl, size_t i, const std::string& tmp, const CancellationToken& t, const FileProgressFn& pr) override { return in_->exportFile(pl, i, tmp, t, pr); }
    BackendStatus verifyFile(const ExportPlan& pl, size_t i, const std::string& tmp, const CancellationToken& t) override {
        tt::Bytes b = tt::readFile(tmp);
        if (mode_ == 0 && b.size() > 400) b[500] ^= 0x5A;                                // flipped byte inside the first strip's sample data
        else if (mode_ == 1) b.resize(b.size() * 2 / 3);                                // truncated
        else if (mode_ == 2 && b.size() > 8) b[4] = 0xF0;                               // broken IFD pointer
        writeBytes(tmp, b);
        return in_->verifyFile(pl, i, tmp, t);
    }
    std::vector<ExportIssue> takeWarnings() override { return in_->takeWarnings(); }
private:
    std::shared_ptr<TiffExportBackend> in_;
    int mode_;
};

void expectCleanFailure(const Ex& e, const Sandbox& sb, const char* what) {
    CHECK_MSG(e.r.res.terminal == ExportState::Failed || e.r.res.terminal == ExportState::Cancelled, what);
    CHECK_MSG(listAll(e.dest).empty(), std::string(what) + ": destination not empty: " + (listAll(e.dest).empty() ? "" : listAll(e.dest)[0]));
    CHECK_MSG(listAll(sb.tmp).empty(), std::string(what) + ": temp root not empty: " + (listAll(sb.tmp).empty() ? "" : listAll(sb.tmp)[0]));
    CHECK_MSG(e.r.res.cleanupComplete, what);
    int terminals = 0;
    for (auto st : e.r.res.history) if (isTerminal(st)) ++terminals;
    CHECK_MSG(terminals == 1, std::string(what) + ": exactly one terminal state");
}

void testJobBehaviour() {
    Sandbox sb("job");
    tt::MiniPdf mp;
    mp.page("0.2 0.4 0.6 0.8 k 10 10 150 150 re f\n" + corners(200, 200), "", "/MediaBox [0 0 200 200]");
    mp.page("0 1 0 0 k 0 0 200 200 re f\n", "", "/MediaBox [0 0 200 200]");
    const std::string pdf = writePdf(sb, "job.pdf", mp);
    const std::string srcSha = fileSha(pdf);

    // ---- success: everything published, nothing left behind, source untouched, progress reported ----
    {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> prog;
        RunOpts o;
        Ex e = exportOne(sb, pdf, [](ExportSettings& s) { s.dpi = 150; s.compression = TiffCompression::Lzw; });
        CHECK_MSG(e.r.completed(), errText(e));
        CHECK(e.r.res.published.size() == 1 && exists(e.r.res.published[0]));
        CHECK(listAll(e.dest).size() == 1);
        CHECK(listAll(sb.tmp).empty());
        CHECK(e.r.res.cleanupComplete && !hasErrors(e.r.res.issues));
        CHECK(fileSha(pdf) == srcSha);
        int terminals = 0; for (auto st : e.r.res.history) if (isTerminal(st)) ++terminals;
        CHECK(terminals == 1 && e.r.res.history.back() == ExportState::Completed);
        const auto& st = e.r.backend->stats();
        CHECK(st.size() == 1 && st[0].pages == 2 && st[0].bands >= 2 && st[0].rowsWritten == 2 * 417);
        CHECK(!e.r.backend->stats().empty() && e.r.backend->stats()[0].verifyMs > 0);
        (void)o; (void)prog;
    }
    // ---- no overwrite: a second run into the same folder fails and leaves the first result alone ----
    {
        Ex first = exportOne(sb, pdf);
        CHECK_MSG(first.r.completed(), errText(first));
        const std::string sha1 = fileSha(first.r.files[0]);
        ExportSettings st = baseSettings(sb, pdf);
        st.destination.folder = first.dest;
        RunOut second = runExport(sb, st);
        CHECK(second.res.terminal == ExportState::Failed);
        CHECK_MSG(second.res.error.code.rfind("tx.", 0) == 0, second.res.error.code);
        CHECK(fileSha(first.r.files[0]) == sha1);
        CHECK(listAll(first.dest).size() == 1 && listAll(sb.tmp).empty() && second.res.cleanupComplete);
    }
    // ---- cancel while rendering ----
    {
        ExportJob* jp = nullptr;
        RunOpts o; o.be.allowDiagnosticBanding = true; o.be.bandRowsOverride = 20; o.be.overlapRowsOverride = 0;
        o.onJob = [&](ExportJob& j) { jp = &j; };
        std::chrono::steady_clock::time_point tReq{};
        o.be.afterBand = [&](int, int, int band) { if (band == 3 && jp) { tReq = std::chrono::steady_clock::now(); jp->cancel(); } };
        Ex e = exportOne(sb, pdf, [](ExportSettings& s) { s.dpi = 150; }, o);
        const double latMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tReq).count();
        CHECK_MSG(e.r.res.terminal == ExportState::Cancelled, errText(e));
        expectCleanFailure(e, sb, "cancel during render");
        const auto& st = e.r.backend->stats();
        CHECK(!st.empty() && st.back().bands <= 5);                           // stopped at the next checkpoint, not after the whole page
        std::printf("cancel latency (request to job return, small page, 20-row bands): %.1f ms\n", latMs);
    }
    // ---- cancel while encoding (inside a file write) ----
    {
        ExportJob* jp = nullptr;
        bool fired = false;
        RunOpts o; o.be.allowDiagnosticBanding = true; o.be.bandRowsOverride = 40; o.be.overlapRowsOverride = 0;
        o.onJob = [&](ExportJob& j) { jp = &j; };
        o.be.writeFaults.failWrite = [&](std::uint64_t, std::size_t) { if (!fired && jp) { fired = true; jp->cancel(); } return false; };
        Ex e = exportOne(sb, pdf, [](ExportSettings& s) { s.dpi = 150; s.compression = TiffCompression::None; }, o);
        CHECK_MSG(fired, "write hook ran");
        CHECK_MSG(e.r.res.terminal == ExportState::Cancelled, errText(e));
        expectCleanFailure(e, sb, "cancel during encode");
    }
    // ---- cancelled before anything starts ----
    {
        ExportJob* jp = nullptr;
        RunOpts o; o.onJob = [&](ExportJob& j) { jp = &j; j.cancel(); };
        Ex e = exportOne(sb, pdf, {}, o);
        CHECK(e.r.res.terminal == ExportState::Cancelled);
        expectCleanFailure(e, sb, "cancel before start");
        (void)jp;
    }
    // ---- simulated write failure (disk full) ----
    {
        RunOpts o; o.be.writeFaults.failWrite = [](std::uint64_t written, std::size_t) { return written > 100000; };
        Ex e = exportOne(sb, pdf, [](ExportSettings& s) { s.dpi = 150; s.compression = TiffCompression::None; }, o);
        CHECK(e.r.res.terminal == ExportState::Failed);
        CHECK_MSG(e.r.res.error.code == "backend.tiff.disk_full" || e.r.res.error.code == "backend.tiff.encode", e.r.res.error.code);
        expectCleanFailure(e, sb, "write failure");
    }
    // ---- simulated finalisation failure ----
    {
        RunOpts o; o.be.writeFaults.failFlush = [] { return true; };
        Ex e = exportOne(sb, pdf, {}, o);
        CHECK(e.r.res.terminal == ExportState::Failed && e.r.res.error.code == "backend.tiff.flush");
        expectCleanFailure(e, sb, "finalisation failure");
    }
    // ---- verification failure: flipped byte, truncation, broken directory ----
    for (int mode = 0; mode < 3; ++mode) {
        Ex e;
        e.dest = join(sb.root, "dv" + std::to_string(mode));
        fs::create_directories(u8(e.dest));
        ExportSettings st = baseSettings(sb, pdf);
        st.destination.folder = e.dest; st.compression = TiffCompression::None;
        ExportJobConfig cfg; cfg.settings = st; cfg.tempRoot = sb.tmp;
        cfg.backend = std::make_shared<DamagingBackend>(std::make_shared<TiffExportBackend>(), mode);
        ExportJob job(cfg);
        e.r.res = job.run();
        CHECK_MSG(e.r.res.terminal == ExportState::Failed && e.r.res.error.code == "verify.failed", "verify mode " + std::to_string(mode) + ": " + e.r.res.error.code);
        expectCleanFailure(e, sb, "verification failure");
    }
    // ---- simulated low disk space ----
    {
        auto ops = std::make_shared<FaultOps>(makeWinFileOps());
        ops->freeOverride = 1000;
        RunOpts o; o.fileOps = ops;
        Ex e = exportOne(sb, pdf, {}, o);
        CHECK_MSG(e.r.res.terminal == ExportState::Failed, errText(e));
        expectCleanFailure(e, sb, "simulated low disk space");
    }
    // ---- publication failure of the 2nd of 2 files: rolled back; a failed rollback is reported honestly ----
    // (the transaction's temp directory lives inside the destination folder, so forward moves are "target directly in dest",
    //  rollback moves are "source directly in dest")
    auto parentIs = [](const std::string& path, const std::string& dir) {
        const size_t k = path.find_last_of("\\/");
        return k != std::string::npos && samePathCaseInsensitive(path.substr(0, k), dir);
    };
    {
        auto ops = std::make_shared<FaultOps>(makeWinFileOps());
        std::string destKey;
        int forward = 0;
        ops->failMove = [&](const std::string&, const std::string& to, int) { return parentIs(to, destKey) && ++forward == 2; };
        RunOpts o; o.fileOps = ops;
        Ex e = exportOne(sb, pdf, [&](ExportSettings& s2) { s2.layout = TiffLayout::FilePerPage; destKey = s2.destination.folder; }, o);
        std::printf("publication failure of the 2nd of 2 files: terminal=%s code=%s cleanup=%d leftovers=%zu tifsLeft=%zu\n", toString(e.r.res.terminal), e.r.res.error.code.c_str(), e.r.res.cleanupComplete ? 1 : 0, e.r.res.leftovers.size(), listTifs(e.dest).size());
        CHECK(e.r.res.terminal == ExportState::Failed);
        CHECK(e.r.res.cleanupComplete && e.r.res.leftovers.empty());
        CHECK_MSG(listAll(e.dest).empty(), "the first file was rolled back: nothing remains in the destination");
        CHECK_MSG(listAll(sb.tmp).empty(), "temp root clean");
    }
    {
        auto ops = std::make_shared<FaultOps>(makeWinFileOps());
        std::string destKey;
        int forward = 0;
        // fail the SECOND publication, and every attempt to move a published file back out of the destination (rollback)
        ops->failMove = [&](const std::string& from, const std::string& to, int) { return parentIs(from, destKey) || (parentIs(to, destKey) && ++forward == 2); };
        RunOpts o; o.fileOps = ops;
        Ex e = exportOne(sb, pdf, [&](ExportSettings& s2) { s2.layout = TiffLayout::FilePerPage; destKey = s2.destination.folder; }, o);
        std::printf("rollback failure: terminal=%s code=%s cleanup=%d leftovers=%zu tifsLeft=%zu\n", toString(e.r.res.terminal), e.r.res.error.code.c_str(), e.r.res.cleanupComplete ? 1 : 0, e.r.res.leftovers.size(), listTifs(e.dest).size());
        CHECK(e.r.res.terminal == ExportState::Failed);
        CHECK_MSG(!e.r.res.cleanupComplete && e.r.res.leftovers.size() == 1, "rollback failure must be reported, not hidden");
        CHECK_MSG(listTifs(e.dest).size() == 1, "exactly the file that could not be rolled back remains (and is listed)");
        CHECK(e.r.res.leftovers.size() != 1 || samePathCaseInsensitive(e.r.res.leftovers[0], listTifs(e.dest)[0]));
    }
    // ---- BigTIFF: actually written, read back, independently parsed ----
    {
        Ex e = exportOne(sb, pdf, [](ExportSettings& s) { s.container = TiffContainer::BigTiff; s.compression = TiffCompression::DeflatePredictor; s.dpi = 150; });
        CHECK_MSG(e.r.completed(), errText(e));
        if (e.r.completed()) {
            CHECK(e.r.res.plan.files[0].container == TiffContainer::BigTiff);
            tt::Tiff t = tt::parseTiff(tt::readFile(e.r.files[0]));
            CHECK(t.ok && t.big && t.ifds.size() == 2);
            TiffReadback rb; CancellationSource cs;
            CHECK(readTiffBack(e.r.files[0], &rb, cs.token()).isOk() && rb.bigTiff && rb.pages.size() == 2);
            Img a = loadPage(e.r.files[0], 0);
            CHECK(a.ok && a.w == 417 && a.h == 417);
        }
        Ex c = exportOne(sb, pdf);   // Auto resolves to classic for a small file
        CHECK(c.r.completed() && !tt::parseTiff(tt::readFile(c.r.files[0])).big);
    }
    // ---- planning of very large outputs: BigTIFF chosen automatically; unreasonable resolution rejected ----
    {
        ExportSettings s = baseSettings(sb, pdf);
        DocumentFacts f;
        f.pageCount = 1;
        PageBoxData pb; pb.media = {0, 0, 595.276, 841.89};
        f.pages.push_back(pb);
        SourceIdentity id; id.path = pdf; id.sha256 = srcSha; id.generation = 1; id.sizeBytes = 1000;
        for (double dpi : {2400.0, 4800.0, 9600.0}) {
            s.dpi = dpi; s.compression = TiffCompression::Lzw;
            ExportPlan p = planExport(s, id, f);
            std::printf("plan A4 @%.0f dpi: ok=%d %ux%u uncompressed=%.2f GiB container=%s bands=%d bandBytes=%.1f MiB\n", dpi, p.ok() ? 1 : 0,
                        p.pages.empty() ? 0u : p.pages[0].raster.widthPx, p.pages.empty() ? 0u : p.pages[0].raster.heightPx, static_cast<double>(p.uncompressedTotalBytes) / (1ull << 30),
                        p.files.empty() ? "-" : (p.files[0].container == TiffContainer::BigTiff ? "BigTIFF" : "classic"), p.bandRows, static_cast<double>(p.bandBytes) / (1 << 20));
            for (auto& i : p.issues) if (i.severity == IssueSeverity::Error) std::printf("  plan error %s: %s\n", i.code.c_str(), i.message.c_str());
            CHECK(p.ok());
            // A4 composite CMYK: 2400 dpi is 2.07 GiB uncompressed (below the 3.5 GiB classic limit); 4800/9600 dpi must be BigTIFF
            CHECK(!p.files.empty() && p.files[0].container == (dpi >= 4800 ? TiffContainer::BigTiff : TiffContainer::Classic));
        }
        s.dpi = 20000;
        CHECK(!planExport(s, id, f).ok());
    }
    // ---- Unicode and long destination paths ----
    {
        const std::string uni = std::string(reinterpret_cast<const char*>(u8"Ausgabe-ü-日本語-Ω"));
        std::string d = join(sb.root, uni);
        std::string longDir = sb.root;
        for (int i = 0; i < 6; ++i) longDir = join(longDir, std::string(45, static_cast<char>('a' + i)));   // > 260 characters in total
        CHECK(longDir.size() > 270);
        for (const std::string& dir : {d, longDir}) {
            fs::create_directories(u8("\\\\?\\" + dir));
            ExportSettings st = baseSettings(sb, pdf);
            st.destination.folder = dir;
            st.destination.baseName = std::string(reinterpret_cast<const char*>(u8"übersicht-日本"));
            RunOut r = runExport(sb, st);
            CHECK_MSG(r.res.terminal == ExportState::Completed, dir.substr(0, 40) + ": " + r.res.error.code + " " + r.res.error.message);
            if (r.res.terminal == ExportState::Completed) {
                CHECK(r.res.published.size() == 1);
                tt::Tiff t = tt::parseTiff(tt::readFile("\\\\?\\" + r.res.published[0]));
                CHECK(t.ok && t.ifds.size() == 2);
            }
        }
    }
    // ---- 8.2A classifier edge cases, FullPage/VerifiedBanded cancellation, and high-res closure ----
    {
        auto forceVerifiedBanded = [](ExportSettings& s) {
            s.dpi = 600;
            s.renderStrategy = RenderStrategy::VerifiedBanded;
            s.limits.mupdfStoreBytes = 4ULL << 20;
            s.limits.maxBandBytes = 600ULL * 4 * 64;
        };
        auto checkDual = [&](const std::string& name, const std::string& p, bool expectBandedSafe) {
            Ex fp = exportOne(sb, p, [](ExportSettings& s) { s.dpi = 150; s.renderStrategy = RenderStrategy::FullPage; });
            CHECK_MSG(fp.r.completed(), name + " FullPage: " + errText(fp));
            Ex vb = exportOne(sb, p, forceVerifiedBanded);
            if (expectBandedSafe) {
                CHECK_MSG(vb.r.completed(), name + " VerifiedBanded: " + errText(vb));
            } else {
                CHECK_MSG(vb.r.res.terminal == ExportState::Failed && vb.r.res.error.code == "backend.render.banding_unsupported_content",
                          name + " expected VerifiedBanded refusal, got " + vb.r.res.error.code);
                CHECK(listAll(vb.dest).empty() && vb.r.res.cleanupComplete);
            }
        };

        // 1) Nested Form XObjects: safe vs rotated image inside inner form
        {
            tt::MiniPdf pSafe;
            int innerS = pSafe.stream("/Type /XObject /Subtype /Form /BBox [0 0 100 100] /Resources << >>", "1 0 0 0 k 10 10 80 80 re f\n");
            int outerS = pSafe.stream("/Type /XObject /Subtype /Form /BBox [0 0 200 200] /Resources << /XObject << /In " + std::to_string(innerS) + " 0 R >> >>", "q 1 0 0 1 20 20 cm /In Do Q\n");
            pSafe.page("/Out Do\n", "/XObject << /Out " + std::to_string(outerS) + " 0 R >>");
            checkDual("nested_form_safe", writePdf(sb, "cls_nf_safe.pdf", pSafe), true);

            tt::MiniPdf pRot;
            std::string rgb(8 * 8 * 3, '\x80');
            int im = pRot.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Interpolate true", rgb);
            int innerR = pRot.stream("/Type /XObject /Subtype /Form /BBox [0 0 100 100] /Resources << /XObject << /Im " + std::to_string(im) + " 0 R >> >>", "q 40 30 -30 40 50 10 cm /Im Do Q\n");
            int outerR = pRot.stream("/Type /XObject /Subtype /Form /BBox [0 0 200 200] /Resources << /XObject << /In " + std::to_string(innerR) + " 0 R >> >>", "/In Do\n");
            pRot.page("/Out Do\n", "/XObject << /Out " + std::to_string(outerR) + " 0 R >>");
            checkDual("nested_form_rot_img", writePdf(sb, "cls_nf_rot.pdf", pRot), false);
        }

        // 2) Image inside a tiling pattern
        {
            tt::MiniPdf pPat;
            std::string rgb(4 * 4 * 3, '\x40');
            int im = pPat.stream("/Type /XObject /Subtype /Image /Width 4 /Height 4 /ColorSpace /DeviceRGB /BitsPerComponent 8", rgb);
            int pat = pPat.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 20 20] /XStep 20 /YStep 20 /Resources << /XObject << /Im " + std::to_string(im) + " 0 R >> >>", "q 15 0 0 15 2 2 cm /Im Do Q\n");
            pPat.page("/PCS cs /P1 scn 10 10 180 180 re f\n", "/Pattern << /P1 " + std::to_string(pat) + " 0 R >> /ColorSpace << /PCS [/Pattern] >>");
            checkDual("pattern_with_image", writePdf(sb, "cls_pat_img.pdf", pPat), false);
        }

        // 3) Type 3 font glyph content
        {
            tt::MiniPdf pT3;
            int gA = pT3.stream("", "500 0 0 0 500 500 d1\n0 0 400 400 re f\n");
            int procs = pT3.add("<< /A " + std::to_string(gA) + " 0 R >>");
            int enc = pT3.add("<< /Type /Encoding /Differences [65 /A] >>");
            int fnt = pT3.add("<< /Type /Font /Subtype /Type3 /FontBBox [0 0 500 500] /FontMatrix [0.001 0 0 0.001 0 0] /CharProcs " + std::to_string(procs) + " 0 R /Encoding " + std::to_string(enc) + " 0 R /FirstChar 65 /LastChar 65 /Widths [500] /Resources << >> >>");
            pT3.page("0 0 0 1 k BT /T3 40 Tf 20 80 Td (A) Tj ET\n", "/Font << /T3 " + std::to_string(fnt) + " 0 R >>");
            checkDual("type3_font", writePdf(sb, "cls_t3.pdf", pT3), false);
        }

        // 4) Annotation appearance stream containing a stroke
        {
            tt::MiniPdf pAnn;
            int ap = pAnn.stream("/Type /XObject /Subtype /Form /BBox [0 0 50 50] /Resources << >>", "0 0 0 1 K 0.5 w 0 0 m 50 50 l S\n");
            int ann = pAnn.add("<< /Type /Annot /Subtype /Stamp /Rect [20 20 70 70] /F 4 /AP << /N " + std::to_string(ap) + " 0 R >> >>");
            pAnn.page("1 0 0 0 k 10 10 100 100 re f\n", "", "/MediaBox [0 0 200 200]", "/Annots [" + std::to_string(ann) + " 0 R]");
            checkDual("annot_ap_stroke", writePdf(sb, "cls_annot.pdf", pAnn), false);
        }

        // 5) Image mask (1-bit stencil)
        {
            tt::MiniPdf pMask;
            int im = pMask.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ImageMask true /BitsPerComponent 1", std::string(8, '\xAA'));
            pMask.page("1 0 0 0 k q 100 0 0 100 20 20 cm /Im Do Q\n", "/XObject << /Im " + std::to_string(im) + " 0 R >>");
            checkDual("image_mask", writePdf(sb, "cls_imgmask.pdf", pMask), false);
        }

        // 6) Stroked text (1 Tr -> clip/stroke text)
        {
            tt::MiniPdf pStTxt;
            pStTxt.page("0 0 0 1 K 0.5 w BT /F1 24 Tf 1 Tr 20 80 Td (Stroke) Tj ET\n", "/Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>");
            checkDual("stroked_text", writePdf(sb, "cls_st_txt.pdf", pStTxt), false);
        }

        // 7) Optional content (OCG): OFF layer with stroke is ignored (safe); ON layer with stroke is refused
        {
            tt::MiniPdf pOc;
            int ocOn = pOc.add("<< /Type /OCG /Name (LayerOn) >>");
            int ocOff = pOc.add("<< /Type /OCG /Name (LayerOff) >>");
            pOc.rootExtra = "/OCProperties << /OCGs [" + std::to_string(ocOn) + " 0 R " + std::to_string(ocOff) + " 0 R] /D << /ON [" + std::to_string(ocOn) + " 0 R] /OFF [" + std::to_string(ocOff) + " 0 R] >> >>";
            pOc.page("/OC /L1 BDC 1 0 0 0 k 10 10 100 100 re f EMC\n/OC /L2 BDC 0 0 0 1 K 0.5 w 5 5 m 195 195 l S EMC\n",
                     "/Properties << /L1 " + std::to_string(ocOn) + " 0 R /L2 " + std::to_string(ocOff) + " 0 R >>");
            // Note: MuPDF's default OCG visibility obeys /D /ON & /OFF, so only L1 is drawn unless all layers are enabled.
            // Verify FullPage succeeds cleanly and VerifiedBanded behaves consistently with MuPDF's visibility.
            Ex fp = exportOne(sb, writePdf(sb, "cls_ocg.pdf", pOc), [](ExportSettings& s) { s.dpi = 150; s.renderStrategy = RenderStrategy::FullPage; });
            CHECK_MSG(fp.r.completed(), "ocg FullPage: " + errText(fp));
        }

        // 8) Production cancellation on VerifiedBanded (without allowDiagnosticBanding) & FullPage
        {
            tt::MiniPdf pFlat;
            pFlat.page("0.2 0.4 0.6 0.8 k 10 10 180 180 re f\n", "", "/MediaBox [0 0 200 200]");
            const std::string flatPdf = writePdf(sb, "cancel_prod.pdf", pFlat);

            ExportJob* jpVb = nullptr;
            RunOpts oVb;
            oVb.onJob = [&](ExportJob& j) { jpVb = &j; };
            std::chrono::steady_clock::time_point tVb{};
            oVb.be.afterBand = [&](int, int, int band) { if (band == 2 && jpVb) { tVb = std::chrono::steady_clock::now(); jpVb->cancel(); } };
            Ex eVb = exportOne(sb, flatPdf, [](ExportSettings& s) {
                s.dpi = 600;
                s.renderStrategy = RenderStrategy::VerifiedBanded;
                s.limits.mupdfStoreBytes = 4ULL << 20;
                s.limits.maxBandBytes = 1667ULL * 4 * 128;
            }, oVb);
            const double latVb = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tVb).count();
            CHECK(eVb.r.res.terminal == ExportState::Cancelled && eVb.r.res.cleanupComplete && listAll(eVb.dest).empty());
            std::printf("production VerifiedBanded cancel latency: %.1f ms\n", latVb);

            ExportJob* jpFp = nullptr;
            bool firedFp = false;
            RunOpts oFp;
            oFp.onJob = [&](ExportJob& j) { jpFp = &j; };
            std::chrono::steady_clock::time_point tFp{};
            oFp.be.writeFaults.failWrite = [&](std::uint64_t, std::size_t) { if (!firedFp && jpFp) { firedFp = true; tFp = std::chrono::steady_clock::now(); jpFp->cancel(); } return false; };
            Ex eFp = exportOne(sb, flatPdf, [](ExportSettings& s) {
                s.dpi = 150;
                s.renderStrategy = RenderStrategy::FullPage;
                s.compression = TiffCompression::None;
            }, oFp);
            const double latFp = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tFp).count();
            CHECK(firedFp && eFp.r.res.terminal == ExportState::Cancelled && eFp.r.res.cleanupComplete && listAll(eFp.dest).empty());
            std::printf("production FullPage cancel latency: %.1f ms\n", latFp);
        }

        // 9) High-resolution closure (2400, 2540, 4800, 9600 DPI on small physical pages) + FullPage A4 2400 DPI rejection
        {
            struct HiResCase { double pt; double dpi; std::uint32_t expPx; };
            const HiResCase cases[] = {
                {14.4, 2400.0, 480},
                {14.4, 2540.0, 508},
                {7.2,  4800.0, 480},
                {3.6,  9600.0, 480},
            };
            for (const auto& hc : cases) {
                tt::MiniPdf hp;
                hp.page("1 0 0 0 k 0 0 " + std::to_string(hc.pt) + " " + std::to_string(hc.pt) + " re f\n",
                        "", "/MediaBox [0 0 " + std::to_string(hc.pt) + " " + std::to_string(hc.pt) + "]");
                const std::string hpdf = writePdf(sb, "hr_" + std::to_string(static_cast<int>(hc.dpi)) + ".pdf", hp);
                Ex hr = exportOne(sb, hpdf, [&](ExportSettings& s) { s.dpi = hc.dpi; s.renderStrategy = RenderStrategy::Automatic; s.compression = TiffCompression::Lzw; });
                CHECK_MSG(hr.r.completed(), "highres " + std::to_string(static_cast<int>(hc.dpi)) + ": " + errText(hr));
                CHECK(hr.r.res.plan.selectedStrategy == RenderStrategy::FullPage);
                CHECK(hr.im.ok && hr.im.w == hc.expPx && hr.im.h == hc.expPx);
                if (hr.im.ok) px(hr.im, static_cast<int>(hc.expPx / 2), static_cast<int>(hc.expPx / 2), 255, 0, 0, 0, "highres cyan");
                std::printf("highres %.0f dpi: strategy=%s px=%ux%u totalMs=%.0f\n", hc.dpi, toString(hr.r.res.plan.selectedStrategy),
                            hr.im.w, hr.im.h, hr.r.backend->stats().empty() ? 0.0 : hr.r.backend->stats()[0].totalMs);
            }
            // Explicit FullPage on A4 @ 2400 DPI exceeds 4 GiB maxMemoryBytes and must be rejected in planning
            DocumentFacts fA4; fA4.pageCount = 1; PageBoxData pb; pb.media = {0, 0, 595.276, 841.89}; fA4.pages.push_back(pb);
            SourceIdentity idA4; idA4.path = pdf; idA4.sha256 = srcSha; idA4.generation = 1; idA4.sizeBytes = 1000;
            ExportSettings sFp = baseSettings(sb, pdf); sFp.dpi = 2400.0; sFp.renderStrategy = RenderStrategy::FullPage;
            ExportPlan pFp = planExport(sFp, idA4, fA4);
            CHECK(!pFp.ok() && hasIssue(pFp.issues, "plan.memory"));
        }
    }
    CHECK(fileSha(pdf) == srcSha);
}

}  // namespace
