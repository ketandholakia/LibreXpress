// QR-5: TIFF Export Correctness and Production Safety Regression Suite
// Covers H12 (missing 1-bit plate polarity), M1 (Gray+1-bit capability), M2 (G4 FillOrder 1),
// M3 (FullPage cooperative cancellation), M4 (technical spot-ink composite warnings & ack),
// and QR-4A fail-closed visibility preservation.

#include "Cancellation.h"
#include "export/ExportFileOps.h"
#include "export/ExportInterfaces.h"
#include "export/ExportJob.h"
#include "export/ExportOutputTransaction.h"
#include "export/ExportPlanner.h"
#include "export/ExportRasterizer.h"
#include "export/ExportSource.h"
#include "export/ExportTypes.h"
#include "export/ExportValidation.h"
#include "export/Sha256.h"
#include "export/TiffExportBackend.h"
#include "export/TiffWriter.h"
#include "export_tiff_test_support.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace pdffix;
using namespace pdffix::pexport;

namespace {

int gFailures = 0;
#define CHECK(c)                                                                                     \
    do {                                                                                             \
        if (!(c)) {                                                                                  \
            std::cerr << "FAIL " << __LINE__ << ": " #c "\n";                                        \
            ++gFailures;                                                                             \
        }                                                                                            \
    } while (0)
#define CHECK_MSG(c, m)                                                                              \
    do {                                                                                             \
        if (!(c)) {                                                                                  \
            std::cerr << "FAIL " << __LINE__ << ": " #c " -- " << (m) << "\n";                       \
            ++gFailures;                                                                             \
        }                                                                                            \
    } while (0)

bool hasIssue(const std::vector<ExportIssue>& v, const char* code) {
    for (const auto& i : v)
        if (i.code == code) return true;
    return false;
}

std::string makeTempDir(const char* tag) {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path p = fs::temp_directory_path() / (std::string("librexpress_qr5_") + tag + "_" + std::to_string(now));
    fs::create_directories(p);
    return p.string();
}

std::string writePdf(const std::string& dir, const std::string& name, const std::vector<std::string>& objs) {
    std::ostringstream out;
    out << "%PDF-1.4\n";
    std::vector<size_t> off(objs.size() + 1, 0);
    for (size_t i = 0; i < objs.size(); ++i) {
        off[i + 1] = static_cast<size_t>(out.tellp());
        out << (i + 1) << " 0 obj\n" << objs[i] << "\nendobj\n";
    }
    const size_t xref = static_cast<size_t>(out.tellp());
    out << "xref\n0 " << (objs.size() + 1) << "\n0000000000 65535 f \n";
    for (size_t i = 1; i <= objs.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%010zu 00000 n \n", off[i]);
        out << buf;
    }
    out << "trailer << /Size " << (objs.size() + 1) << " /Root 1 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";
    const std::string path = (fs::path(dir) / name).string();
    std::ofstream f(path, std::ios::binary);
    const std::string s = out.str();
    f.write(s.data(), static_cast<std::streamsize>(s.size()));
    return path;
}

SourceRef makeSourceRef(const std::string& path, DocumentGeneration gen = 1) {
    SourceRef s;
    s.kind = SourceKind::OriginalPdf;
    s.path = path;
    s.generation = gen;
    return s;
}

SourceIdentity makeSourceId(const std::string& path, DocumentGeneration gen = 1) {
    SourceIdentity s;
    s.kind = SourceKind::OriginalPdf;
    s.path = path;
    s.generation = gen;
    s.sizeBytes = fs::file_size(path);
    const tt::Bytes b = tt::readFile(path);
    s.sha256 = Sha256::hashHex(b.data(), b.size());
    return s;
}

ExportResult runJob(const ExportSettings& s, const std::string& tempRoot) {
    ExportJobConfig cfg;
    cfg.settings = s;
    cfg.fileOps = makeWinFileOps();
    cfg.backend = std::make_shared<TiffExportBackend>();
    cfg.tempRoot = tempRoot;
    ExportJob job(std::move(cfg));
    return job.run();
}

std::string pdfStream(const std::string& content) {
    return "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream";
}

// Decode a 1-bit TIFF page using tt::parseTiff + g4Decode / uncompressed / LZW / PackBits.
// Returns printed bit per pixel (true = ink on plate, false = paper).
bool decode1BitPhysicalInk(const std::string& tiffPath, size_t pageIdx,
                           std::uint32_t& outW, std::uint32_t& outH, std::vector<bool>& outInk) {
    const tt::Bytes bytes = tt::readFile(tiffPath);
    const tt::Tiff t = tt::parseTiff(bytes);
    if (!t.ok || pageIdx >= t.ifds.size()) return false;
    const auto& ifd = t.ifds[pageIdx];
    outW = static_cast<std::uint32_t>(tt::tagU(ifd, 256, 0));
    outH = static_cast<std::uint32_t>(tt::tagU(ifd, 257, 0));
    const std::uint64_t bps = tt::tagU(ifd, 258, 0);
    const std::uint64_t spp = tt::tagU(ifd, 277, 0);
    const std::uint64_t comp = tt::tagU(ifd, 259, 1);
    const std::uint64_t photo = tt::tagU(ifd, 262, 1);
    const std::uint64_t fill = tt::tagU(ifd, 266, 1);
    const std::uint64_t rps = tt::tagU(ifd, 278, outH);
    if (bps != 1 || spp != 1 || fill != 1) return false;
    auto offs = ifd.tags.find(273), cnts = ifd.tags.find(279);
    if (offs == ifd.tags.end() || cnts == ifd.tags.end()) return false;
    const size_t rowBytes = (static_cast<size_t>(outW) + 7) / 8;
    tt::Bytes packed(rowBytes * outH, 0);
    const std::uint64_t nStrips = (outH + rps - 1) / rps;
    if (offs->second.values.size() != nStrips || cnts->second.values.size() != nStrips) return false;
    for (std::uint64_t s = 0; s < nStrips; ++s) {
        const std::uint64_t o = offs->second.values[static_cast<size_t>(s)];
        const std::uint64_t c = cnts->second.values[static_cast<size_t>(s)];
        const std::uint8_t* p = &bytes[static_cast<size_t>(o)];
        const std::uint64_t rows = std::min<std::uint64_t>(rps, outH - s * rps);
        const size_t expect = static_cast<size_t>(rows) * rowBytes;
        tt::Bytes raw;
        bool ok = false;
        if (comp == 1) { ok = c >= expect; raw.assign(p, p + expect); }
        else if (comp == 5) { ok = tt::lzwDecode(p, static_cast<size_t>(c), raw); }
        else if (comp == 32773) { ok = tt::packBitsDecode(p, static_cast<size_t>(c), expect, raw); }
        else if (comp == 4) { ok = tt::g4Decode(p, static_cast<size_t>(c), outW, static_cast<std::uint32_t>(rows), raw, nullptr, false); }
        if (!ok) return false;
        std::memcpy(&packed[static_cast<size_t>(s * rps) * rowBytes], raw.data(), std::min(raw.size(), expect));
    }
    tt::Bytes unpacked;
    tt::unpack1Bit(packed.data(), outW, outH, unpacked);
    outInk.resize(unpacked.size());
    for (size_t i = 0; i < unpacked.size(); ++i) {
        const bool storedBit = (unpacked[i] != 0);
        // photo == 0 (MinIsWhite): stored 1 = ink, stored 0 = paper
        // photo == 1 (MinIsBlack): stored 0 = ink, stored 1 = paper
        outInk[i] = (photo == 0) ? storedBit : !storedBit;
    }
    return true;
}

// ---- Section 1: H12 Missing 1-bit Plate Polarity ----
void testH12Missing1BitPlatePolarity(const std::string& root) {
    std::cout << "[QR5] Section 1: H12 Missing 1-bit Plate Polarity\n";
    const std::string dir = (fs::path(root) / "h12").string();
    fs::create_directories(dir);

    // 2-page PDF with odd width (101 x 100 pt):
    // Page 1: SpotA 100% fill + SpotZero declared in Resources (0% painted)
    // Page 2: Cyan 100% fill only (SpotA absent on page 2!)
    const std::string pdf = writePdf(dir, "h12_missing_plate.pdf", {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 101 100] /Resources << /ColorSpace << /CS1 5 0 R /CS2 6 0 R >> >> /Contents 7 0 R >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 101 100] /Contents 8 0 R >>",
        "[ /Separation /SpotA /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 0 0] /N 1 >> ]",
        "[ /Separation /SpotZero /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0 1 0] /N 1 >> ]",
        pdfStream("q /CS1 cs 1 scn 0 0 101 100 re f Q"),
        pdfStream("q 1 0 0 0 k 0 0 101 100 re f Q"),
    });

    for (Polarity pol : {Polarity::Positive, Polarity::Negative}) {
        for (Photometric photo : {Photometric::MinIsWhite, Photometric::MinIsBlack}) {
            for (TiffCompression comp : {TiffCompression::CcittG4, TiffCompression::None}) {
                const std::string outSub = dir + "/out_" + (pol == Polarity::Positive ? "pos" : "neg") + "_" +
                    (photo == Photometric::MinIsWhite ? "miw" : "mib") + "_" + (comp == TiffCompression::CcittG4 ? "g4" : "none");
                fs::create_directories(outSub);
                ExportSettings s;
                s.format = ExportFormat::Tiff;
                s.source = makeSourceRef(pdf);
                s.pages.kind = PageScopeKind::AllPages;
                s.dpi = 72;
                s.colorMode = TiffColorMode::Plates;
                s.layout = TiffLayout::FilePerInk;
                s.bitDepth = TiffBitDepth::Bits1;
                s.thresholdPercent = 50;
                s.compression = comp;
                s.photometric = photo;
                s.polarity = pol;
                s.missingInk = MissingInkPolicy::WriteBlankPlates;
                s.mirror.horizontal = (comp == TiffCompression::CcittG4);
                s.mirror.vertical = (photo == Photometric::MinIsBlack);
                s.compositeAntialias = Antialias::Off;
                s.separationAntialias = Antialias::Off;
                s.inks.mode = InkSelectionMode::AllInks;
                s.destination.folder = outSub;
                s.destination.baseName = "h12";

                const ExportResult r = runJob(s, dir);
                CHECK_MSG(r.terminal == ExportState::Completed, r.error.message);

                std::string spotAPath;
                for (const auto& f : r.published) {
                    if (f.find("_SpotA.tif") != std::string::npos) spotAPath = f;
                }
                CHECK(!spotAPath.empty());
                if (spotAPath.empty()) continue;

                std::uint32_t w = 0, h = 0;
                std::vector<bool> p1Ink, p2Ink;
                CHECK(decode1BitPhysicalInk(spotAPath, 0, w, h, p1Ink));
                CHECK(w == 101 && h == 100);
                CHECK(decode1BitPhysicalInk(spotAPath, 1, w, h, p2Ink));
                CHECK(w == 101 && h == 100);

                const bool expectP1 = (pol == Polarity::Positive);
                const bool expectP2 = (pol == Polarity::Negative);
                size_t wrong1 = 0, wrong2 = 0;
                for (bool b : p1Ink) if (b != expectP1) ++wrong1;
                for (bool b : p2Ink) if (b != expectP2) ++wrong2;
                CHECK_MSG(wrong1 == 0, "Page 1 SpotA polarity mismatch");
                CHECK_MSG(wrong2 == 0, "Page 2 blank SpotA plate polarity mismatch (H12)");
            }
        }
    }
}

