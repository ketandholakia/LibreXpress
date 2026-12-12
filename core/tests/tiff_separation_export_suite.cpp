// tiff_separation_export_test: Phase 8.3 professional separation (plate) TIFF export, end to end.
//
// Covers: raw writer 1-bit matrix (every 1-bit compression x photometric x widths incl. not divisible by 8 x
// multi-strip, positive/negative), the independent T.6 G4 decoder (analytical + random cross-check against
// MuPDF's own CCITTFaxDecode filter, plus a negative control for the FillOrder byte reversal), plate export on
// analytical fixtures (process patches at 0/20/.../100%, rich black, spots, tints, technical inks, White, Varnish),
// polarity x photometric matrix, mirroring (8-bit, 1-bit with odd width, and vertical across diagnostic band
// boundaries), 1-bit threshold semantics on an asymmetric stripe fixture that catches first-pixel row repetition,
// absent-ink policies including a declared-but-unpainted ink, solo-vs-larger-selection coverage invariance,
// multi-page ordering, manifest content and publication, refusal gates (folded colorants, damaged measurement,
// banded 1-bit), conflicting alternate definitions (including stream tint transforms), transaction failure
// injection and cancellation during the batch, and plate equality with the viewer separation engine.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "PdfSeparationEngine.h"

#include "export/ExportFileOps.h"
#include "export/ExportJob.h"
#include "export/ExportManifest.h"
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
    for (auto& e : fs::directory_iterator(u8(dir), ec)) if (e.path().extension() == ".tif") v.push_back(str(e.path().filename()));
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
        n << "lx83_" << tag << "_" << GetCurrentProcessId() << "_" << std::chrono::steady_clock::now().time_since_epoch().count();
        root = str(fs::temp_directory_path() / n.str());
        src = join(root, "src"); tmp = join(root, "tmp"); dest = join(root, "dest");
        for (auto& d : {root, src, tmp, dest}) fs::create_directories(u8(d));
    }
    ~Sandbox() { std::error_code ec; fs::remove_all(u8("\\\\?\\" + root), ec); }
    /** A fresh destination subfolder: exports never overwrite, so each settings variant gets its own. */
    std::string freshDest(const std::string& sub) const {
        const std::string d = join(dest, sub);
        fs::create_directories(u8(d));
        return d;
    }
};

std::string writePdf(const Sandbox& sb, const std::string& name, tt::MiniPdf& pdf) {
    const std::string p = join(sb.src, name);
    writeAll(p, pdf.build());
    return p;
}

ExportSettings baseSettings(const Sandbox& sb, const std::string& pdfPath, const std::string& destSub = "") {
    ExportSettings s;
    s.source.path = pdfPath;
    s.source.generation = 1;
    s.destination.folder = destSub.empty() ? sb.dest : sb.freshDest(destSub);
    s.destination.baseName = "job";
    s.dpi = 72.0;
    s.colorMode = TiffColorMode::Plates;
    s.layout = TiffLayout::FilePerInk;
    s.compression = TiffCompression::None;
    return s;
}

struct Img {
    bool ok = false;
    std::uint32_t w = 0, h = 0;
    int spp = 0, bps = 8;
    tt::Bytes px;  // 8-bit: w*h*spp samples; 1-bit: unpacked 0/1 per pixel
    std::uint8_t at(std::uint32_t x, std::uint32_t y, int c = 0) const {
        return px[(static_cast<size_t>(y) * w + x) * static_cast<size_t>(spp) + static_cast<size_t>(c)];
    }
};

/** Decodes a plate TIFF with the independent decoder: 8-bit samples as-is, 1-bit unpacked to 0/1 bytes. */
Img decodePlate(const std::string& path, size_t page = 0) {
    Img im;
    tt::Tiff t = tt::parseTiff(tt::readFile(path));
    if (!t.ok || page >= t.ifds.size()) return im;
    const std::uint32_t W = static_cast<std::uint32_t>(tt::tagU(t.ifds[page], 256));
    const std::uint32_t H = static_cast<std::uint32_t>(tt::tagU(t.ifds[page], 257));
    const std::uint64_t bps = tt::tagU(t.ifds[page], 258, 1);
    im.w = W;
    im.h = H;
    im.spp = static_cast<int>(tt::tagU(t.ifds[page], 277, 1));
    im.bps = static_cast<int>(bps);
    if (bps == 8) {
        im.ok = tt::decodeImage(t, page, im.px, nullptr);
        return im;
    }
    // packed 1-bit: decode strips by hand (all plate compressions are None/LZW/Deflate/PackBits/G4)
    const std::uint64_t comp = tt::tagU(t.ifds[page], 259, 1);
    const std::uint64_t fill = tt::tagU(t.ifds[page], 266, 1);  // FillOrder
    const std::uint64_t rps = tt::tagU(t.ifds[page], 278, H);
    auto offs = t.ifds[page].tags.find(273), cnts = t.ifds[page].tags.find(279);
    if (offs == t.ifds[page].tags.end() || cnts == t.ifds[page].tags.end()) return im;
    const std::size_t rowBytes = (static_cast<std::size_t>(W) + 7) / 8;
    tt::Bytes packed(rowBytes * H, 0);
    const std::uint64_t nStrips = (H + rps - 1) / rps;
    bool ok = offs->second.values.size() == nStrips && cnts->second.values.size() == nStrips;
    for (std::uint64_t s = 0; ok && s < nStrips; ++s) {
        const std::uint64_t o = offs->second.values[static_cast<size_t>(s)], c = cnts->second.values[static_cast<size_t>(s)];
        const std::uint8_t* p = &t.data[static_cast<size_t>(o)];
        const std::uint64_t rows = std::min<std::uint64_t>(rps, H - s * rps);
        const std::size_t expect = static_cast<std::size_t>(rows) * rowBytes;
        tt::Bytes raw;
        if (comp == 1) { ok = c >= expect; raw.assign(p, p + expect); }
        else if (comp == 5) { ok = tt::lzwDecode(p, static_cast<size_t>(c), raw); }
        else if (comp == 8 || comp == 32946) { ok = tt::zlibInflate(p, static_cast<size_t>(c), raw); }
        else if (comp == 32773) { ok = tt::packBitsDecode(p, static_cast<size_t>(c), expect, raw); }
        else if (comp == 4) {
            // G4 through MuPDF's own fax decoder (independent of libtiff); strips are FillOrder 2 (see TiffWriter.cpp)
            CHECK(fill == 2);
            ok = tt::g4Decode(p, static_cast<size_t>(c), W, static_cast<std::uint32_t>(rows), raw);
        }
        else ok = false;
        if (ok) std::memcpy(&packed[static_cast<size_t>(s * rps) * rowBytes], raw.data(), std::min(raw.size(), expect));
    }
    if (!ok) return im;
    im.ok = true;
    tt::unpack1Bit(packed.data(), W, H, im.px);
    im.spp = 1;
    return im;
}

// decoded-plate cache shared by all comparisons within one process (plates are immutable once written)
std::map<std::string, Img>& plateCache() {
    static std::map<std::string, Img> c;
    return c;
}
const Img& plate(const std::string& path, size_t page = 0) {
    auto& c = plateCache();
    const std::string key = page == 0 ? path : path + "#" + std::to_string(page);
    auto it = c.find(key);
    if (it == c.end())
        it = c.emplace(key, decodePlate(path, page)).first;
    return it->second;
}

struct RunOut {
    ExportResult res;
    std::shared_ptr<TiffExportBackend> backend;
    std::vector<std::string> files;     // .tif file NAMES (not paths)
    bool completed() const { return res.terminal == ExportState::Completed; }
};

struct RunOpts {
    TiffExportBackend::Options be;
    std::shared_ptr<IFileOps> fileOps;
    std::function<void(ExportJob&)> onJob;
};

RunOut runExport(const ExportSettings& st, RunOpts o = {}) {
    RunOut out;
    out.backend = std::make_shared<TiffExportBackend>(o.be);
    ExportJobConfig cfg;
    cfg.settings = st;
    cfg.backend = out.backend;
    cfg.tempRoot = st.destination.folder + ".tmp";
    fs::create_directories(u8(cfg.tempRoot));
    if (o.fileOps) cfg.fileOps = o.fileOps;
    ExportJob job(cfg);
    if (o.onJob) o.onJob(job);
    out.res = job.run();
    out.files = listTifs(st.destination.folder);
    return out;
}

std::string manifestName(const ExportSettings& st) {
    return manifestFileNameFor(sanitizeFileComponent(st.destination.baseName, 80));
}
std::string manifestText(const ExportSettings& st) {
    std::ifstream f(u8(join(st.destination.folder, manifestName(st))), std::ios::binary);
    std::ostringstream o;
    o << f.rdbuf();
    return o.str();
}
bool manifestExists(const ExportSettings& st) { return exists(join(st.destination.folder, manifestName(st))); }

std::string errText(const RunOut& r) { return r.res.error.code + ": " + r.res.error.message; }

// ---- fixtures ---------------------------------------------------------------------------------------
std::string rectCmyk(double x, double y, double w, double h, double c, double m, double yy, double k) {
    std::ostringstream o;
    o << c << " " << m << " " << yy << " " << k << " k " << x << " " << y << " " << w << " " << h << " re f\n";
    return o.str();
}
std::string rectSpot(const char* csName, double x, double y, double w, double h, double tint) {
    std::ostringstream o;
    o << "/" << csName << " cs " << tint << " scn " << x << " " << y << " " << w << " " << h << " re f\n";
    return o.str();
}

/** The standard multi-ink fixture page (200x200 pt): CMYK steps 0/20/.../100%, rich black, two spots, a spot
 *  tint, DieCut (technical), White and Varnish. */
