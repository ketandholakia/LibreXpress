#include "export/TiffExportBackend.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <sstream>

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
    if (s.bitDepth == TiffBitDepth::Bits1 && s.colorMode != TiffColorMode::Plates && s.colorMode != TiffColorMode::Gray)
        v.push_back(err("unsupported.one_bit", "1-bit TIFF is only supported for Plates and Gray."));
    if (s.compression == TiffCompression::CcittG4 && s.bitDepth != TiffBitDepth::Bits1)
        v.push_back(err("unsupported.ccitt", "CCITT G4 is only valid for 1-bit output."));
    if (s.colorMode != TiffColorMode::Plates && s.polarity == Polarity::Negative)
        v.push_back(err("unsupported.negative_composite", "Negative polarity is reserved for plate output; composite images are never inverted."));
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
    if (settings_.colorMode == TiffColorMode::Plates) {
        // Plate output is always produced by the batch path (one render, many writers); a single file is a batch of one.
        std::vector<StagedOutput> one;
        one.push_back({fileIndex, plan.files[fileIndex].fileName, tempPath});
        return exportPlates(plan, one, token,
                            [&](size_t, std::uint64_t d, std::uint64_t t) { if (progress) progress(d, t); });
    }
    const auto tStart = Clock::now();
    if (!inspected_) return BackendStatus::failed("backend.state", "exportFile was called before inspect().");
    if (fileIndex >= plan.files.size()) return BackendStatus::failed("backend.file_index", "File index out of range.");
    if (plan.source.path != snapshotPath_) return BackendStatus::failed("backend.snapshot", "The plan does not belong to the inspected snapshot.");
    const PlannedFile& file = plan.files[fileIndex];
    const ExportSettings& st = settings_;
    if (file.planes.empty()) return BackendStatus::failed("backend.empty_file", "The planned file has no pages.");
    if (token.isCancellationRequested()) return BackendStatus::cancelled();
    if (st.colorMode != TiffColorMode::Plates && st.compositeInks.technicalInks == SpotFoldPolicy::FoldIntoComposite) {
        std::vector<std::string> techList;
        std::string techNames;
        for (const auto& name : plan.compositeFolded) {
            if (name == "Cyan" || name == "Magenta" || name == "Yellow" || name == "Black") continue;
            if (classifyInk(name) != InkCategory::Spot) {
                techList.push_back(name);
                if (!techNames.empty()) techNames += ", ";
                techNames += name;
            }
        }
        if (!techList.empty()) {
            std::vector<int> pageIndices;
            pageIndices.reserve(plan.pages.size());
            for (const auto& pp : plan.pages) pageIndices.push_back(pp.pageIndex);
            const std::string expectedKey = computeTechnicalInkFoldKey(st, plan.source, pageIndices, techList);
            if (!st.compositeInks.acknowledgeTechnicalInkFold ||
                st.compositeInks.acknowledgedTechnicalFoldKey != expectedKey) {
                return BackendStatus::failed("ink.technical_fold_unacknowledged",
                    "Composite output will convert the following technical inks into composite channels: " + techNames +
                        ". Use separation TIFF if these inks must remain independent printing plates.");
            }
        }
    }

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

    const bool oneBit = st.colorMode == TiffColorMode::Gray && st.bitDepth == TiffBitDepth::Bits1;
    // ---- ICC embedding decision: only a profile that describes the actual output pixels ---------------------------------------
    const RasterColorInfo& ci = rast.colorInfo();
    std::vector<std::uint8_t> embed;
    if (st.color.embedding == IccEmbeddingPolicy::EmbedIfValidated) {
        if (ci.profileDescribesPixels && !ci.profile.empty() && !(st.colorMode == TiffColorMode::Gray && (st.photometric == Photometric::MinIsWhite || oneBit))) {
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
    spec.bitsPerSample = oneBit ? 1 : 8;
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
    const bool invert = !oneBit && st.colorMode == TiffColorMode::Gray && st.photometric == Photometric::MinIsWhite;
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
        const size_t packedRowBytes = oneBit ? (static_cast<size_t>(W) + 7) / 8 : rowBytes;
        std::vector<std::uint8_t> rowBuf;
        if (oneBit || flipH || invert) {
            if (st.limits.maxMemoryBytes != 0 && packedRowBytes > st.limits.maxMemoryBytes)
                return failOut(BackendStatus::failed("render.out_of_memory", "Row transform buffer exceeds memory limit."));
            try {
                rowBuf.resize(packedRowBytes);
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
                if (oneBit) {
                    const Photometric photo = st.photometric;
                    const Polarity polarity = st.polarity;
                    const int threshold = st.thresholdPercent;
                    for (int i = 0; i < v.rows && r.isOk(); ++i) {
                        if (token.isCancellationRequested()) { r = BackendStatus::cancelled(); break; }
                        const int src = flipV ? (v.rows - 1 - i) : i;
                        const std::uint8_t* row = v.samples + static_cast<size_t>(src) * v.rowBytes;
                        std::uint8_t* out = rowBuf.data();
                        std::memset(out, 0, packedRowBytes);
                        for (std::uint32_t x = 0; x < W; ++x) {
                            const std::uint32_t sx = flipH ? (W - 1 - x) : x;
                            // MuPDF Gray pixmap has 0 = black (100% ink), 255 = white (0% ink).
                            const std::uint8_t cov = static_cast<std::uint8_t>(255u - row[sx]);
                            if (storedBitForInk(outputCoverageIsInk(outputCoverageFor(cov, polarity), threshold), photo))
                                out[x >> 3] |= static_cast<std::uint8_t>(0x80u >> (x & 7));
                        }
                        r = writer->writeRows(out, 1, packedRowBytes);
                    }
                } else if (!flipH && !flipV && !invert) {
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

// =============================================================================================================================
// Phase 8.3: separation (plate) batch export
//
// One rendering pass per bounded group of outputs: every page of the group is rendered ONCE (all declared separations as
// spot planes) and each band is split by ink channel into the open plate writers. Rendering once per ink would multiply
// render time and re-run the adaptive strategy per ink. Outputs beyond limits.maxOpenWriters are processed in passes;
// every pass renders with identical parameters, so coverage is deterministic and passes are pixel-identical.
// =============================================================================================================================
namespace {

struct PlateSlot {
    size_t fileIndex = 0;
    const PlannedFile* file = nullptr;
    std::string tempPath;
    std::unique_ptr<ITiffWriter> writer;
    std::vector<std::uint8_t> rowBuf;   // one packed output row
};

struct PlaneCtx {
    const InkIdentity* ink = nullptr;
    bool blank = false;
    bool needsPage = false;
    bool began = false;
};

/** Component index of `ink` inside a rendered band: 0..3 process, 4+position for a spot matched by EXACT name (from the
 *  band's separation metadata, never by position alone). `declared=false` => the ink is not declared on this page. */
int componentFor(const InkIdentity& ink, const std::vector<std::string>* spotNames, bool* declared) {
    *declared = true;
    if (ink.isProcess()) {
        switch (ink.channel) {
            case ProcessChannel::Cyan: return 0;
            case ProcessChannel::Magenta: return 1;
            case ProcessChannel::Yellow: return 2;
            case ProcessChannel::Black: return 3;
            case ProcessChannel::None: break;
        }
    }
    if (spotNames)
        for (size_t i = 0; i < spotNames->size(); ++i)
            if ((*spotNames)[i] == ink.name) return 4 + static_cast<int>(i);
    *declared = false;
    return -1;
}

}  // namespace

BackendStatus TiffExportBackend::exportFiles(const ExportPlan& plan, const std::vector<StagedOutput>& outputs, const CancellationToken& token,
                                             const BatchProgressFn& progress) {
    if (settings_.colorMode != TiffColorMode::Plates) return IExportBackend::exportFiles(plan, outputs, token, progress);
    return exportPlates(plan, outputs, token, progress);
}

BackendStatus TiffExportBackend::exportPlates(const ExportPlan& plan, const std::vector<StagedOutput>& outputs, const CancellationToken& token,
                                              const BatchProgressFn& progress) {
    const auto tStart = Clock::now();
    if (!inspected_) return BackendStatus::failed("backend.state", "exportFiles was called before inspect().");
    if (plan.source.path != snapshotPath_) return BackendStatus::failed("backend.snapshot", "The plan does not belong to the inspected snapshot.");
    const ExportSettings& st = settings_;
    if (outputs.empty()) return BackendStatus::failed("backend.empty_batch", "No outputs were staged.");
    for (const auto& o : outputs) {
        if (o.fileIndex >= plan.files.size()) return BackendStatus::failed("backend.file_index", "File index out of range.");
        const PlannedFile& f = plan.files[o.fileIndex];
        if (f.planes.empty()) return BackendStatus::failed("backend.empty_file", "The planned file has no pages.");
        if (f.fileName != o.finalName) return BackendStatus::failed("backend.plan", "The staged name does not match the plan.");
    }
    if (token.isCancellationRequested()) return BackendStatus::cancelled();

    // ---- pages, geometry (union over all outputs, one shared adjusted copy) ---------------------------------------------------
    std::vector<const PlannedPage*> pageOrder;
    std::vector<AdjustedPageBox> adjust;
    auto pageSeen = [&](int idx) {
        for (const auto* p : pageOrder)
            if (p->pageIndex == idx) return true;
        return false;
    };
    for (const auto& o : outputs)
        for (const auto& pl : plan.files[o.fileIndex].planes) {
            const PlannedPage* pp = findPage(plan, pl.pageIndex);
            if (!pp) return BackendStatus::failed("backend.plan", "A planned plane refers to an unplanned page.");
            if (!pageSeen(pl.pageIndex)) {
                pageOrder.push_back(pp);
                if (pp->box.requiresAdjustedCropBox) adjust.push_back({pp->pageIndex, pp->box.rect});
            }
        }

    // ---- adjusted copy (owned temp file, always removed; anchored at the first staged path's directory) ------------------------
    TempGuard adjGuard;
    std::string sourcePath = snapshotPath_;
    if (!adjust.empty()) {
        adjGuard.path = outputs.front().tempPath + ".adjusted.pdf";
        BackendStatus a = makeBoxAdjustedPdf(snapshotPath_, adjGuard.path, adjust, token);
        if (!a.isOk()) return a;
        sourcePath = adjGuard.path;
        FileStat adjStat;
        if (makeWinFileOps()->stat(adjGuard.path, &adjStat).ok) adjPdfBytes_ = adjStat.size;
    }

    MupdfRasterizer rast;
    BackendStatus s = rast.open(sourcePath, st, token);
    if (!s.isOk()) return s;
    for (auto& w : rast.takeWarnings()) warnings_.push_back(std::move(w));

    // No ICC on plate files: raw coverage is not colorimetric; ink identity lives in ImageDescription + the manifest.
    auto failOut = [&](BackendStatus b) {
        rast.close();
        return b;
    };

    const bool flipH = st.mirror.horizontal, flipV = st.mirror.vertical;
    const bool oneBit = st.bitDepth == TiffBitDepth::Bits1;
    const Photometric photo = st.photometric;
    const Polarity polarity = st.polarity;
    const int threshold = st.thresholdPercent;
    const bool diagnosticBanding = opt_.allowDiagnosticBanding && (opt_.bandRowsOverride > 0 || opt_.overlapRowsOverride >= 0);
    const int maxOpenWriters = st.limits.maxOpenWriters > 0 ? std::max(1, st.limits.maxOpenWriters) : 1;
    const std::uint64_t peakPixmap0 = rast.stats().peakPixmapBytes;
    double renderMsAccum = 0;
    (void)peakPixmap0;

    for (size_t first = 0; first < outputs.size(); first += static_cast<size_t>(maxOpenWriters)) {
        const size_t last = std::min(outputs.size(), first + static_cast<size_t>(maxOpenWriters));
        std::vector<PlateSlot> slots;
        for (size_t i = first; i < last; ++i) {
            PlateSlot slot;
            slot.fileIndex = outputs[i].fileIndex;
            slot.file = &plan.files[slot.fileIndex];
            slot.tempPath = outputs[i].tempPath;
            TiffFileSpec spec;
            spec.container = slot.file->container;
            spec.compression = st.compression;
            spec.bitsPerSample = oneBit ? 1 : 8;
            spec.samplesPerPixel = 1;
            spec.photometric = photo;
            spec.colorMode = TiffColorMode::Plates;
            spec.multiPage = slot.file->planes.size() > 1;
            spec.software = opt_.software;
            slot.writer = makeTiffWriter(opt_.writeFaults);
            if (!slot.writer) return failOut(BackendStatus::failed("tiff.unavailable", "This build has no libtiff."));
            s = slot.writer->begin(slot.tempPath, spec);
            if (!s.isOk()) return failOut(s);
            slots.push_back(std::move(slot));
        }
        auto closeSlots = [&]() {
            for (auto& slot : slots) if (slot.writer) slot.writer->abort();
            slots.clear();
        };

        // pages of this pass, ascending plan order
        std::vector<const PlannedPage*> passPages;
        auto passPageSeen = [&](int idx) {
            for (const auto* p : passPages)
                if (p->pageIndex == idx) return true;
            return false;
        };
        for (auto& slot : slots)
            for (const auto& pl : slot.file->planes) {
                const PlannedPage* pp = findPage(plan, pl.pageIndex);
                if (!passPageSeen(pl.pageIndex)) passPages.push_back(pp);
            }

        for (const PlannedPage* pg : passPages) {
            if (token.isCancellationRequested()) return failOut(BackendStatus::cancelled());
            const std::uint32_t W = pg->raster.widthPx, H = pg->raster.heightPx;

            std::vector<PlaneCtx> ctx(slots.size());
            for (size_t i = 0; i < slots.size(); ++i) {
                for (const auto& pl : slots[i].file->planes) {
                    if (pl.pageIndex != pg->pageIndex) continue;
                    ctx[i].needsPage = true;
                    ctx[i].blank = pl.blank;
                    ctx[i].ink = pl.inkIndex >= 0 && static_cast<size_t>(pl.inkIndex) < plan.outputInks.size()
                                     ? &plan.outputInks[static_cast<size_t>(pl.inkIndex)] : nullptr;
                    if (!ctx[i].ink) return failOut(BackendStatus::failed("backend.plan", "A planned plane has no ink identity."));
                    break;
                }
            }

            const std::size_t packedRowBytes = oneBit ? (static_cast<std::size_t>(W) + 7) / 8 : static_cast<std::size_t>(W);
            int pageNumberSoFar = 0;
            for (size_t i = 0; i < slots.size(); ++i) {
                if (!ctx[i].needsPage) continue;
                const int number = static_cast<int>(std::count_if(slots[i].file->planes.begin(), slots[i].file->planes.end(),
                                                                  [&](const PlannedPlane& p) { return p.pageIndex < pg->pageIndex; }));
                pageNumberSoFar = number;
                try {
                    slots[i].rowBuf.resize(packedRowBytes);
                } catch (const std::bad_alloc&) {
                    return failOut(BackendStatus::failed("render.out_of_memory", "Out of memory allocating a plate row buffer."));
                }
                TiffPageSpec ps;
                ps.widthPx = W;
                ps.heightPx = H;
                ps.dpi = st.dpi;
                ps.inkName = ctx[i].ink->name;  // EXACT original name, into ImageDescription ("Ink: <name>")
                {
                    // Threshold rule recorded in the file itself for 1-bit output (amendment A1).
                    std::ostringstream d;
                    if (oneBit) {
                        d << "1-bit Threshold - Not Screened; ink iff coverage*100/255 >= " << threshold
                          << "; polarity " << toString(polarity) << "; photometric " << toString(photo);
                    } else {
                        d << "coverage 0..255 (0 = no ink, 255 = solid ink); polarity " << toString(polarity)
                          << "; photometric " << toString(photo);
                    }
                    ps.description = d.str();
                }
                ps.pageName = "Page " + std::to_string(pg->pageIndex + 1);
                ps.pageNumber = number;
                ps.pageTotal = static_cast<int>(slots[i].file->planes.size());
                s = slots[i].writer->beginPage(ps);
                if (!s.isOk()) return failOut(s);
                ctx[i].began = true;
            }
            (void)pageNumberSoFar;

            // Blank plates (ink absent on this page, WriteBlankPlates): coverage 0 everywhere, transformed like any row.
            auto writeBlankPage = [&](size_t i) -> BackendStatus {
                const int rowsPerCall = static_cast<int>(std::max<std::uint64_t>(1, 262144 / std::max<std::size_t>(packedRowBytes, 1)));
                std::vector<std::uint8_t> chunk;
                if (!oneBit) {
                    const std::uint8_t paper = storedSampleForCoverage(0, photo, polarity);
                    chunk.assign(static_cast<size_t>(rowsPerCall) * packedRowBytes, paper);
                } else {
                    const bool ink = outputCoverageIsInk(outputCoverageFor(0, polarity), threshold);
                    const std::uint8_t byte = storedBitForInk(ink, photo) ? 0xFF : 0x00;
                    chunk.assign(static_cast<size_t>(rowsPerCall) * packedRowBytes, byte);
                    if (byte != 0 && (W & 7u) != 0) {
                        const std::uint8_t tailMask = static_cast<std::uint8_t>(0xFFu << (8u - (W & 7u)));
                        for (int r = 0; r < rowsPerCall; ++r) {
                            chunk[static_cast<size_t>(r + 1) * packedRowBytes - 1] &= tailMask;
                        }
                    }
                }
                for (int done = 0; done < static_cast<int>(H); done += rowsPerCall) {
                    const int rows = std::min(rowsPerCall, static_cast<int>(H) - done);
                    BackendStatus b = slots[i].writer->writeRows(chunk.data(), rows, packedRowBytes);
                    if (!b.isOk()) return b;
                }
                return BackendStatus::ok();
            };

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
                bandRows = static_cast<int>(std::min<std::uint32_t>(H, 2000000000U));
                overlap = 0;
            }
            const int nBands = static_cast<int>((H + static_cast<std::uint32_t>(bandRows) - 1) / static_cast<std::uint32_t>(bandRows));
            const bool requireExact = oneBit && nBands > 1;  // banded 1-bit is only exact for flat fills (the planner normally refuses)

            bool anyRendered = false;
            for (size_t i = 0; i < slots.size(); ++i) {
                if (!ctx[i].needsPage) continue;
                if (!ctx[i].blank) { anyRendered = true; continue; }
                BackendStatus b = writeBlankPage(i);
                if (!b.isOk()) return failOut(b);
            }

            if (anyRendered) {
                const auto passRender0 = Clock::now();
                std::vector<int> pageBandRows(slots.size(), 0);  // rows already written per slot (progress only)
                for (int k = 0; k < nBands; ++k) {
                    if (token.isCancellationRequested()) return failOut(BackendStatus::cancelled());
                    const int band = flipV ? (nBands - 1 - k) : k;
                    BandRequest rq;
                    rq.pageIndex = pg->pageIndex;
                    rq.box = renderBox(*pg);
                    rq.dpi = st.dpi;
                    rq.expectedWidthPx = W;
                    rq.expectedHeightPx = H;
                    rq.firstRow = band * bandRows;
                    rq.rowCount = std::min<int>(bandRows, static_cast<int>(H) - rq.firstRow);
                    rq.overlapRows = overlap;
                    rq.antialias = st.separationAntialias;
                    rq.colorMode = TiffColorMode::Plates;
                    rq.requireVerifiedBanded = requireVerified && (nBands > 1);
                    rq.requireExactBanded = requireExact;
                    auto sink = [&](const BandView& v) -> BackendStatus {
                        for (size_t i = 0; i < slots.size(); ++i) {
                            if (!ctx[i].needsPage || ctx[i].blank) continue;
                            bool declared = false;
                            const int comp = componentFor(*ctx[i].ink, v.spotNames, &declared);
                            ITiffWriter* w = slots[i].writer.get();
                            std::uint8_t* out = slots[i].rowBuf.data();
                            for (int r = 0; r < v.rows; ++r) {
                                // vertical mirror reverses the ROW ORDER inside the band (a full-page band is the
                                // whole raster; with several bands the band order is reversed by the caller)
                                const int src = flipV ? (v.rows - 1 - r) : r;
                                const std::uint8_t* row = v.samples + static_cast<size_t>(src) * v.rowBytes;
                                if (oneBit) {
                                    std::memset(out, 0, packedRowBytes);
                                    for (std::uint32_t x = 0; x < W; ++x) {
                                        // the SAME horizontal mirror as the 8-bit path: the source column is reversed,
                                        // the destination packed bit stays in natural left-to-right order
                                        const std::uint32_t sx = flipH ? (W - 1 - x) : x;
                                        const std::uint8_t cov = declared ? row[static_cast<size_t>(sx) * static_cast<size_t>(v.components) + static_cast<size_t>(comp)] : 0;
                                        if (storedBitForInk(outputCoverageIsInk(outputCoverageFor(cov, polarity), threshold), photo))
                                            out[x >> 3] |= static_cast<std::uint8_t>(0x80u >> (x & 7));
                                    }
                                } else if (declared) {
                                    const std::uint8_t* srcPx = row + static_cast<size_t>(comp);
                                    if (!flipH) {
                                        for (std::uint32_t x = 0; x < W; ++x)
                                            out[x] = storedSampleForCoverage(srcPx[static_cast<size_t>(x) * static_cast<size_t>(v.components)], photo, polarity);
                                    } else {
                                        for (std::uint32_t x = 0; x < W; ++x)
                                            out[x] = storedSampleForCoverage(srcPx[static_cast<size_t>(W - 1 - x) * static_cast<size_t>(v.components)], photo, polarity);
                                    }
                                } else {
                                    const std::uint8_t paper = storedSampleForCoverage(0, photo, polarity);
                                    std::memset(out, paper, packedRowBytes);
                                }
                                BackendStatus b = w->writeRows(out, 1, packedRowBytes);
                                if (!b.isOk()) return b;
                            }
                            pageBandRows[i] += v.rows;
                        }
                        return BackendStatus::ok();
                    };
                    s = rast.renderBand(rq, sink, token);
                    if (s.kind == BackendStatus::Kind::Cancelled) return failOut(s);
                    if (!s.isOk()) return failOut(s);
                    if (opt_.afterBand) {
                        for (size_t i = 0; i < slots.size(); ++i)
                            if (ctx[i].needsPage && !ctx[i].blank) { opt_.afterBand(static_cast<int>(outputs[first + i].fileIndex), pg->pageIndex, k); break; }
                    }
                    if (progress) {
                        for (size_t i = 0; i < slots.size(); ++i)
                            if (ctx[i].needsPage && !ctx[i].blank)
                                progress(outputs[first + i].fileIndex, static_cast<std::uint64_t>(pageBandRows[i]), static_cast<std::uint64_t>(H));
                    }
                }
                renderMsAccum += msSince(passRender0);
            }

            for (size_t i = 0; i < slots.size(); ++i) {
                if (!ctx[i].began) continue;
                BackendStatus b = slots[i].writer->endPage();
                if (!b.isOk()) return failOut(b);
            }
        }

        for (auto& slot : slots) {
            if (token.isCancellationRequested()) return failOut(BackendStatus::cancelled());
            s = slot.writer->finish();
            if (!s.isOk()) {
                deleteFileBestEffort(slot.tempPath);
                return failOut(s);
            }
            FileStat outStat;
            ExportFileStats fs;
            fs.fileName = slot.file->fileName;
            fs.pages = static_cast<int>(slot.file->planes.size());
            fs.usedStrategy = plan.selectedStrategy;
            fs.renderMs = renderMsAccum;
            fs.totalMs = msSince(tStart);
            if (makeWinFileOps()->stat(slot.tempPath, &outStat).ok) fs.fileBytes = outStat.size;
            writtenHashes_[slot.file->fileName] = slot.writer->pageSampleHashes();
            embeddedIcc_[slot.file->fileName] = false;
            embeddedIccSha_[slot.file->fileName] = std::string();
            stats_.push_back(fs);
        }
        closeSlots();
    }

    for (auto& w : rast.takeWarnings()) warnings_.push_back(std::move(w));
    peakPixmapBytes_ = std::max(peakPixmapBytes_, rast.stats().peakPixmapBytes);
    rast.close();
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
    const int wantBps = st.bitDepth == TiffBitDepth::Bits1 ? 1 : 8;
    const int expectedPhoto = st.colorMode == TiffColorMode::CompositeCmyk ? 5 : st.colorMode == TiffColorMode::CompositeRgb ? 2 : (st.photometric == Photometric::MinIsWhite ? 0 : 1);
    int expectedComp = 1;
    switch (st.compression) {
        case TiffCompression::None: expectedComp = 1; break;
        case TiffCompression::Lzw: case TiffCompression::LzwPredictor: expectedComp = 5; break;
        case TiffCompression::Deflate: case TiffCompression::DeflatePredictor: expectedComp = 8; break;
        case TiffCompression::PackBits: expectedComp = 32773; break;
        case TiffCompression::CcittG4: expectedComp = 4; break;
        default: break;
    }
    const bool expectPredictor = st.compression == TiffCompression::LzwPredictor || st.compression == TiffCompression::DeflatePredictor;
    const bool expectIcc = embeddedIcc_.count(file.fileName) && embeddedIcc_.at(file.fileName);
    // Plate identity: the file must carry the EXACT original ink name at the start of ImageDescription.
    std::string wantInkDesc;
    if (st.colorMode == TiffColorMode::Plates && !file.planes.empty() && file.planes.front().inkIndex >= 0 &&
        static_cast<size_t>(file.planes.front().inkIndex) < plan.outputInks.size())
        wantInkDesc = "Ink: " + plan.outputInks[static_cast<size_t>(file.planes.front().inkIndex)].name;

    for (size_t i = 0; i < rb.pages.size(); ++i) {
        if (token.isCancellationRequested()) return BackendStatus::cancelled();
        const TiffPageReadback& p = rb.pages[i];
        const PlannedPage* pp = findPage(plan, file.planes[i].pageIndex);
        const std::string tag = "Page " + std::to_string(i + 1) + ": ";
        if (!pp) return bad(tag + "not in the plan.");
        if (p.width != pp->raster.widthPx || p.height != pp->raster.heightPx) return bad(tag + "size " + std::to_string(p.width) + "x" + std::to_string(p.height) + " differs from the plan " + std::to_string(pp->raster.widthPx) + "x" + std::to_string(pp->raster.heightPx) + ".");
        if (p.bitsPerSample != wantBps || p.samplesPerPixel != spp) return bad(tag + "sample layout differs from the plan.");
        if (p.photometric != expectedPhoto) return bad(tag + "photometric interpretation differs.");
        if (p.compression != expectedComp) return bad(tag + "compression differs.");
        if ((p.predictor == 2) != expectPredictor) return bad(tag + "predictor differs.");
        if (p.planar != 1 || p.orientation != 1) return bad(tag + "planar configuration or orientation differs.");
        if (wantBps == 1 && p.fillOrder != 1)
            return bad(tag + "FillOrder is not 1 (MSB2LSB).");
        if (p.extraSamples != 0) return bad(tag + "unexpected extra samples (alpha).");
        if (st.colorMode == TiffColorMode::CompositeCmyk && p.inkSet != 1) return bad(tag + "InkSet is not CMYK.");
        if (st.colorMode != TiffColorMode::CompositeCmyk && p.inkSet != 0) return bad(tag + "InkSet written for a non-CMYK image.");
        if (p.resolutionUnit != 2 || std::fabs(p.xres - st.dpi) > 0.01 || std::fabs(p.yres - st.dpi) > 0.01) return bad(tag + "resolution differs from " + std::to_string(st.dpi) + " dpi.");
        if ((p.iccProfileBytes > 0) != expectIcc) return bad(tag + (expectIcc ? "the ICC profile is missing." : "an ICC profile is present although none was authorised."));
        if (expectIcc && p.iccSha256 != embeddedIccSha_[file.fileName]) return bad(tag + "the embedded ICC profile differs from the validated one.");
        if (!wantInkDesc.empty() && p.description.rfind(wantInkDesc, 0) != 0)
            return bad(tag + "ImageDescription does not start with the exact ink name ('" + p.description + "' instead of '" + wantInkDesc + "').");
        if (file.planes.size() > 1 && (p.pageNumber != static_cast<int>(i) || p.pageTotal != static_cast<int>(file.planes.size()))) return bad(tag + "PageNumber tag differs.");
        if (p.sampleSha256 != hit->second[i]) return bad(tag + "decoded samples differ from the samples that were written (checksum mismatch).");
        const std::uint64_t want = wantBps == 1
            ? ((static_cast<std::uint64_t>(p.width) + 7) / 8) * static_cast<std::uint64_t>(p.height)
            : static_cast<std::uint64_t>(p.width) * p.height * static_cast<std::uint64_t>(spp);
        if (p.decodedBytes != want) return bad(tag + "decoded size is wrong.");
    }
    if (!stats_.empty() && stats_.back().fileName == file.fileName) stats_.back().verifyMs = msSince(t0);
    return BackendStatus::ok();
}

}  // namespace pdffix::pexport