// ---- Section 2: M1 Gray + 1-bit Compatibility ----
void testM1GrayOneBitCompatibility(const std::string& root) {
    std::cout << "[QR5] Section 2: M1 Gray + 1-bit Compatibility\n";
    const std::string dir = (fs::path(root) / "m1").string();
    fs::create_directories(dir);

    const std::string pdf = writePdf(dir, "m1_gray.pdf", {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 60] /Contents 4 0 R >>",
        pdfStream("0 g 0 0 50 60 re f 1 g 50 0 50 60 re f"),
    });

    for (TiffColorMode badMode : {TiffColorMode::CompositeRgb, TiffColorMode::CompositeCmyk}) {
        ExportSettings bad;
        bad.format = ExportFormat::Tiff;
        bad.source = makeSourceRef(pdf);
        bad.colorMode = badMode;
        bad.bitDepth = TiffBitDepth::Bits1;
        bad.compression = TiffCompression::CcittG4;
        bad.destination.folder = dir;
        bad.destination.baseName = "bad";
        CHECK(hasIssue(validateSettings(bad), "tiff.bitdepth"));
        CHECK(!checkBackendCapabilities(bad).empty());
    }

    // Reject Gray + Negative polarity (composite images are never inverted)
    {
        ExportSettings negGray;
        negGray.format = ExportFormat::Tiff;
        negGray.source = makeSourceRef(pdf);
        negGray.colorMode = TiffColorMode::Gray;
        negGray.bitDepth = TiffBitDepth::Bits1;
        negGray.polarity = Polarity::Negative;
        negGray.compression = TiffCompression::CcittG4;
        negGray.destination.folder = dir;
        negGray.destination.baseName = "neggray";
        CHECK(!checkBackendCapabilities(negGray).empty());
    }

    for (TiffCompression comp : {TiffCompression::CcittG4, TiffCompression::None, TiffCompression::Lzw, TiffCompression::PackBits}) {
        for (Photometric photo : {Photometric::MinIsWhite, Photometric::MinIsBlack}) {
            const std::string outSub = dir + "/g1_" + std::to_string(static_cast<int>(comp)) + "_" + (photo == Photometric::MinIsWhite ? "miw" : "mib");
            fs::create_directories(outSub);
            ExportSettings s;
            s.format = ExportFormat::Tiff;
            s.source = makeSourceRef(pdf);
            s.pages.kind = PageScopeKind::AllPages;
            s.dpi = 72;
            s.colorMode = TiffColorMode::Gray;
            s.layout = TiffLayout::SingleFile;
            s.bitDepth = TiffBitDepth::Bits1;
            s.thresholdPercent = 50;
            s.compression = comp;
            s.photometric = photo;
            s.polarity = Polarity::Positive;
            s.compositeAntialias = Antialias::Off;
            s.separationAntialias = Antialias::Off;
            s.destination.folder = outSub;
            s.destination.baseName = "gray1bit";

            const ExportResult r = runJob(s, dir);
            CHECK_MSG(r.terminal == ExportState::Completed, r.error.message);
            std::string tifPath;
            for (const auto& f : r.published) {
                if (f.size() >= 4 && f.substr(f.size() - 4) == ".tif") tifPath = f;
            }
            CHECK(!tifPath.empty());
            if (tifPath.empty()) continue;

            std::uint32_t w = 0, h = 0;
            std::vector<bool> ink;
            CHECK(decode1BitPhysicalInk(tifPath, 0, w, h, ink));
            CHECK(w == 100 && h == 60);
            const bool leftInk = ink[30 * w + 25];
            const bool rightInk = ink[30 * w + 75];
            CHECK(leftInk && !rightInk);
        }
    }
}

