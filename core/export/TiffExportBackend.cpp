#include "export/TiffExportBackend.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>

#include "export/ExportFileOps.h"
#include "export/ExportRasterizer.h"
#include "export/IccProfile.h"
#include "export/Sha256.h"

namespace pdffix::pexport {

using Clock = std::chrono::steady_clock;
static double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

static ExportIssue err(const char* code, std::string m) { return {IssueSeverity::Error, code, std::move(m)}; }
static ExportIssue warn(const char* code, std::string m) { return {IssueSeverity::Warning, code, std::move(m)}; }

std::vector<ExportIssue> checkBackendCapabilities(const ExportSettings& s) {
    std::vector<ExportIssue> v;
    if (!tiffAvailable()) v.push_back(err("unsupported.no_libtiff", "This build has no libtiff, so TIFF export is unavailable (run scripts/provision_libtiff.bat and rebuild)."));
    if (!mupdfAvailable()) v.push_back(err("unsupported.no_mupdf", "This build has no MuPDF, so export rendering is unavailable."));
    if (s.format != ExportFormat::Tiff) v.push_back(err("unsupported.format", "Only TIFF export exists; vector EPS/PS is on hold (Phase 8.5)."));
    if (s.colorMode == TiffColorMode::Plates) v.push_back(err("unsupported.plates", "Separation plate TIFF is Phase 8.3 and is not implemented."));
    if (s.bitDepth == TiffBitDepth::Bits1) v.push_back(err("unsupported.one_bit", "1-bit TIFF is Phase 8.3 and is not implemented."));
    if (s.compression == TiffCompression::CcittG4) v.push_back(err("unsupported.ccitt", "CCITT G4 is Phase 8.3 and is not compiled into libtiff."));
    if (s.colorMode != TiffColorMode::Plates && s.polarity == Polarity::Negative)
        v.push_back(err("unsupported.negative_composite", "Negative polarity is reserved for plate output (Phase 8.3); composite images are never inverted."));
    if (s.colorMode == TiffColorMode::CompositeRgb && s.color.rgb == RgbDerivation::ProofFromCmyk)
        v.push_back(err("unsupported.rgb_proof", "RGB derived by proofing from CMYK is deferred; use direct colour-managed RGB."));
    if (s.color.intent != RenderingIntent::RelativeColorimetric || s.color.blackPoint != BlackPointCompensation::On)
        v.push_back(err("unsupported.intent_override", "MuPDF takes the rendering intent from the document and applies black point compensation itself; overriding them is deferred."));
    if (s.colorMode == TiffColorMode::CompositeCmyk && s.color.conversion == IccConversionPolicy::ExplicitProfile)
        v.push_back(err("unsupported.explicit_cmyk", "Conversion to an explicit CMYK destination profile cannot be independently validated yet and is deferred."));
    if (s.colorMode == TiffColorMode::Gray && s.photometric == Photometric::MinIsWhite && s.color.embedding == IccEmbeddingPolicy::EmbedIfValidated &&
        s.color.conversion == IccConversionPolicy::ExplicitProfile)
        v.push_back(err("unsupported.gray_inverted_icc", "A gray ICC profile describes MinIsBlack data; it cannot be embedded in a MinIsWhite file."));
    return v;
}

TiffExportBackend::TiffExportBackend() = default;
TiffExportBackend::TiffExportBackend(Options o) : opt_(std::move(o)) {}
TiffExportBackend::~TiffExportBackend() = default;

std::vector<ExportIssue> TiffExportBackend::takeWarnings() {
    // inspect() and every exportFile() open the document, so the same document-level warning (e.g. a missing OutputIntent) is raised
    // more than once; report each distinct (code, message) a single time.
    std::vector<ExportIssue> out;
    for (auto& w : warnings_) {
        bool dup = false;
        for (const auto& o : out) dup = dup || (o.code == w.code && o.message == w.message && o.severity == w.severity);
        if (!dup) out.push_back(std::move(w));
    }
    warnings_.clear();
    return out;
}

BackendStatus TiffExportBackend::inspect(const std::string& snapshotPdfPath, const ExportSettings& settings, DocumentFacts* facts, const CancellationToken& token) {
    inspected_ = false;
    for (auto& i : checkBackendCapabilities(settings))
        if (i.severity == IssueSeverity::Error) return BackendStatus::failed(i.code, i.message);
    MupdfRasterizer r;
    BackendStatus s = r.open(snapshotPdfPath, settings, token);
    if (!s.isOk()) return s;
    s = r.facts(facts, token);
    if (!s.isOk()) return s;
    for (auto& w : r.takeWarnings()) warnings_.push_back(std::move(w));
    r.close();
    settings_ = settings;
    snapshotPath_ = snapshotPdfPath;
    inspected_ = true;
    return BackendStatus::ok();
}

namespace {

struct TempGuard {
    std::string path;
    ~TempGuard() { if (!path.empty()) deleteFileBestEffort(path); }
};

const PlannedPage* findPage(const ExportPlan& plan, int pageIndex) {
    for (const auto& p : plan.pages) if (p.pageIndex == pageIndex) return &p;
    return nullptr;
}

PageBoxKind renderBox(const PlannedPage& p) { return p.box.requiresAdjustedCropBox ? PageBoxKind::Crop : p.box.actual; }

}  // namespace

BackendStatus TiffExportBackend::exportFile(const ExportPlan& plan, size_t fileIndex, const std::string& tempPath, const CancellationToken& token, const FileProgressFn& progress) {
    const auto tStart = Clock::now();
    if (!inspected_) return BackendStatus::failed("backend.state", "exportFile was called before inspect().");
    if (fileIndex >= plan.files.size()) return BackendStatus::failed("backend.file_index", "File index out of range.");
    if (plan.source.path != snapshotPath_) return BackendStatus::failed("backend.snapshot", "The plan does not belong to the inspected snapshot.");
    const PlannedFile& file = plan.files[fileIndex];
    const ExportSettings& st = settings_;
    if (file.planes.empty()) return BackendStatus::failed("backend.empty_file", "The planned file has no pages.");
    if (token.isCancellationRequested()) return BackendStatus::cancelled();

    ExportFileStats fs;
    fs.fileName = file.fileName;
    fs.pages = static_cast<int>(file.planes.size());

    // ---- pages, geometry ------------------------------------------------------------------------------------------------------
    std::vector<const PlannedPage*> pages;
    std::vector<AdjustedPageBox> adjust;
    std::uint64_t unitsTotal = 0;
    for (const auto& pl : file.planes) {
        const PlannedPage* pp = findPage(plan, pl.pageIndex);
        if (!pp) return BackendStatus::failed("backend.plan", "A planned plane refers to an unplanned page.");
        pages.push_back(pp);
        if (pp->box.requiresAdjustedCropBox) adjust.push_back({pp->pageIndex, pp->box.rect});
        unitsTotal += pp->raster.heightPx;
    }

    // ---- adjusted copy (owned temp file, always removed) ----------------------------------------------------------------------
    TempGuard adjGuard;
    std::string sourcePath = snapshotPath_;
    if (!adjust.empty()) {
        adjGuard.path = tempPath + ".adjusted.pdf";
        BackendStatus a = makeBoxAdjustedPdf(snapshotPath_, adjGuard.path, adjust, token);
        if (!a.isOk()) return a;
        sourcePath = adjGuard.path;
        FileStat adjStat;
        if (makeWinFileOps()->stat(adjGuard.path, &adjStat).ok) fs.adjustedPdfBytes = adjStat.size;
    }

    MupdfRasterizer rast;
    BackendStatus s = rast.open(sourcePath, st, token);
    if (!s.isOk()) return s;
    for (auto& w : rast.takeWarnings()) warnings_.push_back(std::move(w));

    // ---- ICC embedding decision: only a profile that describes the actual output pixels ---------------------------------------
    const RasterColorInfo& ci = rast.colorInfo();
    std::vector<std::uint8_t> embed;
    if (st.color.embedding == IccEmbeddingPolicy::EmbedIfValidated) {
        if (ci.profileDescribesPixels && !ci.profile.empty() && !(st.colorMode == TiffColorMode::Gray && st.photometric == Photometric::MinIsWhite)) {
            embed = ci.profile;
        } else {
            warnings_.push_back(warn("icc.embed_skipped_untagged",
                                     std::string("No ICC profile was embedded because no validated profile describes the output pixels (") + ci.pixelSpace +
                                         "). The TIFF is untagged; the pixel interpretation is: " + ci.pixelSpace + "."));
        }
    }

    // ---- writer ---------------------------------------------------------------------------------------------------------------
    TiffFileSpec spec;
    spec.container = file.container;
    spec.compression = st.compression;
    spec.bitsPerSample = 8;
    spec.samplesPerPixel = samplesPerPixel(st.colorMode);
    spec.photometric = st.photometric;
    spec.colorMode = st.colorMode;
    spec.multiPage = file.planes.size() > 1;
    spec.software = opt_.software;
    std::unique_ptr<ITiffWriter> writer = makeTiffWriter(opt_.writeFaults);
    if (!writer) return BackendStatus::failed("tiff.unavailable", "This build has no libtiff.");
    s = writer->begin(tempPath, spec);
    if (!s.isOk()) return s;

    auto failOut = [&](BackendStatus b) {
        writer->abort();
        deleteFileBestEffort(tempPath);
        rast.close();
        return b;
    };

    const bool flipH = st.mirror.horizontal, flipV = st.mirror.vertical;
    const bool invert = st.colorMode == TiffColorMode::Gray && st.photometric == Photometric::MinIsWhite;
    const int comps = spec.samplesPerPixel;
    std::uint64_t unitsDone = 0;
    bool cancelSeen = false;
    Clock::time_point cancelAt{};
    auto noteCancel = [&] { if (!cancelSeen) { cancelSeen = true; cancelAt = Clock::now(); } };

    const bool diagnosticBanding = opt_.allowDiagnosticBanding && (opt_.bandRowsOverride > 0 || opt_.overlapRowsOverride >= 0);
    fs.usedStrategy = plan.selectedStrategy;

    for (size_t pi = 0; pi < pages.size(); ++pi) {
        const PlannedPage& pg = *pages[pi];
        if (token.isCancellationRequested()) { noteCancel(); fs.cancelLatencyMs = msSince(cancelAt); stats_.push_back(fs); return failOut(BackendStatus::cancelled()); }
        const std::uint32_t W = pg.raster.widthPx, H = pg.raster.heightPx;
        TiffPageSpec ps;
        ps.widthPx = W; ps.heightPx = H; ps.dpi = st.dpi;
        ps.iccProfile = embed;
        ps.pageName = "Page " + std::to_string(pg.pageIndex + 1);
        ps.pageNumber = static_cast<int>(pi);
        ps.pageTotal = static_cast<int>(pages.size());
        s = writer->beginPage(ps);
        if (!s.isOk()) return failOut(s);

        int bandRows = static_cast<int>(H);
        int overlap = 0;
        bool requireVerified = false;
        if (diagnosticBanding) {
            bandRows = std::max(1, std::min<int>(opt_.bandRowsOverride > 0 ? opt_.bandRowsOverride : plan.bandRows, static_cast<int>(H)));
            overlap = opt_.overlapRowsOverride >= 0 ? opt_.overlapRowsOverride : plan.overlapRows;
        } else if (plan.selectedStrategy == RenderStrategy::VerifiedBanded) {
            bandRows = std::max(1, std::min<int>(plan.bandRows, static_cast<int>(H)));
            overlap = std::max(16, plan.overlapRows);
            requireVerified = true;
        } else {
            // FullPage: render once, encode through TIFF strips.
            bandRows = static_cast<int>(std::min<std::uint32_t>(H, 2000000000U));
            overlap = 0;
        }
        const int nBands = static_cast<int>((H + static_cast<std::uint32_t>(bandRows) - 1) / static_cast<std::uint32_t>(bandRows));
        if (diagnosticBanding && nBands > 1)
            warnings_.push_back(warn("render.band_fidelity_unverified",
                                     "Diagnostic banding is active; unrestricted banded rendering has not met the Phase 8.2 fidelity limit for all content."));
        const size_t rowBytes = static_cast<size_t>(W) * static_cast<size_t>(comps);
        std::vector<std::uint8_t> rowBuf;
        if (flipH || invert) {
            if (st.limits.maxMemoryBytes != 0 && rowBytes > st.limits.maxMemoryBytes)
                return failOut(BackendStatus::failed("render.out_of_memory", "Row transform buffer exceeds memory limit."));
            try {
                rowBuf.resize(rowBytes);
            } catch (const std::bad_alloc&) {
                return failOut(BackendStatus::failed("render.out_of_memory", "Out of memory allocating row transform buffer."));
            }
        }

        // Output rows are produced top to bottom. With a vertical mirror the LAST raster band is the first one written (rows reversed).
        for (int k = 0; k < nBands; ++k) {
            if (token.isCancellationRequested()) { noteCancel(); fs.cancelLatencyMs = msSince(cancelAt); stats_.push_back(fs); return failOut(BackendStatus::cancelled()); }
            const int band = flipV ? (nBands - 1 - k) : k;
            BandRequest rq;
            rq.pageIndex = pg.pageIndex;
            rq.box = renderBox(pg);
            rq.dpi = st.dpi;
            rq.expectedWidthPx = W; rq.expectedHeightPx = H;
            rq.firstRow = band * bandRows;
            rq.rowCount = std::min<int>(bandRows, static_cast<int>(H) - rq.firstRow);
            rq.overlapRows = overlap;
            rq.antialias = st.compositeAntialias;
            rq.colorMode = st.colorMode;
            rq.requireVerifiedBanded = requireVerified && (nBands > 1);
            double writeMsBand = 0;
            BandSink sink = [&](const BandView& v) -> BackendStatus {
                const auto tw = Clock::now();
                BackendStatus r = BackendStatus::ok();
                if (!flipH && !flipV && !invert) {
                    r = writer->writeRows(v.samples, v.rows, v.rowBytes);
                } else {
                    for (int i = 0; i < v.rows && r.isOk(); ++i) {
                        const int src = flipV ? (v.rows - 1 - i) : i;
                        const std::uint8_t* row = v.samples + static_cast<size_t>(src) * v.rowBytes;
                        if (flipH || invert) {
                            std::uint8_t* o = rowBuf.data();
                            if (flipH) {
                                for (std::uint32_t x = 0; x < W; ++x) {
                                    const std::uint8_t* px = row + static_cast<size_t>(W - 1 - x) * static_cast<size_t>(comps);
                                    for (int c = 0; c < comps; ++c) o[static_cast<size_t>(x) * comps + c] = invert ? static_cast<std::uint8_t>(255 - px[c]) : px[c];
                                }
                            } else {
                                for (size_t b = 0; b < rowBytes; ++b) o[b] = static_cast<std::uint8_t>(255 - row[b]);
                            }
                            r = writer->writeRows(o, 1, rowBytes);
                        } else {
                            r = writer->writeRows(row, 1, rowBytes);
                        }
                    }
                }
                writeMsBand = msSince(tw);
                return r;
            };
            s = rast.renderBand(rq, sink, token);
            fs.writeMs += writeMsBand;
            if (s.kind == BackendStatus::Kind::Cancelled) { noteCancel(); fs.cancelLatencyMs = msSince(cancelAt); stats_.push_back(fs); return failOut(s); }
            if (!s.isOk()) return failOut(s);
            ++fs.bands;
            fs.rowsWritten += static_cast<std::uint64_t>(rq.rowCount);
            unitsDone += static_cast<std::uint64_t>(rq.rowCount);
            if (progress) progress(unitsDone, unitsTotal);
            if (opt_.afterBand) opt_.afterBand(static_cast<int>(fileIndex), pg.pageIndex, k);
        }
        s = writer->endPage();
        if (!s.isOk()) return failOut(s);
    }

    for (auto& w : rast.takeWarnings()) warnings_.push_back(std::move(w));
    fs.renderMs = rast.stats().renderMs;
    fs.peakPixmapBytes = rast.stats().peakPixmapBytes;
    rast.close();
    s = writer->finish();
    if (!s.isOk()) { deleteFileBestEffort(tempPath); return s; }
    {
        FileStat outStat;
        if (makeWinFileOps()->stat(tempPath, &outStat).ok) fs.fileBytes = outStat.size;
    }
    writtenHashes_[file.fileName] = writer->pageSampleHashes();
    embeddedIcc_[file.fileName] = !embed.empty();
    embeddedIccSha_[file.fileName] = embed.empty() ? std::string() : Sha256::hashHex(embed.data(), embed.size());
    fs.totalMs = msSince(tStart);
    stats_.push_back(fs);
    return BackendStatus::ok();
}

BackendStatus TiffExportBackend::verifyFile(const ExportPlan& plan, size_t fileIndex, const std::string& tempPath, const CancellationToken& token) {
    const auto t0 = Clock::now();
    if (fileIndex >= plan.files.size()) return BackendStatus::failed("verify.file_index", "File index out of range.");
    const PlannedFile& file = plan.files[fileIndex];
    const ExportSettings& st = settings_;
    TiffReadback rb;
    BackendStatus s = readTiffBack(tempPath, &rb, token);
    if (!s.isOk()) return s.kind == BackendStatus::Kind::Cancelled ? s : BackendStatus::failed("verify.readback", s.message);

    auto bad = [&](const std::string& m) { return BackendStatus::failed("verify.mismatch", m); };
    if (rb.pages.size() != file.planes.size()) return bad("The file has " + std::to_string(rb.pages.size()) + " page(s); " + std::to_string(file.planes.size()) + " were planned.");
    if (rb.bigTiff != (file.container == TiffContainer::BigTiff)) return bad(std::string("Container mismatch: the file is ") + (rb.bigTiff ? "BigTIFF" : "classic TIFF") + ".");
    const auto hit = writtenHashes_.find(file.fileName);
    if (hit == writtenHashes_.end() || hit->second.size() != file.planes.size()) return bad("No record of the written sample hashes for this file.");

    const int spp = samplesPerPixel(st.colorMode);
    const int expectedPhoto = st.colorMode == TiffColorMode::CompositeCmyk ? 5 : st.colorMode == TiffColorMode::CompositeRgb ? 2 : (st.photometric == Photometric::MinIsWhite ? 0 : 1);
    int expectedComp = 1;
    switch (st.compression) {
        case TiffCompression::None: expectedComp = 1; break;
        case TiffCompression::Lzw: case TiffCompression::LzwPredictor: expectedComp = 5; break;
        case TiffCompression::Deflate: case TiffCompression::DeflatePredictor: expectedComp = 8; break;
        case TiffCompression::PackBits: expectedComp = 32773; break;
        default: break;
    }
    const bool expectPredictor = st.compression == TiffCompression::LzwPredictor || st.compression == TiffCompression::DeflatePredictor;
    const bool expectIcc = embeddedIcc_.count(file.fileName) && embeddedIcc_.at(file.fileName);

    for (size_t i = 0; i < rb.pages.size(); ++i) {
        if (token.isCancellationRequested()) return BackendStatus::cancelled();
        const TiffPageReadback& p = rb.pages[i];
        const PlannedPage* pp = findPage(plan, file.planes[i].pageIndex);
        const std::string tag = "Page " + std::to_string(i + 1) + ": ";
        if (!pp) return bad(tag + "not in the plan.");
        if (p.width != pp->raster.widthPx || p.height != pp->raster.heightPx) return bad(tag + "size " + std::to_string(p.width) + "x" + std::to_string(p.height) + " differs from the plan " + std::to_string(pp->raster.widthPx) + "x" + std::to_string(pp->raster.heightPx) + ".");
        if (p.bitsPerSample != 8 || p.samplesPerPixel != spp) return bad(tag + "sample layout differs from the plan.");
        if (p.photometric != expectedPhoto) return bad(tag + "photometric interpretation differs.");
        if (p.compression != expectedComp) return bad(tag + "compression differs.");
        if ((p.predictor == 2) != expectPredictor) return bad(tag + "predictor differs.");
        if (p.planar != 1 || p.orientation != 1) return bad(tag + "planar configuration or orientation differs.");
        if (p.extraSamples != 0) return bad(tag + "unexpected extra samples (alpha).");
        if (st.colorMode == TiffColorMode::CompositeCmyk && p.inkSet != 1) return bad(tag + "InkSet is not CMYK.");
        if (st.colorMode != TiffColorMode::CompositeCmyk && p.inkSet != 0) return bad(tag + "InkSet written for a non-CMYK image.");
        if (p.resolutionUnit != 2 || std::fabs(p.xres - st.dpi) > 0.01 || std::fabs(p.yres - st.dpi) > 0.01) return bad(tag + "resolution differs from " + std::to_string(st.dpi) + " dpi.");
        if ((p.iccProfileBytes > 0) != expectIcc) return bad(tag + (expectIcc ? "the ICC profile is missing." : "an ICC profile is present although none was authorised."));
        if (expectIcc && p.iccSha256 != embeddedIccSha_[file.fileName]) return bad(tag + "the embedded ICC profile differs from the validated one.");
        if (file.planes.size() > 1 && (p.pageNumber != static_cast<int>(i) || p.pageTotal != static_cast<int>(file.planes.size()))) return bad(tag + "PageNumber tag differs.");
        if (p.sampleSha256 != hit->second[i]) return bad(tag + "decoded samples differ from the samples that were written (checksum mismatch).");
        const std::uint64_t want = static_cast<std::uint64_t>(p.width) * p.height * static_cast<std::uint64_t>(spp);
        if (p.decodedBytes != want) return bad(tag + "decoded size is wrong.");
    }
    if (!stats_.empty() && stats_.back().fileName == file.fileName) stats_.back().verifyMs = msSince(t0);
    return BackendStatus::ok();
}

}  // namespace pdffix::pexport
