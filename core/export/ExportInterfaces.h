// ExportInterfaces: the dependency boundary for later phases (Phase 8.1 brief section 14).
//
// These are abstract, Qt-free and expose NO MuPDF, libtiff or Ghostscript types and no ownership of their handles.
// Concrete implementations (Phase 8.2+) live in private translation units; application code and the job framework
// only see these interfaces:
//   IExportBackend      - what ExportJob drives (inspect / export one planned file / verify it). Phase 8.1 tests use fakes.
//   IExportRasterizer   - 8.2: MuPDF-backed band renderer over an immutable snapshot (opens its own context via newMupdfContext).
//   ITiffWriter         - 8.2: libtiff-backed writer; row-oriented so the rasterizer never needs libtiff headers.
//   IGhostscriptRunner  - ON HOLD (8.5 investigation gate): isolated subprocess runner; not packaged, not implemented.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "Cancellation.h"
#include "export/ExportPlanner.h"

namespace pdffix::pexport {

/** One output of a batch export: a planned file and the reserved temporary path it must be written to. */
struct StagedOutput {
    size_t fileIndex = 0;
    std::string finalName;
    std::string tempPath;
};

struct BackendStatus {
    enum class Kind { Ok, Cancelled, Failed } kind = Kind::Ok;
    std::string code;     // stable id for Failed, e.g. "render.failed"
    std::string message;
    static BackendStatus ok() { return {}; }
    static BackendStatus cancelled() { return {Kind::Cancelled, "cancelled", "cancelled"}; }
    static BackendStatus failed(std::string c, std::string m) { return {Kind::Failed, std::move(c), std::move(m)}; }
    bool isOk() const { return kind == Kind::Ok; }
};

using FileProgressFn = std::function<void(std::uint64_t done, std::uint64_t total)>;
/** Progress of a batch export: the file currently receiving data and, when known, its done/total units. */
using BatchProgressFn = std::function<void(size_t fileIndex, std::uint64_t done, std::uint64_t total)>;

class IExportBackend {
public:
    virtual ~IExportBackend() = default;
    /** Reads page boxes and the ink inventory from the immutable snapshot. Must not modify it. */
    virtual BackendStatus inspect(const std::string& snapshotPdfPath, const ExportSettings& settings, DocumentFacts* facts,
                                  const CancellationToken& token) = 0;
    /** Produces plan.files[fileIndex] at tempPath (a path in the job's owned temp directory). Poll `token` at band boundaries. */
    virtual BackendStatus exportFile(const ExportPlan& plan, size_t fileIndex, const std::string& tempPath, const CancellationToken& token,
                                     const FileProgressFn& progress) = 0;
    /**
     * Produces several planned files in one call (Phase 8.3). Plate export renders every page ONCE and streams each
     * selected ink channel to its own open writer, which is impossible file by file. The default implementation calls
     * exportFile for each output in order, so backends that only implement exportFile keep their behaviour.
     */
    virtual BackendStatus exportFiles(const ExportPlan& plan, const std::vector<StagedOutput>& outputs, const CancellationToken& token,
                                      const BatchProgressFn& progress) {
        for (const auto& o : outputs) {
            if (token.isCancellationRequested()) return BackendStatus::cancelled();
            BackendStatus s = exportFile(plan, o.fileIndex, o.tempPath, token,
                                         [&](std::uint64_t d, std::uint64_t t) { if (progress) progress(o.fileIndex, d, t); });
            if (!s.isOk()) return s;
        }
        return BackendStatus::ok();
    }
    /** Independent read-back verification of the staged file (dimensions, page count, samples...). */
    virtual BackendStatus verifyFile(const ExportPlan& plan, size_t fileIndex, const std::string& tempPath, const CancellationToken& token) = 0;
    /** Non-fatal conditions found while exporting (e.g. untagged output, overprint not simulated). Drained by the job after each file. */
    virtual std::vector<ExportIssue> takeWarnings() { return {}; }
};

// ---- 8.2 boundary (implemented in Phase 8.2: ExportRasterizer.cpp, TiffWriter.cpp) ----
struct BandRequest {
    int pageIndex = 0;
    PageBoxKind box = PageBoxKind::Crop;   // the box to render (Crop for pages exported through an adjusted copy)
    double dpi = 300;
    std::uint32_t expectedWidthPx = 0, expectedHeightPx = 0;  // planner's raster size; the rasterizer verifies it agrees with MuPDF
    int firstRow = 0, rowCount = 0;        // interior rows of the (mirror-free) raster; overlap is rendered internally and discarded
    int overlapRows = 0;
    Antialias antialias = Antialias::On;
    TiffColorMode colorMode = TiffColorMode::CompositeCmyk;
    bool requireVerifiedBanded = false;    // when true, rasterizer enforces VerifiedBanded safe envelope & overlap >= 16
    bool requireExactBanded = false;       // Phase 8.3 (1-bit output): additionally only flat-fill content, whose banded render
                                           // is binary-identical to a full-page render; anything else is refused
    std::vector<InkIdentity> inks;         // informational (Plates): the inks the caller will extract. Every declared spot is
                                           // always rendered as its own plate (see TiffExportBackend.cpp), never only these.
};

/** A view of rendered rows. Valid only during the sink call: the rasterizer owns the pixmap (zero-copy, one band in memory). */
struct BandView {
    const std::uint8_t* samples = nullptr;  // rows * rowBytes interleaved 8-bit samples, top row first
    std::uint32_t widthPx = 0;
    int rows = 0;
    int components = 0;
    size_t rowBytes = 0;
    int firstRow = 0;                       // raster row index of samples[0]
    // Ink identity of every component, read from the page's separation metadata (never inferred from position):
    // component i < 4 is processChannels[i]; component 4 + j is the spot named (*spotNames)[j].
    const std::vector<std::string>* spotNames = nullptr;  // nullptr when the band has no spot components
};
using BandSink = std::function<BackendStatus(const BandView&)>;

class IExportRasterizer {
public:
    virtual ~IExportRasterizer() = default;
    /** Opens the immutable snapshot on the rasterizer's OWN fz_context (newMupdfContext). Never shares the viewer's context. */
    virtual BackendStatus open(const std::string& snapshotPdfPath, const ExportSettings& settings, const CancellationToken& token) = 0;
    /** Page boxes, rotation, UserUnit and the per-page ink declarations of the whole document. */
    virtual BackendStatus facts(DocumentFacts* out, const CancellationToken& token) = 0;
    /** Renders one band and hands it to `sink`; returns the sink's status if it fails. Polls `token` before rendering. */
    virtual BackendStatus renderBand(const BandRequest& request, const BandSink& sink, const CancellationToken& token) = 0;
    virtual void close() = 0;  // idempotent; releases every MuPDF object
};

struct TiffFileSpec {
    TiffContainer container = TiffContainer::Classic;  // resolved, never Auto
    TiffCompression compression = TiffCompression::Lzw;
    int bitsPerSample = 8, samplesPerPixel = 1;
    Photometric photometric = Photometric::MinIsBlack;  // Gray/Plates; ignored for RGB and CMYK
    TiffColorMode colorMode = TiffColorMode::CompositeCmyk;
    bool multiPage = false;                            // writes SubFileType=page and PageNumber on every directory
    std::string software;                              // Software tag; empty = not written
};
struct TiffPageSpec {
    std::uint32_t widthPx = 0, heightPx = 0;
    double dpi = 300;
    std::vector<std::uint8_t> iccProfile;              // empty unless embedding was authorised (policy D10)
    std::string pageName;                              // optional PageName tag (ASCII/UTF-8)
    std::string inkName;                               // optional original ink name (Plates: ImageDescription "Ink: <name>")
    std::string description;                           // optional further ImageDescription text, appended after " | "
    int pageNumber = 0, pageTotal = 0;                 // 0-based position inside this file / pages in this file (multiPage only)
};

class ITiffWriter {
public:
    virtual ~ITiffWriter() = default;
    virtual BackendStatus begin(const std::string& path, const TiffFileSpec& spec) = 0;  // creates a NEW file; never overwrites
    virtual BackendStatus beginPage(const TiffPageSpec& page) = 0;
    virtual BackendStatus writeRows(const std::uint8_t* rows, int rowCount, size_t rowBytes) = 0;
    virtual BackendStatus endPage() = 0;
    virtual BackendStatus finish() = 0;   // writes the last directory, flushes to disk and closes; reports I/O errors
    virtual void abort() = 0;             // closes without finishing; caller deletes the partial file. Idempotent.
    /** SHA-256 (lower-case hex) of the raw sample rows given to writeRows for each completed page, in order. */
    virtual std::vector<std::string> pageSampleHashes() const = 0;
};

struct ProcessResult {
    int exitCode = -1;
    bool timedOut = false;
    bool cancelled = false;
    std::string stdoutText, stderrText;
};
class IGhostscriptRunner {  // ON HOLD
public:
    virtual ~IGhostscriptRunner() = default;
    virtual BackendStatus run(const std::vector<std::string>& args, unsigned timeoutMs, const CancellationToken& token, ProcessResult* out) = 0;
};

}  // namespace pdffix::pexport