// ---- Section 3: M2 CCITT Group 4 FillOrder 1 Qualification ----
void testM2Group4FillOrder(const std::string& root) {
    std::cout << "[QR5] Section 3: M2 CCITT Group 4 FillOrder 1\n";
    const std::string dir = (fs::path(root) / "m2").string();
    fs::create_directories(dir);

    const std::uint32_t W = 61, H = 24;
    const size_t rowBytes = (W + 7) / 8;
    tt::Bytes packed(rowBytes * H, 0);
    auto setPx = [&](std::uint32_t x, std::uint32_t y) {
        packed[y * rowBytes + (x >> 3)] |= static_cast<std::uint8_t>(0x80u >> (x & 7));
    };
    for (std::uint32_t y = 0; y < 6; ++y) { setPx(0, y); setPx(W - 1, y); }
    for (std::uint32_t y = 6; y < 12; ++y) {
        for (std::uint32_t x = 0; x < W; ++x) if (((x + y) & 1) == 0) setPx(x, y);
    }
    for (std::uint32_t y = 12; y < 18; ++y) {
        for (std::uint32_t x = 0; x < W; ++x) setPx(x, y);
    }

    const std::string tiffPath = (fs::path(dir) / "g4_asym.tif").string();
    TiffFileSpec spec;
    spec.container = TiffContainer::Classic;
    spec.compression = TiffCompression::CcittG4;
    spec.bitsPerSample = 1;
    spec.samplesPerPixel = 1;
    spec.photometric = Photometric::MinIsWhite;
    spec.colorMode = TiffColorMode::Plates;

    auto writer = makeTiffWriter();
    CHECK(writer->begin(tiffPath, spec).isOk());
    TiffPageSpec ps;
    ps.widthPx = W; ps.heightPx = H; ps.dpi = 300;
    CHECK(writer->beginPage(ps).isOk());
    CHECK(writer->writeRows(packed.data(), static_cast<int>(H), rowBytes).isOk());
    CHECK(writer->endPage().isOk());
    CHECK(writer->finish().isOk());

    const tt::Bytes fileBytes = tt::readFile(tiffPath);
    const tt::Tiff t = tt::parseTiff(fileBytes);
    CHECK(t.ok);
    CHECK(tt::tagU(t.ifds[0], 266, 0) == 1);  // FillOrder == 1 (MSB2LSB)
    auto offs = t.ifds[0].tags.find(273), cnts = t.ifds[0].tags.find(279);
    CHECK(offs != t.ifds[0].tags.end() && cnts != t.ifds[0].tags.end());
    const std::uint8_t* sp = &fileBytes[static_cast<size_t>(offs->second.values[0])];
    const size_t sc = static_cast<size_t>(cnts->second.values[0]);
    tt::Bytes decoded;
    std::string g4err;
    CHECK_MSG(tt::g4Decode(sp, sc, W, H, decoded, &g4err, false), g4err);
    CHECK(decoded == packed);

    tt::Bytes revDecoded;
    std::string revErr;
    const bool revOk = tt::g4Decode(sp, sc, W, H, revDecoded, &revErr, true);
    CHECK(!revOk || revDecoded != packed);

    TiffReadback rb;
    CHECK(readTiffBack(tiffPath, &rb, CancellationToken{}).isOk());
    CHECK(rb.pages.size() == 1 && rb.pages[0].fillOrder == 1);
}