std::string makeInkFixture(const Sandbox& sb, const std::string& name, const std::string& boxes = "") {
    tt::MiniPdf pdf;
    std::string cs = "/ColorSpace << /CS0 " + tt::sepCs("PANTONE 485 C", "0 0.91 0.76 0") +
                     " /CS1 " + tt::sepCs("PANTONE 300 C", "1 0.79 0 0") +
                     " /CS2 " + tt::sepCs("DieCut", "0 0 0 1") +
                     " /CS3 " + tt::sepCs("White", "0 0 0 0") +
                     " /CS4 " + tt::sepCs("Varnish", "0 0 0 0.5") + " >>";
    std::string content;
    for (int i = 0; i < 6; ++i) {
        const double t = i / 5.0;
        content += rectCmyk(10 + i * 12, 150, 10, 40, t, 0, 0, 0);
        content += rectCmyk(10 + i * 12, 105, 10, 40, 0, t, 0, 0);
        content += rectCmyk(10 + i * 12, 60, 10, 40, 0, 0, t, 0);
        content += rectCmyk(10 + i * 12, 15, 10, 40, 0, 0, 0, t);
    }
    content += rectCmyk(95, 150, 40, 40, 1, 1, 1, 1);   // rich black 400%
    content += rectSpot("CS0", 95, 105, 40, 40, 1.0);   // PANTONE 485 C solid
    content += rectSpot("CS0", 95, 60, 40, 40, 0.5);    // PANTONE 485 C tint 50%
    content += rectSpot("CS1", 140, 150, 40, 40, 1.0);  // PANTONE 300 C solid
    content += rectSpot("CS2", 140, 60, 40, 40, 1.0);   // DieCut
    content += rectSpot("CS3", 140, 105, 20, 20, 1.0);  // White
    content += rectSpot("CS4", 165, 105, 20, 20, 1.0);  // Varnish
    pdf.page(content, cs, boxes.empty() ? "/MediaBox [0 0 200 200]" : boxes);
    return writePdf(sb, name, pdf);
}

/** Vertical stripes of distinct cyan tints on a `widthPt` x `heightPt` page at 72 dpi. Every stripe spans the full
 *  height, the first stripe is solid, and no two adjacent stripes share a tint: a 1-bit reader that repeats the first
 *  pixel's coverage across the row would turn the whole row into ink, so this fixture cannot pass such a bug. */
std::string makeStripeFixture(const Sandbox& sb, const std::string& name, int widthPt, int heightPt) {
    static const double tints[] = {1.0, 0.45, 0.8, 0.2, 0.65, 0.05, 0.9, 0.3, 0.55, 0.1, 0.75, 0.35, 0.95, 0.15};
    tt::MiniPdf pdf;
    std::string content;
    int x = 0;
    for (int i = 0; x < widthPt; ++i) {
        const int w = std::min(4, widthPt - x);
        content += rectCmyk(x, 0, w, heightPt, tints[i % 14], 0, 0, 0);
        x += w;
    }
    std::ostringstream box;
    box << "/MediaBox [0 0 " << widthPt << " " << heightPt << "]";
    pdf.page(content, "", box.str());
    return writePdf(sb, name, pdf);
}

struct Pt { double x, y; };
Pt centre(double x0, double y0, double w, double h) { return {x0 + w / 2.0, y0 + h / 2.0}; }

/** Decoded plate sample at a page point (y flipped to raster space). Uses the shared cache. */
int sampleAt(const std::string& folder, const std::string& file, Pt p, int w = 200) {
    const Img& im = plate(join(folder, file));
    if (!im.ok || im.w != static_cast<std::uint32_t>(w)) return -1;
    const int x = static_cast<int>(p.x), y = static_cast<int>(im.h) - static_cast<int>(p.y);
    if (x < 0 || y < 0 || x >= static_cast<int>(im.w) || y >= static_cast<int>(im.h)) return -2;
    return im.px[(static_cast<size_t>(y) * im.w + static_cast<size_t>(x))];
}

// ---- manifest helpers (tiny hand parser; the manifest is our own deterministic JSON) ------------------
std::string jsonStringAfter(const std::string& text, size_t from, const std::string& key) {
    const std::string pat = "\"" + key + "\": \"";
    size_t p = text.find(pat, from);
    if (p == std::string::npos) return {};
    p += pat.size();
    std::string out;
    while (p < text.size() && text[p] != '"') {
        if (text[p] == '\\' && p + 1 < text.size()) { ++p; out += text[p] == 'n' ? '\n' : text[p]; }
        else out += text[p];
        ++p;
    }
    return out;
}
std::int64_t jsonIntAfter(const std::string& text, size_t from, const std::string& key) {
    const std::string pat = "\"" + key + "\": ";
    size_t p = text.find(pat, from);
    if (p == std::string::npos) return -1;
    p += pat.size();
    return std::strtoll(text.c_str() + p, nullptr, 10);
}
bool jsonContains(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }

}  // namespace

// =================================================================================================================== 1. raw writer 1-bit + G4 decoder
namespace {

tt::Bytes patternRows(std::uint32_t w, std::uint32_t h, int seed) {
    tt::Bytes px(static_cast<size_t>(w) * h);
    std::uint32_t s = static_cast<std::uint32_t>(seed) * 2654435761u + 1u;
    for (auto& v : px) {
        s = s * 1664525u + 1013904223u;
        v = static_cast<std::uint8_t>((s >> 24) & 1);
    }
    return px;
}

tt::Bytes packRows(const tt::Bytes& bits01, std::uint32_t w, std::uint32_t h, bool bit1IsStoredOne) {
    const std::size_t rowBytes = (static_cast<std::size_t>(w) + 7) / 8;
    tt::Bytes packed(rowBytes * h, 0);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint8_t b = bits01[static_cast<size_t>(y) * w + x];
            if (bit1IsStoredOne ? b : !b) packed[static_cast<size_t>(y) * rowBytes + (x >> 3)] |= static_cast<std::uint8_t>(0x80u >> (x & 7));
        }
    return packed;
}

/** Writes a 1-bit gray TIFF through the production writer (rows = stored bits) and decodes it back independently. */
void writeAndVerify1Bit(const std::string& dir, const char* tag, TiffCompression comp, Photometric photo, std::uint32_t w, std::uint32_t h,
                        const tt::Bytes& bits01) {
    const std::string path = join(dir, std::string("b1_") + tag + ".tif");
    auto w8 = makeTiffWriter();
    TiffFileSpec spec;
    spec.container = TiffContainer::Classic;
    spec.compression = comp;
    spec.bitsPerSample = 1;
    spec.samplesPerPixel = 1;
    spec.photometric = photo;
    spec.colorMode = TiffColorMode::Gray;
    CHECK_MSG(w8->begin(path, spec).isOk(), tag);
    TiffPageSpec ps;
    ps.widthPx = w;
    ps.heightPx = h;
    ps.dpi = 300;
    CHECK(w8->beginPage(ps).isOk());
    const std::size_t rowBytes = (static_cast<std::size_t>(w) + 7) / 8;
    const tt::Bytes packed = packRows(bits01, w, h, photo == Photometric::MinIsWhite);
    for (std::uint32_t y = 0; y < h; ++y) CHECK(w8->writeRows(&packed[y * rowBytes], 1, rowBytes).isOk());
    CHECK(w8->endPage().isOk());
    CHECK(w8->finish().isOk());

    TiffReadback rb;
    CHECK(readTiffBack(path, &rb, CancellationToken()).isOk());
    CHECK(rb.pages.size() == 1);
    CHECK(rb.pages[0].bitsPerSample == 1 && rb.pages[0].samplesPerPixel == 1);
    CHECK(rb.pages[0].fillOrder == (comp == TiffCompression::CcittG4 ? 2 : 1));  // G4 strips are LSB-first (fax convention)
    CHECK(rb.pages[0].photometric == (photo == Photometric::MinIsWhite ? 0 : 1));
    const int wantComp = comp == TiffCompression::None ? 1 : comp == TiffCompression::Lzw ? 5 : comp == TiffCompression::PackBits ? 32773 : comp == TiffCompression::CcittG4 ? 4 : 8;
    CHECK(rb.pages[0].compression == wantComp);

    Img im = decodePlate(path);
    CHECK_MSG(im.ok, tag);
    CHECK(im.w == w && im.h == h && im.bps == 1);
    for (std::uint32_t y = 0; y < h && im.ok; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            // decodePlate returns STORED bits; the caller supplies ink bits, so MinIsBlack storage is inverted
            const std::uint8_t wantStored = photo == Photometric::MinIsWhite ? bits01[static_cast<size_t>(y) * w + x]
                                                                            : static_cast<std::uint8_t>(1 - bits01[static_cast<size_t>(y) * w + x]);
            const std::uint8_t got = im.px[static_cast<size_t>(y) * w + x];
            if (got != wantStored) {
                CHECK_MSG(false, std::string(tag) + ": pixel (" + std::to_string(x) + "," + std::to_string(y) + ") got " + std::to_string(got) + " want " + std::to_string(wantStored));
                return;
            }
        }
    CHECK(true);
}

