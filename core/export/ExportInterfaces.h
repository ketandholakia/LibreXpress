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

class IExportBackend {
public:
    virtual ~IExportBackend() = default;
    /** Reads page boxes and the ink inventory from the immutable snapshot. Must not modify it. */
    virtual BackendStatus inspect(const std::string& snapshotPdfPath, const ExportSettings& settings, DocumentFacts* facts,
                                  const CancellationToken& token) = 0;
    /** Produces plan.files[fileIndex] at tempPath (a path in the job's owned temp directory). Poll `token` at band boundaries. */
    virtual BackendStatus exportFile(const ExportPlan& plan, size_t fileIndex, const std::string& tempPath, const CancellationToken& token,
                                     const FileProgressFn& progress) = 0;
    /** Independent read-back verification of the staged file (dimensions, page count, samples...). */
    virtual BackendStatus verifyFile(const ExportPlan& plan, size_t fileIndex, const std::string& tempPath, const CancellationToken& token) = 0;
};

// ---- 8.2 boundary (declared, not implemented in 8.1) ----
struct BandRequest {
    int pageIndex = 0;
    PageBoxKind box = PageBoxKind::Crop;
    double dpi = 300;
    int firstRow = 0, rowCount = 0;   // rows of the (mirror-free) raster; overlap handled by the implementation
    Antialias antialias = Antialias::On;
    TiffColorMode colorMode = TiffColorMode::CompositeCmyk;
    std::vector<InkIdentity> inks;    // for Plates: planes to return, in this order
};
struct BandResult {
    std::uint32_t widthPx = 0;
    int rows = 0;
    int components = 0;               // interleaved 8-bit components per pixel, or planes concatenated when planar
    bool planar = false;
    std::vector<std::uint8_t> samples;   // 8-bit coverage/colour exactly as rendered; policy conversion happens in the writer stage
};

class IExportRasterizer {
public:
    virtual ~IExportRasterizer() = default;
    virtual BackendStatus open(const std::string& snapshotPdfPath, const ExportSettings& settings, const CancellationToken& token) = 0;
    virtual BackendStatus facts(DocumentFacts* out) = 0;
    virtual BackendStatus renderBand(const BandRequest& request, BandResult* out, const CancellationToken& token) = 0;
    virtual void close() = 0;  // idempotent
};

struct TiffFileSpec {
    TiffContainer container = TiffContainer::Classic;  // resolved, never Auto
    TiffCompression compression = TiffCompression::Lzw;
    int bitsPerSample = 8, samplesPerPixel = 1;
    Photometric photometric = Photometric::MinIsBlack;
    std::vector<std::string> inkNames;                 // original, unsanitised
    std::string software;
};
struct TiffPageSpec {
    std::uint32_t widthPx = 0, heightPx = 0;
    double dpi = 300;
    std::vector<std::uint8_t> iccProfile;              // empty unless embedding was authorised
};

class ITiffWriter {
public:
    virtual ~ITiffWriter() = default;
    virtual BackendStatus begin(const std::string& path, const TiffFileSpec& spec) = 0;
    virtual BackendStatus beginPage(const TiffPageSpec& page) = 0;
    virtual BackendStatus writeRows(const std::uint8_t* rows, int rowCount, size_t rowBytes) = 0;
    virtual BackendStatus endPage() = 0;
    virtual BackendStatus finish() = 0;   // closes and flushes; reports I/O errors
    virtual void abort() = 0;             // closes without finishing; caller deletes the partial file. Idempotent.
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