// ---- Section 4: M3 FullPage Cooperative Cancellation ----
void testM3FullPageCancellation(const std::string& root) {
    std::cout << "[QR5] Section 4: M3 FullPage Cooperative Cancellation\n";
    const std::string dir = (fs::path(root) / "m3").string();
    fs::create_directories(dir);

    std::ostringstream cs;
    for (int i = 0; i < 4000; ++i) {
        const double x = (i % 40) * 14.0;
        const double y = (i / 40) * 7.0;
        cs << "0.2 0.4 0.6 0.1 k " << x << " " << y << " 12 6 re f\n";
    }
    const std::string pdf = writePdf(dir, "m3_heavy.pdf", {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 600 800] /Contents 4 0 R >>",
        "<< /Length " + std::to_string(cs.str().size()) + " >>\nstream\n" + cs.str() + "\nendstream",
    });

    const std::string outSub = (fs::path(dir) / "out").string();
    fs::create_directories(outSub);
    const std::string sentinelPath = (fs::path(outSub) / "existing_user.tif").string();
    {
        std::ofstream f(sentinelPath, std::ios::binary);
        f << "DO_NOT_TOUCH";
    }
    const tt::Bytes sentinelBefore = tt::readFile(sentinelPath);

    ExportSettings s;
    s.format = ExportFormat::Tiff;
    s.source = makeSourceRef(pdf);
    s.pages.kind = PageScopeKind::AllPages;
    s.dpi = 1200;
    s.colorMode = TiffColorMode::CompositeCmyk;
    s.layout = TiffLayout::SingleFile;
    s.bitDepth = TiffBitDepth::Bits8;
    s.compression = TiffCompression::Lzw;
    s.renderStrategy = RenderStrategy::FullPage;
    s.destination.folder = outSub;
    s.destination.baseName = "m3_cancel";

    std::promise<void> drawEntered;
    std::future<void> drawFuture = drawEntered.get_future();
    setRasterDrawHookForTest([&] { drawEntered.set_value(); });

    ExportJobConfig cfg;
    cfg.settings = s;
    cfg.fileOps = makeWinFileOps();
    cfg.backend = std::make_shared<TiffExportBackend>();
    cfg.tempRoot = dir;
    ExportJob job(std::move(cfg));
    job.start();
    const auto waitStatus = drawFuture.wait_for(std::chrono::seconds(30));
    CHECK(waitStatus == std::future_status::ready);
    const auto tReq = std::chrono::steady_clock::now();
    job.cancel();
    const ExportResult res = job.wait();
    setRasterDrawHookForTest({});
    const double cancelMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tReq).count();
    std::cout << "   M3 deterministic FullPage cancel latency (after draw entry): " << cancelMs << " ms (terminal=" << static_cast<int>(res.terminal) << ")\n";

    CHECK(res.terminal == ExportState::Cancelled);
    CHECK(lastRasterAbortedMidDrawForTest());
    CHECK(res.published.empty());
    CHECK(res.cleanupComplete);
    CHECK(!fs::exists(fs::path(outSub) / "m3_cancel.tif"));
    CHECK(tt::readFile(sentinelPath) == sentinelBefore);
}