void testWriter1BitMatrix() {
    Sandbox sb("b1w");
    const std::uint32_t w = 61, h = 29;  // width NOT divisible by 8
    tt::Bytes bits01(static_cast<size_t>(w) * h);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) bits01[static_cast<size_t>(y) * w + x] = static_cast<std::uint8_t>((x * 13 + y * 7) % 5 < 2 ? 1 : 0);

    for (TiffCompression comp : {TiffCompression::None, TiffCompression::Lzw, TiffCompression::Deflate, TiffCompression::PackBits, TiffCompression::CcittG4})
        for (Photometric photo : {Photometric::MinIsBlack, Photometric::MinIsWhite})
            writeAndVerify1Bit(sb.dest, (std::to_string(static_cast<int>(comp)) + "_" + std::to_string(static_cast<int>(photo))).c_str(), comp, photo, w, h, bits01);

    for (std::uint32_t tw : {1u, 7u, 8u, 9u, 15u, 16u, 17u}) {
        tt::Bytes tb(static_cast<size_t>(tw) * 9);
        for (size_t i = 0; i < tb.size(); ++i) tb[i] = static_cast<std::uint8_t>((i * 5 + 3) % 3 == 0);
        for (TiffCompression comp : {TiffCompression::CcittG4, TiffCompression::PackBits}) {
            std::ostringstream tag;
            tag << "w" << tw << "_" << toString(comp);
            writeAndVerify1Bit(sb.dest, tag.str().c_str(), comp, Photometric::MinIsWhite, tw, 9, tb);
        }
    }

    // multi-strip: 3 px wide, very tall (many G4 strips), both photometrics
    {
        tt::Bytes tall(3 * 500000);
        for (size_t i = 0; i < tall.size(); ++i) tall[i] = static_cast<std::uint8_t>((i / 3) % 100 < 40);
        for (Photometric photo : {Photometric::MinIsBlack, Photometric::MinIsWhite})
            writeAndVerify1Bit(sb.dest, photo == Photometric::MinIsWhite ? "tall_w" : "tall_b", TiffCompression::CcittG4, photo, 3, 500000, tall);
    }

    // all-white / all-black pages and alternating pixels (codec worst cases), both photometrics
    {
        tt::Bytes aw(17 * 23, 0), ab(17 * 23, 1), alt(17 * 23);
        for (size_t i = 0; i < alt.size(); ++i) alt[i] = static_cast<std::uint8_t>(i % 2);
        for (Photometric photo : {Photometric::MinIsBlack, Photometric::MinIsWhite}) {
            const char* t = photo == Photometric::MinIsWhite ? "w" : "b";
            writeAndVerify1Bit(sb.dest, (std::string("allwhite") + t).c_str(), TiffCompression::CcittG4, photo, 17, 23, aw);
            writeAndVerify1Bit(sb.dest, (std::string("allblack") + t).c_str(), TiffCompression::CcittG4, photo, 17, 23, ab);
            writeAndVerify1Bit(sb.dest, (std::string("alternating") + t).c_str(), TiffCompression::CcittG4, photo, 17, 23, alt);
        }
    }

    // random patterns cross-checked against MuPDF's own CCITTFaxDecode filter (a different decoder entirely)
    for (int seed = 1; seed <= 6; ++seed) {
        const std::uint32_t w = 40 + static_cast<std::uint32_t>(seed) * 7, h = 12 + static_cast<std::uint32_t>(seed) * 5;
        tt::Bytes bits = patternRows(w, h, seed);
        const std::string path = join(sb.dest, "g4rnd" + std::to_string(seed) + ".tif");
        auto w8 = makeTiffWriter();
        TiffFileSpec spec;
        spec.container = TiffContainer::Classic; spec.compression = TiffCompression::CcittG4;
        spec.bitsPerSample = 1; spec.samplesPerPixel = 1; spec.photometric = Photometric::MinIsWhite; spec.colorMode = TiffColorMode::Gray;
        CHECK(w8->begin(path, spec).isOk());
        TiffPageSpec ps; ps.widthPx = w; ps.heightPx = h; ps.dpi = 300;
        CHECK(w8->beginPage(ps).isOk());
        const tt::Bytes packed = packRows(bits, w, h, true);
        const std::size_t rowBytes = (static_cast<std::size_t>(w) + 7) / 8;
        for (std::uint32_t y = 0; y < h; ++y) CHECK(w8->writeRows(&packed[y * rowBytes], 1, rowBytes).isOk());
        CHECK(w8->endPage().isOk());
        CHECK(w8->finish().isOk());

        // decode the strip through MuPDF's fax decoder (independent of libtiff; the file's FillOrder is 2)
        tt::Bytes fileBytes = tt::readFile(path);
        tt::Tiff t = tt::parseTiff(fileBytes);
        CHECK(t.ok);
        CHECK(tt::tagU(t.ifds[0], 266, 1) == 2);  // FillOrder 2 for G4
        auto offs = t.ifds[0].tags.find(273), cnts = t.ifds[0].tags.find(279);
        const std::uint8_t* sp = &fileBytes[static_cast<size_t>(offs->second.values[0])];
        tt::Bytes strip(sp, sp + static_cast<size_t>(cnts->second.values[0]));
        tt::Bytes ours;
        std::string g4err;
        CHECK_MSG(tt::g4Decode(strip.data(), strip.size(), w, h, ours, &g4err), g4err);
        CHECK(ours == packRows(bits, w, h, true));
        // NEGATIVE CONTROL for the byte-reversal rule: the same FillOrder 2 strip handed to the MSB-first fax decoder
        // WITHOUT the per-byte reversal must not reproduce the writer's packed rows. This is the evidence that the
        // reversal is a real property of this FillOrder/codec combination, not a reflective no-op.
        {
            tt::Bytes without;
            std::string noRevErr;
            const bool decoded = tt::g4Decode(strip.data(), strip.size(), w, h, without, &noRevErr, false);
            CHECK_MSG(!decoded || without != ours, "FillOrder 2 strip decoded identically without the required byte reversal");
        }
        // corruption is detected: flipping a byte of the stream must fail the decode or change the output
        {
            tt::Bytes corrupt = strip;
            corrupt[corrupt.size() / 2] ^= 0xFF;
            tt::Bytes bad;
            const bool decoded = tt::g4Decode(corrupt.data(), corrupt.size(), w, h, bad, &g4err);
            CHECK(!decoded || bad != ours);
        }
    }
}

}  // namespace

// =================================================================================================================== 2. analytical plate coverage
namespace {

void testPlateCoverage() {
    Sandbox sb("cov");
    const std::string pdf = makeInkFixture(sb, "ink.pdf");
    ExportSettings st = baseSettings(sb, pdf);
    st.photometric = Photometric::MinIsWhite;  // stored byte == canonical coverage: easiest analytics
    RunOut r = runExport(st);
    CHECK_MSG(r.completed(), errText(r));
    CHECK_MSG(r.files.size() == 9, "plate count: " + std::to_string(r.files.size()));
    for (const char* f : {"job_C.tif", "job_K.tif", "job_M.tif", "job_Y.tif", "job_PANTONE 485 C.tif", "job_PANTONE 300 C.tif",
                          "job_DieCut.tif", "job_White.tif", "job_Varnish.tif"})
        CHECK_MSG(std::find(r.files.begin(), r.files.end(), f) != r.files.end(), f);

    // ---- manifest: published, complete, exact names, per-file hashes ---------------------------------------------------
    CHECK(manifestExists(st));
    const std::string mf = manifestText(st);
    CHECK(jsonIntAfter(mf, 0, "schemaVersion") == 1);
    CHECK(jsonStringAfter(mf, 0, "requestedScope") == "all pages");
    CHECK(jsonStringAfter(mf, 0, "missingInkPolicy") == "WriteBlankPlates");
    CHECK(jsonStringAfter(mf, 0, "renderingStrategy") == "FullPage");
    for (const char* ink : {"PANTONE 485 C", "PANTONE 300 C", "DieCut", "White", "Varnish"})
        CHECK_MSG(jsonContains(mf, ink), ink);
    size_t searchFrom = 0;
    for (const auto& f : r.files) {
        const size_t pos = mf.find("\"fileName\": \"" + f + "\"");  // the manifest is in PLAN order, not alphabetical
        CHECK_MSG(pos != std::string::npos, f + " | manifest:\n" + mf);
        if (pos == std::string::npos) break;
        const std::string sha = jsonStringAfter(mf, pos, "sha256");
        CHECK_MSG(sha == fileSha(join(st.destination.folder, f)), f + " sha mismatch: " + sha.substr(0, 12));
        searchFrom = pos + 1;
    }
    CHECK(searchFrom > 0);
    const auto all = listAll(st.destination.folder);
    CHECK(all.size() == r.files.size() + 1);  // plates + the manifest

    // ---- analytical coverage (MinIsWhite + Positive => stored byte == coverage) ----------------------------------------
    const int steps[6] = {0, 51, 102, 153, 204, 255};
    for (int i = 0; i < 6; ++i) CHECK(sampleAt(st.destination.folder, "job_C.tif", centre(10 + i * 12, 150, 10, 40)) == steps[i]);
    for (int i = 0; i < 6; ++i) CHECK(sampleAt(st.destination.folder, "job_M.tif", centre(10 + i * 12, 105, 10, 40)) == steps[i]);
    for (int i = 0; i < 6; ++i) CHECK(sampleAt(st.destination.folder, "job_Y.tif", centre(10 + i * 12, 60, 10, 40)) == steps[i]);
    for (int i = 0; i < 6; ++i) CHECK(sampleAt(st.destination.folder, "job_K.tif", centre(10 + i * 12, 15, 10, 40)) == steps[i]);
    for (const char* f : {"job_C.tif", "job_M.tif", "job_Y.tif", "job_K.tif"})
        CHECK(sampleAt(st.destination.folder, f, centre(95, 150, 40, 40)) == 255);  // rich black 400%
    CHECK(std::abs(sampleAt(st.destination.folder, "job_PANTONE 485 C.tif", centre(95, 105, 40, 40)) - 255) <= 1);   // solid tint 1.0 -> full plate
    CHECK(std::abs(sampleAt(st.destination.folder, "job_PANTONE 485 C.tif", centre(95, 60, 40, 40)) - 128) <= 2);    // 50% tint -> half plate
    CHECK(std::abs(sampleAt(st.destination.folder, "job_PANTONE 300 C.tif", centre(140, 150, 40, 40)) - 255) <= 1);
    CHECK(sampleAt(st.destination.folder, "job_PANTONE 300 C.tif", centre(10, 150, 10, 40)) == 0);  // paper
    CHECK(sampleAt(st.destination.folder, "job_DieCut.tif", centre(140, 60, 40, 40)) == 255);
    CHECK(sampleAt(st.destination.folder, "job_White.tif", centre(140, 105, 20, 20)) == 255);
    CHECK(sampleAt(st.destination.folder, "job_White.tif", centre(165, 105, 20, 20)) == 0);
    // spots render as SPOT planes in plate mode: the process plates stay clean under spot patches (the alternate
    // colour space is composite-only)
    CHECK(sampleAt(st.destination.folder, "job_K.tif", centre(165, 105, 20, 20)) == 0);
    CHECK(sampleAt(st.destination.folder, "job_Varnish.tif", centre(165, 105, 20, 20)) == 255);
    // knockout: cyan plate under the DieCut patch is paper (both rectangles do not overlap)

    // ---- tags and cross-plate alignment ---------------------------------------------------------------------------------
    std::uint32_t w0 = 0, h0 = 0;
    for (const auto& f : r.files) {
        tt::Tiff t = tt::parseTiff(tt::readFile(join(st.destination.folder, f)));
        CHECK(t.ok && t.ifds.size() == 1);
        const auto& ifd = t.ifds[0];
        CHECK(tt::tagU(ifd, 258, 1) == 8 && tt::tagU(ifd, 277, 1) == 1);  // 8-bit, 1 sample per pixel
        CHECK(tt::tagU(ifd, 262, 0) == 0);                                 // MinIsWhite
        CHECK(!tt::hasTag(ifd, 34675));                                    // no ICC tag on raw coverage
        CHECK(!tt::hasTag(ifd, 33432));                                    // no InkSet on grayscale plates
        CHECK(tt::tagRational(ifd, 282) == 72.0 && tt::tagRational(ifd, 283) == 72.0);
        CHECK(tt::tagU(ifd, 274, 1) == 1 && tt::tagU(ifd, 284, 1) == 1);
        CHECK(!tt::hasTag(ifd, 338));                                      // no ExtraSamples (alpha)
        const std::uint32_t w = static_cast<std::uint32_t>(tt::tagU(ifd, 256)), h = static_cast<std::uint32_t>(tt::tagU(ifd, 257));
        if (!w0) { w0 = w; h0 = h; }
        CHECK(w == w0 && h == h0);
        TiffReadback rb;
        CHECK(readTiffBack(join(st.destination.folder, f), &rb, CancellationToken()).isOk());
        CHECK(rb.pages[0].description.rfind("Ink: ", 0) == 0 && rb.pages[0].description.size() > 5);
        CHECK(rb.pages[0].extraSamples == 0 && rb.pages[0].inkSet == 0);
    }
    CHECK(w0 == 200 && h0 == 200);
}

void testPolarityMatrix() {
    Sandbox sb("pol");
    const std::string pdf = makeInkFixture(sb, "ink.pdf");
    const Pt solidCyan = centre(10 + 5 * 12, 150, 10, 40);
    const Pt paper = {190.0, 190.0};
    int combo = 0;
    for (Photometric photo : {Photometric::MinIsBlack, Photometric::MinIsWhite}) {
        for (Polarity pol : {Polarity::Positive, Polarity::Negative}) {
            ++combo;
            const std::string sub = std::string(photo == Photometric::MinIsBlack ? "B" : "W") + (pol == Polarity::Positive ? "+" : "-");
            ExportSettings st = baseSettings(sb, pdf, "d" + std::to_string(combo));
            st.inks.mode = InkSelectionMode::Explicit;
            st.inks.explicitInks = {makeProcessInk(ProcessChannel::Cyan)};
            st.photometric = photo;
            st.polarity = pol;
            RunOut r = runExport(st);
            CHECK_MSG(r.completed(), sub + ": " + errText(r));
            CHECK(r.files.size() == 1 && r.files[0] == "job_C.tif");
            const Img& im = plate(join(st.destination.folder, "job_C.tif"));
            CHECK(im.ok && im.w == 200 && im.h == 200);
            if (!im.ok) continue;
            const int ink = im.px[(static_cast<size_t>(200 - static_cast<int>(solidCyan.y)) * 200 + static_cast<size_t>(solidCyan.x))];
            const int pap = im.px[(static_cast<size_t>(200 - static_cast<int>(paper.y)) * 200 + static_cast<size_t>(paper.x))];
            CHECK_MSG(ink == storedSampleForCoverage(255, photo, pol), sub + " ink byte");
            CHECK_MSG(pap == storedSampleForCoverage(0, photo, pol), sub + " paper byte");
            // photographic inversion is a real sample transform: ink and paper bytes are complements of each other
            CHECK(ink == 255 - pap);
        }
    }
}

void testMirrorPlates() {
    Sandbox sb("mirror");
    const std::string pdf = makeInkFixture(sb, "ink.pdf");
    ExportSettings ref = baseSettings(sb, pdf, "ref");
    ref.photometric = Photometric::MinIsWhite;
    RunOut rref = runExport(ref);
    CHECK_MSG(rref.completed(), errText(rref));
    for (int m = 1; m <= 3; ++m) {
        const bool fh = (m & 1) != 0, fv = (m & 2) != 0;
        ExportSettings st = baseSettings(sb, pdf, "m" + std::to_string(m));
        st.photometric = Photometric::MinIsWhite;
        st.mirror.horizontal = fh;
        st.mirror.vertical = fv;
        RunOut r = runExport(st);
        CHECK_MSG(r.completed(), errText(r));
        CHECK(r.files.size() == rref.files.size());
        for (const auto& f : rref.files) {
            const Img& a = plate(join(ref.destination.folder, f));
            const Img& b = plate(join(st.destination.folder, f));
            CHECK(a.ok && b.ok && a.w == b.w && a.h == b.h);
            if (!a.ok || !b.ok) continue;
            bool same = true;
            for (std::uint32_t y = 0; y < a.h && same; ++y)
                for (std::uint32_t x = 0; x < a.w; ++x) {
                    const std::uint32_t sx = fh ? a.w - 1 - x : x, sy = fv ? a.h - 1 - y : y;
                    if (b.px[(static_cast<size_t>(y) * b.w + x)] != a.px[(static_cast<size_t>(sy) * a.w + sx)]) { same = false; break; }
                }
            CHECK_MSG(same, f + " mirror mismatch m=" + std::to_string(m));
        }
    }

    // vertical mirror across band boundaries: the row order inside every band AND the band order must both reverse.
    // Diagnostic banding (37 rows, 5 rows overlap) splits the 200-row page into 6 bands; an implementation that only
    // mirrors a full-page raster cannot pass this. Flat fills make the banded render exact (checked pixel for pixel).
    {
        ExportSettings st = baseSettings(sb, pdf, "bandv");
        st.photometric = Photometric::MinIsWhite;
        st.mirror.vertical = true;
        RunOpts o;
        o.be.allowDiagnosticBanding = true;
        o.be.bandRowsOverride = 37;
        o.be.overlapRowsOverride = 5;
        RunOut r = runExport(st, o);
        CHECK_MSG(r.completed(), errText(r));
        CHECK(r.files.size() == rref.files.size());
        for (const auto& f : rref.files) {
            const Img& a = plate(join(ref.destination.folder, f));
            const Img& b = plate(join(st.destination.folder, f));
            CHECK(a.ok && b.ok && a.w == b.w && a.h == b.h);
            if (!a.ok || !b.ok || a.w != b.w || a.h != b.h) continue;
            bool same = true;
            for (std::uint32_t y = 0; y < a.h && same; ++y)
                for (std::uint32_t x = 0; x < a.w; ++x)
                    if (b.px[static_cast<size_t>(y) * b.w + x] != a.px[static_cast<size_t>(a.h - 1 - y) * a.w + x]) { same = false; break; }
            CHECK_MSG(same, f + " banded vertical mirror mismatch");
        }
    }
}

/** 1-bit plate mirroring: odd width (pad bits), both axes, G4. The 8-bit mirror test cannot see a missing horizontal
 *  mirror in the packed-bit path, so the binary plate is checked against the decoded 8-bit coverage with the same
 *  mirror mapping. */
void testMirror1Bit() {
    Sandbox sb("mir1b");
    const int W = 61, H = 17;
    const std::string pdf = makeStripeFixture(sb, "stripes.pdf", W, H);
    ExportSettings ref = baseSettings(sb, pdf, "ref");
    ref.photometric = Photometric::MinIsWhite;
    RunOut rref = runExport(ref);
    CHECK_MSG(rref.completed(), errText(rref));
    const Img& cov = plate(join(ref.destination.folder, "job_C.tif"));
    CHECK(cov.ok && cov.w == static_cast<std::uint32_t>(W) && cov.h == static_cast<std::uint32_t>(H));
    if (!cov.ok) return;
    for (int m = 1; m <= 3; ++m) {
        const bool fh = (m & 1) != 0, fv = (m & 2) != 0;
        ExportSettings st = baseSettings(sb, pdf, "m" + std::to_string(m));
        st.bitDepth = TiffBitDepth::Bits1;
        st.compression = TiffCompression::CcittG4;
        st.thresholdPercent = 50;
        st.photometric = Photometric::MinIsWhite;
        st.mirror.horizontal = fh;
        st.mirror.vertical = fv;
        RunOut r = runExport(st);
        CHECK_MSG(r.completed(), errText(r));
        const Img& bit = plate(join(st.destination.folder, "job_C.tif"));
        CHECK_MSG(bit.ok && bit.bps == 1 && bit.w == cov.w && bit.h == cov.h, "m" + std::to_string(m));
        if (!bit.ok) continue;
        std::uint64_t mism = 0, ink = 0;
        std::string first;
        for (std::uint32_t y = 0; y < static_cast<std::uint32_t>(H); ++y)
            for (std::uint32_t x = 0; x < static_cast<std::uint32_t>(W); ++x) {
                const std::uint32_t sx = fh ? static_cast<std::uint32_t>(W) - 1 - x : x;
                const std::uint32_t sy = fv ? static_cast<std::uint32_t>(H) - 1 - y : y;
                const std::uint8_t c = cov.px[static_cast<size_t>(sy) * W + sx];
                const bool wantInk = thresholdIsInk(c, 50);
                const std::uint8_t want = wantInk ? 1 : 0;  // MinIsWhite + Positive: bit 1 = ink
                const std::uint8_t got = bit.px[static_cast<size_t>(y) * W + x];
                if (wantInk) ++ink;
                if (got != want) {
                    ++mism;
                    if (first.size() < 24) first += " (" + std::to_string(x) + "," + std::to_string(y) + ")";
                }
            }
        CHECK_MSG(mism == 0, "mirror m=" + std::to_string(m) + ": " + std::to_string(mism) + " mismatches" + first);
        CHECK_MSG(ink > 0 && ink < static_cast<std::uint64_t>(W) * H, "mirror m=" + std::to_string(m) + ": blank or fully inked 1-bit plate");
    }
}

void testThreshold1Bit() {
    Sandbox sb("thr");
    const std::string pdf = makeInkFixture(sb, "ink.pdf");
    // 8-bit reference (MinIsWhite, Positive) -> coverage bytes; threshold them analytically
    ExportSettings ref = baseSettings(sb, pdf, "ref");
    ref.photometric = Photometric::MinIsWhite;
    RunOut rref = runExport(ref);
    CHECK_MSG(rref.completed(), errText(rref));
    for (int tc : {50, 20}) {
        for (TiffCompression tcomp : {TiffCompression::None, TiffCompression::CcittG4}) {
        ExportSettings st = baseSettings(sb, pdf, "t" + std::to_string(tc) + "_" + toString(tcomp));
        st.bitDepth = TiffBitDepth::Bits1;
        st.compression = tcomp;
        st.thresholdPercent = tc;
        st.photometric = Photometric::MinIsWhite;
        RunOut r = runExport(st);
        CHECK_MSG(r.completed(), errText(r));
        CHECK(r.files.size() == 9);
        for (const auto& f : rref.files) {
            const Img& cov = plate(join(ref.destination.folder, f));
            const Img& bit = plate(join(st.destination.folder, f));
            CHECK(bit.ok && bit.bps == 1 && bit.w == cov.w && bit.h == cov.h);
            if (!bit.ok) continue;
            tt::Tiff t = tt::parseTiff(tt::readFile(join(st.destination.folder, f)));
            CHECK(tt::tagU(t.ifds[0], 259, 0) == (tcomp == TiffCompression::CcittG4 ? 4u : 1u));  // G4 or None
            CHECK(tt::tagU(t.ifds[0], 258, 1) == 1);  // 1-bit
            std::uint64_t mism = 0;
            std::string first6;
            for (std::uint32_t y = 0; y < bit.h; ++y)
                for (std::uint32_t x = 0; x < bit.w; ++x) {
                    const std::uint8_t c = cov.px[(static_cast<size_t>(y) * cov.w + x)];
                    const bool want = static_cast<int>(c) * 100 >= tc * 255;
                    const unsigned got = (bit.px[(static_cast<size_t>(y) * bit.w + x)]);
                    if ((got != 0) != want) {
                        ++mism;
                        if (first6.size() < 6)
                            first6 += " (" + std::to_string(x) + "," + std::to_string(y) + ":cov" + std::to_string(c) + ",got" + std::to_string(got) + ")";
                    }
                }
            CHECK_MSG(mism == 0, std::string(toString(tcomp)) + " " + f + ": " + std::to_string(mism) + " threshold mismatches" + first6);
            // ImageDescription carries the threshold rule
            TiffReadback rb;
            CHECK(readTiffBack(join(st.destination.folder, f), &rb, CancellationToken()).isOk());
            CHECK(rb.pages[0].description.find("1-bit Threshold - Not Screened") != std::string::npos);
            CHECK(rb.pages[0].description.find(">= " + std::to_string(tc)) != std::string::npos);
            CHECK(rb.pages[0].fillOrder == (tcomp == TiffCompression::CcittG4 ? 2 : 1));
        }
        }
    }
    // negative 1-bit: logical complement of the positive decision
    {
        ExportSettings st = baseSettings(sb, pdf, "neg1");
        st.bitDepth = TiffBitDepth::Bits1;
        st.compression = TiffCompression::None;
        st.thresholdPercent = 50;
        st.photometric = Photometric::MinIsWhite;
        st.polarity = Polarity::Negative;
        st.inks.mode = InkSelectionMode::Explicit;
        st.inks.explicitInks = {makeProcessInk(ProcessChannel::Cyan)};
        RunOut r = runExport(st);
        CHECK_MSG(r.completed(), errText(r));
        const Img& cov = plate(join(ref.destination.folder, "job_C.tif"));
        const Img& bit = plate(join(st.destination.folder, "job_C.tif"));
        CHECK(bit.ok && bit.bps == 1);
        bool ok = bit.ok;
        for (std::uint32_t y = 0; y < bit.h && ok; ++y)
            for (std::uint32_t x = 0; x < bit.w; ++x) {
                const std::uint8_t c = cov.px[(static_cast<size_t>(y) * cov.w + x)];
                const bool want = (255 - c) * 100 >= 50 * 255;  // negation BEFORE the threshold
                if ((bit.px[(static_cast<size_t>(y) * bit.w + x)] != 0) != want) { ok = false; break; }
            }
        CHECK(ok);
    }
    // threshold boundary: coverage 127 is NOT ink at 50% (127*100 < 25500), 128 IS
    CHECK(!thresholdIsInk(127, 50) && thresholdIsInk(128, 50));
    CHECK(thresholdBoundary(50) == 128 && thresholdBoundary(100) == 255 && thresholdBoundary(1) == 3);
}

/** Asymmetric, nonuniform 1-bit rows: every stripe has its own coverage and the first pixel is ink. The binary
 *  plate is compared with the decoded 8-bit coverage pixel by pixel (not by hash), so a reader that repeats the
 *  first pixel's coverage across a row, or that ignores the per-x component stride, cannot pass. */
void test1BitRowIndexing() {
    Sandbox sb("row1b");
    const int W = 61, H = 17;
    const std::string pdf = makeStripeFixture(sb, "stripes.pdf", W, H);
    ExportSettings ref = baseSettings(sb, pdf, "ref");
    ref.photometric = Photometric::MinIsWhite;
    RunOut rref = runExport(ref);
    CHECK_MSG(rref.completed(), errText(rref));
    const Img& cov = plate(join(ref.destination.folder, "job_C.tif"));
    CHECK(cov.ok && cov.w == static_cast<std::uint32_t>(W) && cov.h == static_cast<std::uint32_t>(H));
    if (!cov.ok) return;
    // the fixture really is nonuniform and its first pixel is solid: repeating it across the row would be visible
    int changes = 0, sameAsFirst = 0;
    for (int x = 0; x < W; ++x) {
        sameAsFirst += cov.px[static_cast<size_t>(x)] == cov.px[0];
        if (x) changes += cov.px[static_cast<size_t>(x)] != cov.px[static_cast<size_t>(x - 1)];
    }
    CHECK_MSG(cov.px[0] == 255, "first stripe is not solid: " + std::to_string(cov.px[0]));
    CHECK_MSG(changes >= 10, "stripe fixture is not nonuniform: " + std::to_string(changes) + " transitions");
    CHECK_MSG(sameAsFirst < W, "the whole row equals its first pixel; the fixture could not detect repetition");

    for (int tc : {50, 20}) {
        for (Photometric photo : {Photometric::MinIsWhite, Photometric::MinIsBlack}) {
            for (TiffCompression comp : {TiffCompression::CcittG4, TiffCompression::None}) {
                std::ostringstream sub;
                sub << "t" << tc << "_p" << static_cast<int>(photo) << "_" << toString(comp);
                ExportSettings st = baseSettings(sb, pdf, sub.str());
                st.bitDepth = TiffBitDepth::Bits1;
                st.compression = comp;
                st.thresholdPercent = tc;
                st.photometric = photo;
                RunOut r = runExport(st);
                CHECK_MSG(r.completed(), sub.str() + ": " + errText(r));
                const Img& bit = plate(join(st.destination.folder, "job_C.tif"));
                CHECK_MSG(bit.ok && bit.bps == 1 && bit.w == cov.w && bit.h == cov.h, sub.str());
                if (!bit.ok) continue;
                std::uint64_t mism = 0, ink = 0;
                std::string first;
                for (std::uint32_t y = 0; y < static_cast<std::uint32_t>(H); ++y)
                    for (std::uint32_t x = 0; x < static_cast<std::uint32_t>(W); ++x) {
                        const std::uint8_t c = cov.px[static_cast<size_t>(y) * W + x];
                        const bool wantInk = thresholdIsInk(c, tc);
                        const std::uint8_t want = storedBitForInk(wantInk, photo);
                        const std::uint8_t got = bit.px[static_cast<size_t>(y) * W + x];
                        if (wantInk) ++ink;
                        if (got != want) {
                            ++mism;
                            if (first.size() < 30) first += " (" + std::to_string(x) + "," + std::to_string(y) + ":cov" + std::to_string(c) + ",got" + std::to_string(got) + ")";
                        }
                    }
                CHECK_MSG(mism == 0, sub.str() + ": " + std::to_string(mism) + " mismatches" + first);
                CHECK_MSG(ink > 0 && ink < static_cast<std::uint64_t>(W) * H,
                          sub.str() + ": " + std::to_string(ink) + " ink pixels of " + std::to_string(W * H) + " (blank or fully inked)");
                // first-pixel repetition would make every pixel of the row the same; this row must contain both states
                bool sawInk = false, sawPaper = false;
                for (std::uint32_t x = 0; x < static_cast<std::uint32_t>(W); ++x) {
                    const bool inkPx = thresholdIsInk(cov.px[static_cast<size_t>(x)], tc);
                    sawInk = sawInk || inkPx;
                    sawPaper = sawPaper || !inkPx;
                }
                CHECK_MSG(sawInk && sawPaper, sub.str() + ": the stripe row is uniform; repetition would be undetectable");
            }
        }
    }
}

void testBanded1BitRefused() {
    Sandbox sb("b1ref");
    const std::string pdf = makeInkFixture(sb, "ink.pdf");
    // explicit VerifiedBanded (production-selectable strategy): 1-bit output refuses because binary pixels have no
    // band tolerance; the same settings in 8-bit proceed (flat fills and solid spots are in the verified envelope)
    ExportSettings st = baseSettings(sb, pdf);
    st.bitDepth = TiffBitDepth::Bits1;
    st.compression = TiffCompression::CcittG4;
    st.renderStrategy = RenderStrategy::VerifiedBanded;
    RunOut r = runExport(st);
    CHECK(r.res.terminal == ExportState::Failed);
    CHECK_MSG(hasIssue(r.res.issues, "plan.banded_one_bit"), "expected plan.banded_one_bit");
    CHECK(listTifs(st.destination.folder).empty());
    CHECK(r.res.cleanupComplete);
    ExportSettings st8 = baseSettings(sb, pdf);
    st8.renderStrategy = RenderStrategy::VerifiedBanded;
    RunOut r8 = runExport(st8);
    CHECK_MSG(r8.completed(), errText(r8));
    CHECK(r8.files.size() == 9);
}

void testAbsentInkPolicies() {
    Sandbox sb("absent");
    tt::MiniPdf pdf;
    std::string cs = "/ColorSpace << /CS0 " + tt::sepCs("PANTONE 485 C", "0 0.91 0.76 0") + " >> ";
    pdf.page(rectCmyk(10, 10, 180, 180, 0.2, 0, 0, 0) + rectSpot("CS0", 20, 20, 60, 60, 1.0), cs);  // page 1: spot
    pdf.page(rectCmyk(10, 10, 180, 180, 0, 0.4, 0, 0), "");                                          // page 2: CS0 not declared at all
    pdf.page(rectSpot("CS0", 30, 30, 100, 100, 0.3), cs);                                            // page 3: spot
    const std::string path = writePdf(sb, "absent.pdf", pdf);

    {  // FilePerInk (multi-page per ink): page correspondence preserved with blank pages
        ExportSettings st = baseSettings(sb, path, "blank");
        st.photometric = Photometric::MinIsWhite;
        RunOut r = runExport(st);
        CHECK_MSG(r.completed(), errText(r));
    const Img& p1 = plate(join(st.destination.folder, "job_PANTONE 485 C.tif"));
    const Img& p2 = plate(join(st.destination.folder, "job_PANTONE 485 C.tif"), 1);
    const Img& p3 = plate(join(st.destination.folder, "job_PANTONE 485 C.tif"), 2);
    CHECK(p1.ok && p2.ok && p3.ok);
    const auto at = [](const Img& im, std::uint32_t x, std::uint32_t y) { return im.px[(static_cast<size_t>(y) * im.w + x)]; };
    CHECK(at(p1, 50, 150) == 255);  // page 1 solid spot at 50,50 pt
    CHECK(at(p2, 50, 150) == 0);    // blank plate page
    CHECK(std::abs(static_cast<int>(at(p3, 80, 120)) - 77) <= 2);  // page 3 tint 0.3 -> 30% plate coverage
    // multi-page tags
        tt::Tiff t = tt::parseTiff(tt::readFile(join(st.destination.folder, "job_PANTONE 485 C.tif")));
        CHECK(t.ifds.size() == 3);
        for (size_t i = 0; i < 3; ++i) {
            auto it = t.ifds[i].tags.find(297);  // PageNumber
            CHECK(it != t.ifds[i].tags.end());
            if (it != t.ifds[i].tags.end() && it->second.values.size() >= 2) {
                CHECK(it->second.values[0] == i && it->second.values[1] == 3);
            }
        }
    }
    {  // FilePerInkPerPage + SkipAbsentPlates: pages without the ink get no plate file at all
        ExportSettings st = baseSettings(sb, path, "skip");
        st.layout = TiffLayout::FilePerInkPerPage;
        st.missingInk = MissingInkPolicy::SkipAbsentPlates;
        st.photometric = Photometric::MinIsWhite;
        RunOut r = runExport(st);
        CHECK_MSG(r.completed(), errText(r));
        // per page: C M Y K always; P485 only on pages 1 and 3
        CHECK(std::find(r.files.begin(), r.files.end(), "job_p001_PANTONE 485 C.tif") != r.files.end());
        CHECK(std::find(r.files.begin(), r.files.end(), "job_p002_PANTONE 485 C.tif") == r.files.end());
        CHECK(std::find(r.files.begin(), r.files.end(), "job_p003_PANTONE 485 C.tif") != r.files.end());
        CHECK(std::find(r.files.begin(), r.files.end(), "job_p002_K.tif") != r.files.end());
        CHECK(r.files.size() == 4 * 3 + 2);
        // manifest records the skip (absent plates are listed per page through ink presence, and every published
        // file is listed with its page numbers)
        const std::string mf = manifestText(st);
        CHECK(jsonContains(mf, "job_p001_PANTONE 485 C.tif"));
        CHECK(!jsonContains(mf, "job_p002_PANTONE 485 C.tif"));
    }
}

/** A declared ink whose preview measurement is zero is still a declared plate: presence is decided by the page's
 *  separation metadata, never by the reduced-resolution coverage preview. It must be written (blank) instead of being
 *  dropped, while an ink that is genuinely not declared is still absent and may be skipped. */
void testDeclaredZeroCoverage() {
    Sandbox sb("declzero");
    tt::MiniPdf pdf;
    const std::string cs = "/ColorSpace << /CS0 " + tt::sepCs("PANTONE 485 C", "0 0.91 0.76 0") + " >> ";
    pdf.page(rectCmyk(10, 10, 180, 180, 0.2, 0, 0, 0), cs);  // CS0 declared in Resources, never painted
    pdf.page(rectCmyk(10, 10, 180, 180, 0, 0.4, 0, 0), "");  // CS0 not declared at all
    const std::string path = writePdf(sb, "declzero.pdf", pdf);
    ExportSettings st = baseSettings(sb, path);
    st.layout = TiffLayout::FilePerInkPerPage;
    st.missingInk = MissingInkPolicy::SkipAbsentPlates;
    st.photometric = Photometric::MinIsWhite;
    RunOut r = runExport(st);
    CHECK_MSG(r.completed(), errText(r));
    CHECK_MSG(std::find(r.files.begin(), r.files.end(), "job_p001_PANTONE 485 C.tif") != r.files.end(),
              "a declared plate must be written even when its measured coverage is zero");
    CHECK_MSG(std::find(r.files.begin(), r.files.end(), "job_p002_PANTONE 485 C.tif") == r.files.end(),
              "an undeclared plate is legitimately skipped");
    const Img& p1 = plate(join(st.destination.folder, "job_p001_PANTONE 485 C.tif"));
    CHECK(p1.ok && p1.w == 200 && p1.h == 200);
    bool allZero = p1.ok;
    for (std::uint8_t v : p1.px) if (v) allZero = false;
    CHECK_MSG(allZero, "the declared-but-unpainted plate must be blank, not dropped");
    const std::string mf = manifestText(st);
    CHECK_MSG(jsonContains(mf, "p1:PresentZeroCoverage"), "declared zero coverage must be reported as PresentZeroCoverage");
    CHECK_MSG(jsonContains(mf, "preliminary reduced-resolution measurement"),
              "manifest must state that zero coverage is preliminary, not export-resolution proof");
    CHECK_MSG(jsonContains(mf, "p2:Absent"), "an undeclared ink must be reported as Absent");
}

/** Coverage is a property of the ink on the page, not of the selection: exporting one ink alone must produce exactly
 *  the plate it has in a larger selection. The comparison is sample-for-sample (8-bit and 1-bit) and the plates are
 *  also asserted to be nonblank, so "both empty" or a hash-only check cannot pass. */
void testSelectionInvariance() {
    Sandbox sb("selinv");
    const std::string pdf = makeInkFixture(sb, "ink.pdf");
    auto sel = [](std::initializer_list<ProcessChannel> chans, const std::string& spot) {
        InkSelection s;
        s.mode = InkSelectionMode::Explicit;
        for (ProcessChannel c : chans) s.explicitInks.push_back(makeProcessInk(c));
        if (!spot.empty()) s.explicitInks.push_back(makeSpotInk(spot));
        return s;
    };
    auto samePlate = [](const std::string& all, const std::string& smaller, const std::string& tag) {
        const Img& a = plate(all);
        const Img& b = plate(smaller);
        CHECK_MSG(a.ok && b.ok && a.w == b.w && a.h == b.h && a.bps == b.bps && a.px.size() == b.px.size(), tag);
        if (!a.ok || !b.ok || a.px.size() != b.px.size() || a.bps != b.bps) return;
        std::uint64_t diff = 0, nonzero = 0;
        for (size_t i = 0; i < a.px.size(); ++i) { diff += a.px[i] != b.px[i]; nonzero += a.px[i] != 0; }
        CHECK_MSG(diff == 0, tag + ": " + std::to_string(diff) + " samples differ from the larger selection");
        CHECK_MSG(nonzero > 0, tag + ": plate is blank; invariance would be vacuous");
    };

    // ---- 8-bit coverage ---------------------------------------------------------------------------------------------
    ExportSettings all8 = baseSettings(sb, pdf, "all8");
    all8.photometric = Photometric::MinIsWhite;
    RunOut rall8 = runExport(all8);
    CHECK_MSG(rall8.completed(), errText(rall8));

    ExportSettings c8 = baseSettings(sb, pdf, "c8");
    c8.photometric = Photometric::MinIsWhite;
    c8.inks = sel({ProcessChannel::Cyan}, "");
    RunOut rc8 = runExport(c8);
    CHECK_MSG(rc8.completed(), errText(rc8));
    CHECK(rc8.files.size() == 1 && rc8.files[0] == "job_C.tif");
    samePlate(join(all8.destination.folder, "job_C.tif"), join(c8.destination.folder, "job_C.tif"), "Cyan solo vs all inks");

    ExportSettings s8 = baseSettings(sb, pdf, "s8");
    s8.photometric = Photometric::MinIsWhite;
    s8.inks = sel({}, "PANTONE 485 C");
    RunOut rs8 = runExport(s8);
    CHECK_MSG(rs8.completed(), errText(rs8));
    CHECK(rs8.files.size() == 1);
    samePlate(join(all8.destination.folder, "job_PANTONE 485 C.tif"), join(s8.destination.folder, "job_PANTONE 485 C.tif"),
              "PANTONE 485 C solo vs all inks");
    // the solo plate itself carries the authoritative values (calculated from the exported samples at export resolution)
    CHECK(sampleAt(s8.destination.folder, "job_PANTONE 485 C.tif", centre(95, 105, 40, 40)) == 255);
    CHECK(std::abs(sampleAt(s8.destination.folder, "job_PANTONE 485 C.tif", centre(95, 60, 40, 40)) - 128) <= 2);
    CHECK(std::abs(sampleAt(c8.destination.folder, "job_C.tif", centre(10 + 3 * 12, 150, 10, 40)) - 153) <= 2);

    ExportSettings p8 = baseSettings(sb, pdf, "p8");
    p8.photometric = Photometric::MinIsWhite;
    p8.inks = sel({ProcessChannel::Cyan, ProcessChannel::Magenta}, "PANTONE 485 C");
    RunOut rp8 = runExport(p8);
    CHECK_MSG(rp8.completed(), errText(rp8));
    samePlate(join(all8.destination.folder, "job_C.tif"), join(p8.destination.folder, "job_C.tif"), "Cyan in a 3-ink selection");
    samePlate(join(all8.destination.folder, "job_PANTONE 485 C.tif"), join(p8.destination.folder, "job_PANTONE 485 C.tif"),
              "PANTONE 485 C in a 3-ink selection");

    // ---- 1-bit threshold --------------------------------------------------------------------------------------------
    auto oneBitSettings = [&](const std::string& sub, const InkSelection& s) {
        ExportSettings st = baseSettings(sb, pdf, sub);
        st.bitDepth = TiffBitDepth::Bits1;
        st.compression = TiffCompression::CcittG4;
        st.thresholdPercent = 50;
        st.photometric = Photometric::MinIsWhite;
        st.inks = s;
        return st;
    };
    ExportSettings all1 = oneBitSettings("all1", InkSelection{});
    all1.inks.mode = InkSelectionMode::AllInks;
    RunOut rall1 = runExport(all1);
    CHECK_MSG(rall1.completed(), errText(rall1));
    ExportSettings c1 = oneBitSettings("c1", sel({ProcessChannel::Cyan}, ""));
    RunOut rc1 = runExport(c1);
    CHECK_MSG(rc1.completed(), errText(rc1));
    samePlate(join(all1.destination.folder, "job_C.tif"), join(c1.destination.folder, "job_C.tif"), "1-bit Cyan solo vs all inks");
    ExportSettings s1 = oneBitSettings("s1", sel({}, "PANTONE 485 C"));
    RunOut rs1 = runExport(s1);
    CHECK_MSG(rs1.completed(), errText(rs1));
    samePlate(join(all1.destination.folder, "job_PANTONE 485 C.tif"), join(s1.destination.folder, "job_PANTONE 485 C.tif"),
              "1-bit PANTONE 485 C solo vs all inks");
}

void testMultiPageOrdering() {
    Sandbox sb("mpage");
    tt::MiniPdf pdf;
    std::string cs = "/ColorSpace << /CS0 " + tt::sepCs("PANTONE 485 C", "0 0.91 0.76 0") + " >> ";
    pdf.page(rectSpot("CS0", 10, 10, 30, 30, 1.0), cs, "/MediaBox [0 0 120 80]");
    pdf.page(rectSpot("CS0", 60, 40, 30, 30, 1.0), cs, "/MediaBox [0 0 140 100]");
    pdf.page(rectSpot("CS0", 10, 10, 20, 20, 0.6), cs, "/MediaBox [0 0 100 60]");
    const std::string path = writePdf(sb, "mpage.pdf", pdf);
    ExportSettings st = baseSettings(sb, path, "mp");
    st.photometric = Photometric::MinIsWhite;
    st.inks.mode = InkSelectionMode::SpotsOnly;
    RunOut r = runExport(st);
    CHECK_MSG(r.completed(), errText(r));
    CHECK(r.files.size() == 1);
    tt::Tiff t = tt::parseTiff(tt::readFile(join(st.destination.folder, r.files[0])));
    CHECK(t.ifds.size() == 3);
    CHECK(tt::tagU(t.ifds[0], 256, 0) == 120 && tt::tagU(t.ifds[0], 257, 0) == 80);
    CHECK(tt::tagU(t.ifds[1], 256, 0) == 140 && tt::tagU(t.ifds[1], 257, 0) == 100);
    CHECK(tt::tagU(t.ifds[2], 256, 0) == 100 && tt::tagU(t.ifds[2], 257, 0) == 60);
    const Img& p0 = plate(join(st.destination.folder, r.files[0]));
    const Img& p1 = plate(join(st.destination.folder, r.files[0]), 1);
    const Img& p2 = plate(join(st.destination.folder, r.files[0]), 2);
    const auto at = [](const Img& im, std::uint32_t x, std::uint32_t y) { return im.px[(static_cast<size_t>(y) * im.w + x)]; };
    CHECK(at(p0, 25, 55) == 255);  // page 1 patch centre: solid tint 1.0
    CHECK(at(p1, 75, 45) == 255);  // page 2 patch centre: solid tint 1.0
    CHECK(std::abs(static_cast<int>(at(p2, 20, 40)) - 153) <= 2);  // page 3 tint 0.6 -> 60% plate coverage
}

void testRefusalGates() {
    Sandbox sb("refuse");
    // (a) a Separation declared ONLY inside a tiling pattern's resources: MuPDF's page separation list misses it and
    // folds it into the process plates -> plate export refuses instead of silently wrong output
    {
        tt::MiniPdf pdf;
        const std::string cs0 = tt::sepCs("HiddenSpot", "0 1 0 0");
        int pat = pdf.stream(
            "/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 20 20] /XStep 20 /YStep 20 /Resources << /ColorSpace << /CS0 " + cs0 + " >> >>",
            "/CS0 cs 1 scn 0 0 20 20 re f");
        pdf.page("/Pat cs /P1 scn 0 0 200 200 re f", "/Pattern << /P1 " + std::to_string(pat) + " 0 R >> /ColorSpace << /Pat [/Pattern] >>");
        const std::string path = writePdf(sb, "folded_pattern.pdf", pdf);
        ExportSettings st = baseSettings(sb, path);
        RunOut r = runExport(st);
        CHECK_MSG(r.res.terminal == ExportState::Failed, "folded pattern colorant must refuse");
        CHECK_MSG(hasIssue(r.res.issues, "ink.folded_by_renderer"), r.res.error.code + ": " + r.res.error.message);
        CHECK(listTifs(st.destination.folder).empty());
    }
    // (b) same through an annotation appearance stream
    {
        tt::MiniPdf pdf;
        const std::string cs0 = tt::sepCs("AnnotSpot", "0 0 1 0");
        int ap = pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 40 40] /Resources << /ColorSpace << /CS0 " + cs0 + " >> >>",
                            "/CS0 cs 1 scn 4 4 32 32 re f");
        int annot = pdf.add("<< /Type /Annot /Subtype /Square /Rect [10 10 50 50] /AP << /N " + std::to_string(ap) + " 0 R >> /F 4 >>");
        pdf.page("0 0 0 0 k", "", "/MediaBox [0 0 200 200]", "/Annots [" + std::to_string(annot) + " 0 R]");
        const std::string path = writePdf(sb, "folded_annot.pdf", pdf);
        ExportSettings st = baseSettings(sb, path);
        RunOut r = runExport(st);
        CHECK_MSG(r.res.terminal == ExportState::Failed, "annotation colorant must refuse: " + r.res.error.code + " " + r.res.error.message);
        CHECK_MSG(hasIssue(r.res.issues, "ink.folded_by_renderer"), r.res.error.code + ": " + r.res.error.message);
    }
    // (c) damaged page: MuPDF content errors during the measurement pass refuse the export before writing
    {
        tt::MiniPdf pdf;
        int im = pdf.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode", std::string(60, '\x07'));
        pdf.page("q 100 0 0 100 10 10 cm /I1 Do Q\n" + rectCmyk(150, 150, 30, 30, 0, 0, 0, 1), "/XObject << /I1 " + std::to_string(im) + " 0 R >>");
        const std::string path = writePdf(sb, "damaged.pdf", pdf);
        ExportSettings st = baseSettings(sb, path);
        RunOut r = runExport(st);
        CHECK_MSG(r.res.terminal == ExportState::Failed, "damaged content must refuse");
        CHECK_MSG(r.res.error.code == "backend.render.content_errors" || r.res.error.code == "backend.ink.measurement_errors", r.res.error.code);
        CHECK(listTifs(st.destination.folder).empty());
        CHECK(r.res.cleanupComplete);
    }
}