// ---- Section 5: M4 Technical Spot-Ink Composite Warnings & Acknowledgement ----
void testM4TechnicalInkWarnings(const std::string& root) {
    std::cout << "[QR5] Section 5: M4 Technical Spot-Ink Composite Warnings\n";
    const std::string dir = (fs::path(root) / "m4").string();
    fs::create_directories(dir);

    const std::string pdf = writePdf(dir, "m4_tech.pdf", {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /XObject << /Fm1 4 0 R >> /ColorSpace << /CSOrd 5 0 R >> >> /Contents 7 0 R >>",
        "<< /Type /XObject /Subtype /Form /BBox [0 0 100 100] /Resources << /ColorSpace << /CSDie 6 0 R >> >> /Length 31 >>\nstream\nq /CSDie cs 1 scn 10 10 40 40 re f Q\nendstream",
        "[ /Separation /PANTONE#20485#20C /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0.9 0.9 0] /N 1 >> ]",
        "[ /Separation /DieCut /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 1 0] /N 1 >> ]",
        pdfStream("q /CSOrd cs 1 scn 55 10 35 35 re f /Fm1 Do Q"),
    });

    ExportSettings base;
    base.format = ExportFormat::Tiff;
    base.source = makeSourceRef(pdf);
    base.pages.kind = PageScopeKind::AllPages;
    base.dpi = 72;
    base.colorMode = TiffColorMode::CompositeCmyk;
    base.layout = TiffLayout::SingleFile;
    base.bitDepth = TiffBitDepth::Bits8;
    base.compression = TiffCompression::Lzw;
    base.destination.folder = dir;
    base.destination.baseName = "m4";

    DocumentFacts facts;
    TiffExportBackend backend;
    CHECK(backend.inspect(pdf, base, &facts, CancellationToken{}).isOk());
    const SourceIdentity sid = makeSourceId(pdf);

    // 1. Default OmitFromComposite: succeeds with ink.technical_omitted warning
    {
        ExportPlan p = planExport(base, sid, facts);
        CHECK(p.ok());
        CHECK(hasIssue(p.issues, "ink.technical_omitted"));
    }

    // 2. FoldIntoComposite without acknowledgement: MUST FAIL in planner AND backend
    {
        ExportSettings unack = base;
        unack.compositeInks.technicalInks = SpotFoldPolicy::FoldIntoComposite;
        unack.compositeInks.acknowledgeTechnicalInkFold = false;
        unack.destination.baseName = "m4_unack";
        ExportPlan p = planExport(unack, sid, facts);
        CHECK(!p.ok());
        CHECK(hasIssue(p.issues, "ink.technical_fold_unacknowledged"));

        const ExportResult r2 = runJob(unack, dir);
        CHECK(r2.terminal == ExportState::Failed);
        CHECK(!fs::exists(fs::path(dir) / "m4_unack.tif"));
    }

    // 3. FoldIntoComposite WITH plan-bound acknowledgement: succeeds with ink.technical_fold_acknowledged warning
    {
        ExportSettings unack = base;
        unack.compositeInks.technicalInks = SpotFoldPolicy::FoldIntoComposite;
        ExportPlan pUnack = planExport(unack, sid, facts);
        CHECK(!pUnack.ok() && !pUnack.technicalFoldKey.empty());

        ExportSettings ack = unack;
        ack.compositeInks.acknowledgeTechnicalInkFold = true;
        ack.compositeInks.acknowledgedTechnicalFoldKey = pUnack.technicalFoldKey;
        ack.destination.baseName = "m4_ack";
        ExportPlan p = planExport(ack, sid, facts);
        CHECK(p.ok());
        CHECK(hasIssue(p.issues, "ink.technical_fold_acknowledged"));

        // Direct backend bypass with stale key must be rejected even if acknowledgeTechnicalInkFold is true
        {
            ExportSettings stale = ack;
            stale.compositeInks.acknowledgedTechnicalFoldKey = std::string(64, '0');
            stale.destination.baseName = "m4_stale";
            const ExportResult rStale = runJob(stale, dir);
            CHECK(rStale.terminal == ExportState::Failed);
            CHECK(!fs::exists(fs::path(dir) / "m4_stale.tif"));
        }

        // Direct TiffExportBackend::exportFile bypass (without planExport) with stale key must also reject
        {
            TiffExportBackend directBackend;
            ExportSettings staleDirect = ack;
            staleDirect.compositeInks.acknowledgedTechnicalFoldKey = std::string(64, 'f');
            DocumentFacts directFacts;
            CHECK(directBackend.inspect(pdf, staleDirect, &directFacts, CancellationToken{}).isOk());
            ExportPlan forgedPlan = p;  // valid-looking plan
            const std::string directOut = (fs::path(dir) / "m4_direct_stale.tif").string();
            // Inject stale settings into backend by re-inspecting with staleDirect
            TiffExportBackend bDirect;
            CHECK(bDirect.inspect(pdf, staleDirect, &directFacts, CancellationToken{}).isOk());
            const BackendStatus bs = bDirect.exportFile(forgedPlan, 0, directOut, CancellationToken{}, {});
            CHECK(!bs.isOk() && bs.code == "ink.technical_fold_unacknowledged");
            CHECK(!fs::exists(directOut));
        }

        const ExportResult r3 = runJob(ack, dir);
        CHECK_MSG(r3.terminal == ExportState::Completed, r3.error.message);
        CHECK(fs::exists(fs::path(dir) / "m4_ack.tif"));
    }

    // 3b. Scope, source, preview revision, and multi-page technical-ink invalidation (Stage B)
    {
        const std::string twoPagePdf = writePdf(dir, "m4_2page_scope.pdf", {
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ColorSpace << /CSDie 5 0 R /CSOrd 6 0 R >> >> /Contents 8 0 R >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ColorSpace << /CSVar 7 0 R >> >> /Contents 9 0 R >>",
            "[ /Separation /DieCut /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 1 0] /N 1 >> ]",
            "[ /Separation /PANTONE#20485#20C /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0.9 0.9 0] /N 1 >> ]",
            "[ /Separation /Varnish /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0 0 0.2] /N 1 >> ]",
            pdfStream("q /CSDie cs 1 scn 10 10 30 30 re f /CSOrd cs 1 scn 50 10 30 30 re f Q"),
            pdfStream("q /CSVar cs 1 scn 10 10 80 80 re f Q"),
        });
        ExportSettings scopeS = base;
        scopeS.source = makeSourceRef(twoPagePdf);
        scopeS.pages.kind = PageScopeKind::CurrentPage;
        scopeS.pages.currentPageIndex = 0;
        scopeS.compositeInks.technicalInks = SpotFoldPolicy::FoldIntoComposite;
        DocumentFacts scopeFacts;
        TiffExportBackend bScope;
        CHECK(bScope.inspect(twoPagePdf, scopeS, &scopeFacts, CancellationToken{}).isOk());
        const SourceIdentity scopeSid = makeSourceId(twoPagePdf);

        ExportPlan p1 = planExport(scopeS, scopeSid, scopeFacts);
        CHECK(!p1.ok() && !p1.technicalFoldKey.empty());

        // Acknowledge Page 1 (DieCut only)
        scopeS.compositeInks.acknowledgeTechnicalInkFold = true;
        scopeS.compositeInks.acknowledgedTechnicalFoldKey = p1.technicalFoldKey;
        CHECK(planExport(scopeS, scopeSid, scopeFacts).ok());

        // Unrelated settings change (DPI, compression) keeps acknowledgement valid
        scopeS.dpi = 150;
        scopeS.compression = TiffCompression::None;
        CHECK(planExport(scopeS, scopeSid, scopeFacts).ok());

        // Expanding scope to AllPages introduces Varnish -> invalidates acknowledgement
        scopeS.pages.kind = PageScopeKind::AllPages;
        ExportPlan pAll = planExport(scopeS, scopeSid, scopeFacts);
        CHECK(!pAll.ok() && hasIssue(pAll.issues, "ink.technical_fold_unacknowledged"));
        bool mentionsBoth = false;
        for (const auto& iss : pAll.issues) {
            if (iss.code == "ink.technical_fold_unacknowledged" &&
                iss.message.find("DieCut") != std::string::npos &&
                iss.message.find("Varnish") != std::string::npos) {
                mentionsBoth = true;
            }
        }
        CHECK(mentionsBoth);

        // Re-acknowledge for AllPages
        scopeS.compositeInks.acknowledgedTechnicalFoldKey = pAll.technicalFoldKey;
        CHECK(planExport(scopeS, scopeSid, scopeFacts).ok());

        // Source change (sha256 / generation) invalidates acknowledgement
        SourceIdentity diffSrc = scopeSid;
        diffSrc.sha256 = std::string(64, 'b');
        CHECK(!planExport(scopeS, diffSrc, scopeFacts).ok());

        // AcceptedAfterPreview revision change invalidates acknowledgement
        ExportSettings revS = scopeS;
        revS.source.kind = SourceKind::AcceptedAfterPreview;
        revS.source.previewRevision = 1;
        SourceIdentity revSid = scopeSid;
        revSid.kind = SourceKind::AcceptedAfterPreview;
        revSid.previewRevision = 1;
        ExportPlan pRev1 = planExport(revS, revSid, scopeFacts);
        CHECK(!pRev1.ok());
        revS.compositeInks.acknowledgedTechnicalFoldKey = pRev1.technicalFoldKey;
        CHECK(planExport(revS, revSid, scopeFacts).ok());
        revS.source.previewRevision = 2;
        revSid.previewRevision = 2;
        CHECK(!planExport(revS, revSid, scopeFacts).ok());

        // Plates mode does not require composite-fold acknowledgement
        ExportSettings platesS = scopeS;
        platesS.colorMode = TiffColorMode::Plates;
        platesS.layout = TiffLayout::FilePerInk;
        platesS.compositeInks.acknowledgeTechnicalInkFold = false;
        platesS.compositeInks.acknowledgedTechnicalFoldKey.clear();
        CHECK(planExport(platesS, scopeSid, scopeFacts).ok());
    }

    // 4. Negative control: ordinary spot only (no technical ink) does NOT require acknowledgement
    {
        const std::string ordPdf = writePdf(dir, "m4_ord_only.pdf", {
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ColorSpace << /CSOrd 4 0 R >> >> /Contents 5 0 R >>",
            "[ /Separation /PANTONE#20485#20C /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0.9 0.9 0] /N 1 >> ]",
            pdfStream("q /CSOrd cs 1 scn 10 10 40 40 re f Q"),
        });
        ExportSettings ord = base;
        ord.source = makeSourceRef(ordPdf);
        ord.compositeInks.technicalInks = SpotFoldPolicy::FoldIntoComposite;
        ord.compositeInks.acknowledgeTechnicalInkFold = false;
        ord.destination.baseName = "m4_ord";
        DocumentFacts ordFacts;
        TiffExportBackend bOrd;
        CHECK(bOrd.inspect(ordPdf, ord, &ordFacts, CancellationToken{}).isOk());
        ExportPlan p = planExport(ord, makeSourceId(ordPdf), ordFacts);
        CHECK(p.ok());
        CHECK(!hasIssue(p.issues, "ink.technical_fold_unacknowledged"));
    }

    // 5. QR-4A unsupported visibility (/OCMD /VE) CANNOT be bypassed by acknowledgeTechnicalInkFold
    {
        const std::string unsupPdf = writePdf(dir, "m4_unsup_vis.pdf", {
            "<< /Type /Catalog /Pages 2 0 R /OCProperties << /OCGs [4 0 R] /D << /ON [4 0 R] >> >> >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /Properties << /MC0 5 0 R >> >> /Contents 6 0 R >>",
            "<< /Type /OCG /Name (Layer) >>",
            "<< /Type /OCMD /VE [/Not 4 0 R] >>",
            pdfStream("/OC /MC0 BDC 0 0 0 1 k 10 10 40 40 re f EMC"),
        });
        ExportSettings ackUnsup = base;
        ackUnsup.source = makeSourceRef(unsupPdf);
        ackUnsup.compositeInks.technicalInks = SpotFoldPolicy::FoldIntoComposite;
        ackUnsup.compositeInks.acknowledgeTechnicalInkFold = true;
        ackUnsup.destination.baseName = "m4_unsup";
        const ExportResult rUnsup = runJob(ackUnsup, dir);
        CHECK(rUnsup.terminal == ExportState::Failed);
        CHECK(!fs::exists(fs::path(dir) / "m4_unsup.tif"));
    }
}

}  // namespace

int main() {
    const std::string root = makeTempDir("suite");
    testH12Missing1BitPlatePolarity(root);
    testM1GrayOneBitCompatibility(root);
    testM2Group4FillOrder(root);
    testM3FullPageCancellation(root);
    testM4TechnicalInkWarnings(root);
    std::error_code ec;
    fs::remove_all(root, ec);
    if (gFailures == 0) {
        std::cout << "quality_qr5_core_test: ALL PASSED\n";
        return 0;
    }
    std::cerr << "quality_qr5_core_test: " << gFailures << " FAILURE(S)\n";
    return 1;
}