void testConflictingAlternate() {
    Sandbox sb("confl");
    tt::MiniPdf pdf;
    const std::string csA = tt::sepCs("DupName", "0 0 0 0");      // white alternate
    const std::string csB = tt::sepCs("DupName", "0 0 0 1");      // black alternate
    pdf.page(rectSpot("CS0", 10, 10, 50, 50, 1.0), "/ColorSpace << /CS0 " + csA + " >> ");
    pdf.page(rectSpot("CS0", 10, 10, 50, 50, 1.0), "/ColorSpace << /CS0 " + csB + " >> ");
    const std::string path = writePdf(sb, "confl.pdf", pdf);
    ExportSettings st = baseSettings(sb, path, "run");
    st.photometric = Photometric::MinIsWhite;
    st.inks.mode = InkSelectionMode::SpotsOnly;
    RunOut r = runExport(st);
    CHECK_MSG(r.completed(), errText(r));  // plate coverage stays exact: the tint VALUE travels with each definition
    CHECK_MSG(hasIssue(r.res.issues, "ink.conflicting_alternate"), "expected ink.conflicting_alternate");
    // In plate mode the spot is rendered as its own plane on both pages, so the plate is solid regardless of which
    // alternate definition each page carries (the alternate is composite-only and never touches the plate).
    const Img& page1 = plate(join(st.destination.folder, "job_DupName.tif"), 0);
    const Img& page2 = plate(join(st.destination.folder, "job_DupName.tif"), 1);
    CHECK(page1.ok && page2.ok && page1.w == 200 && page2.w == 200);
    if (page1.ok && page2.ok) {
        const auto at = [](const Img& im, std::uint32_t x, std::uint32_t y) { return im.px[(static_cast<size_t>(y) * im.w + x)]; };
        CHECK(at(page1, 35, 165) == 255);
        CHECK(at(page2, 35, 165) == 255);
        CHECK(at(page1, 180, 20) == 0);  // paper
    }

    // (b) same name, two tint-transform streams with IDENTICAL dictionaries (same /Length) but different decoded
    // programs. The conflict can only be found by hashing the stream BYTES. A resolved stream object answers
    // pdf_is_stream == false, so appendKey must test the document-bound reference BEFORE resolving (otherwise the
    // dictionary hash is identical and the conflict goes unreported).
    {
        tt::MiniPdf pdf;
        const int fnA = pdf.stream("/FunctionType 4 /Domain [0 1] /Range [0 1 0 1 0 1 0 1]", "{ pop 0 0 0 0 }");
        const int fnB = pdf.stream("/FunctionType 4 /Domain [0 1] /Range [0 1 0 1 0 1 0 1]", "{ pop 0 0 0 1 }");
        const std::string csA = "[/Separation /DupStream /DeviceCMYK " + std::to_string(fnA) + " 0 R]";
        const std::string csB = "[/Separation /DupStream /DeviceCMYK " + std::to_string(fnB) + " 0 R]";
        pdf.page(rectSpot("CS0", 10, 10, 50, 50, 1.0), "/ColorSpace << /CS0 " + csA + " >> ");
        pdf.page(rectSpot("CS0", 10, 10, 50, 50, 1.0), "/ColorSpace << /CS0 " + csB + " >> ");
        const std::string path = writePdf(sb, "confl_stream.pdf", pdf);
        ExportSettings st = baseSettings(sb, path, "stream");
        st.photometric = Photometric::MinIsWhite;
        st.inks.mode = InkSelectionMode::SpotsOnly;
        RunOut r = runExport(st);
        CHECK_MSG(r.completed(), errText(r));
        CHECK_MSG(hasIssue(r.res.issues, "ink.conflicting_alternate"),
                  "stream tint transforms with different bytes must be reported as different definitions");
    }
}

void testUnicodeNaming() {
    Sandbox sb("uni");
    tt::MiniPdf pdf;
    // a name with invalid filename characters and a reserved device name; the PDF name escapes # and every
    // non-regular character (so '<', '/', '>' become #3C, #2F, #3E in the PDF name but stay literal in the ink name)
    auto pdfName = [](const std::string& n) {
        std::string o;
        for (unsigned char c : n)
            if ((c >= '!' && c <= '~' && c != '#' && c != '(' && c != ')' && c != '<' && c != '>' && c != '/' && c != '[' && c != ']'))
                o.push_back(static_cast<char>(c));
            else {
                static const char* hex = "0123456789ABCDEF";
                o.push_back('#');
                o.push_back(hex[c >> 4]);
                o.push_back(hex[c & 15]);
            }
        return o;
    };
    const std::string cs = "/ColorSpace << /CS0 [/Separation /" + pdfName("Überlacquer <A/B>") + " /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0 1 0] /N 1 >>]" +
                           " /CS1 [/Separation /" + pdfName("CON") + " /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0 0 0] /N 1 >>] >>";
    pdf.page(rectSpot("CS0", 10, 10, 60, 60, 1.0) + rectSpot("CS1", 100, 10, 60, 60, 1.0), cs);
    const std::string path = writePdf(sb, "uni.pdf", pdf);
    ExportSettings st = baseSettings(sb, path, "run");
    st.photometric = Photometric::MinIsWhite;
    st.inks.mode = InkSelectionMode::SpotsOnly;
    RunOut r = runExport(st);
    CHECK_MSG(r.completed(), errText(r));
    CHECK(std::find(r.files.begin(), r.files.end(), "job_Überlacquer _A_B_.tif") != r.files.end());  // valid Unicode kept; <,/,> -> _
    CHECK(std::find(r.files.begin(), r.files.end(), "job__CON.tif") != r.files.end());               // reserved name prefixed
    // the EXACT original names survive in ImageDescription and the manifest
    for (const auto& f : r.files) {
        TiffReadback rb;
        CHECK(readTiffBack(join(st.destination.folder, f), &rb, CancellationToken()).isOk());
        CHECK(rb.pages[0].description.rfind("Ink: ", 0) == 0);
    }
    const std::string mf = manifestText(st);
    CHECK(jsonContains(mf, "Überlacquer <A/B>"));
    CHECK(jsonContains(mf, "CON"));
}

void testTransactionAndCancellation() {
    Sandbox sb("tx");
    const std::string pdf = makeInkFixture(sb, "ink.pdf");

    // simulated write failure after the first strips were encoded: nothing published, cleanup complete, no manifest
    {
        ExportSettings st = baseSettings(sb, pdf, "fail");
        RunOpts o;
        o.be.writeFaults.failWrite = [](std::uint64_t written, std::size_t) { return written > 400; };
        RunOut r = runExport(st, o);
        CHECK_MSG(r.res.terminal == ExportState::Failed, errText(r));
        CHECK(listAll(st.destination.folder).empty());
        CHECK(r.res.cleanupComplete);
    }
    // existing destination collision: clean failure, the existing file is untouched
    {
        ExportSettings st = baseSettings(sb, pdf, "collide");
        st.inks.mode = InkSelectionMode::Explicit;
        st.inks.explicitInks = {makeProcessInk(ProcessChannel::Cyan)};
        writeAll(join(st.destination.folder, "job_C.tif"), "PRECIOUS");
        RunOut r = runExport(st);
        CHECK(r.res.terminal == ExportState::Failed);
        CHECK(r.res.error.code == "tx.exists");
        CHECK(fileSha(join(st.destination.folder, "job_C.tif")) == Sha256::hashHex("PRECIOUS", 8));
    }
    // cancellation during the batch (after the first band was written): no published files, clean temp, no manifest
    {
        ExportSettings st = baseSettings(sb, pdf, "cancel");
        RunOpts o;
        ExportJob* jp = nullptr;
        o.onJob = [&](ExportJob& j) { jp = &j; };
        o.be.afterBand = [&jp](int, int, int) { if (jp) jp->cancel(); };  // capture by reference: onJob runs first
        RunOut r = runExport(st, o);
        CHECK_MSG(r.res.terminal == ExportState::Cancelled, std::string(toString(r.res.terminal)) + " " + errText(r));
        CHECK(listAll(st.destination.folder).empty());
        CHECK(r.res.cleanupComplete);
    }
}

void testEngineEquivalence() {
    Sandbox sb("eng");
    const std::string pdf = makeInkFixture(sb, "ink.pdf");
    // viewer separation engine at width 200 px == export at 72 dpi on the 200 pt page
    PdfSeparationEngine eng;
    std::string e;
    CHECK_MSG(eng.loadDocument(pdf, &e), e);
    PageSeparation sep;
    CHECK_MSG(eng.extractPage(0, 200, &sep, &e), e);
    CHECK(sep.widthPx == 200 && sep.heightPx == 200);
    ExportSettings st = baseSettings(sb, pdf, "run");
    st.photometric = Photometric::MinIsWhite;  // stored byte == coverage == engine plane byte
    RunOut r = runExport(st);
    CHECK_MSG(r.completed(), errText(r));
    // map export plates to engine planes: process by ink kind (the engine names only spots), spots by exact name
    std::map<std::string, size_t> engIdx;
    for (size_t i = 0; i < sep.planes.size(); ++i) {
        if (!sep.planes[i].name.empty()) engIdx[sep.planes[i].name] = i;
        else if (sep.planes[i].kind == kInkCyan) engIdx["Cyan"] = i;
        else if (sep.planes[i].kind == kInkMagenta) engIdx["Magenta"] = i;
        else if (sep.planes[i].kind == kInkYellow) engIdx["Yellow"] = i;
        else if (sep.planes[i].kind == kInkBlack) engIdx["Black"] = i;
    }
    for (const auto& f : r.files) {
        TiffReadback rb;
        CHECK(readTiffBack(join(st.destination.folder, f), &rb, CancellationToken()).isOk());
        const std::string desc = rb.pages[0].description;
        const size_t bar = desc.find(" | ");
        CHECK_MSG(desc.rfind("Ink: ", 0) == 0 && bar != std::string::npos, desc);
        const std::string ink = bar == std::string::npos ? desc.substr(5) : desc.substr(5, bar - 5);
        CHECK_MSG(engIdx.count(ink) != 0, ink);
        if (!engIdx.count(ink)) continue;
        const Img& im = plate(join(st.destination.folder, f));
        CHECK(im.ok);
        if (!im.ok) continue;
        const std::vector<std::uint8_t>& ref = sep.planes[engIdx[ink]].pixels;
        CHECK_MSG(ref.size() == im.px.size(), f + " size");
        if (ref.size() != im.px.size()) continue;
        int diffs = 0, maxd = 0;
        for (size_t i = 0; i < ref.size(); ++i) {
            const int d = std::abs(static_cast<int>(ref[i]) - static_cast<int>(im.px[i]));
            if (d) { ++diffs; maxd = std::max(maxd, d); }
        }
        CHECK_MSG(maxd == 0, f + ": max diff " + std::to_string(maxd) + " over " + std::to_string(diffs) + " px");
    }
}

}  // namespace (test 2)

// =================================================================================================================== main
int main() {
    try {
        testWriter1BitMatrix();
        testPlateCoverage();
        testPolarityMatrix();
        testMirrorPlates();
        testMirror1Bit();
        testThreshold1Bit();
        test1BitRowIndexing();
        testBanded1BitRefused();
        testAbsentInkPolicies();
        testDeclaredZeroCoverage();
        testSelectionInvariance();
        testMultiPageOrdering();
        testRefusalGates();
        testConflictingAlternate();
        testUnicodeNaming();
        testTransactionAndCancellation();
        testEngineEquivalence();
        return finishTest("tiff_separation_export_test");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "UNHANDLED EXCEPTION: %s\n", e.what());
        return 2;
    } catch (...) {
        std::fprintf(stderr, "UNHANDLED UNKNOWN EXCEPTION\n");
        return 2;
    }
}
