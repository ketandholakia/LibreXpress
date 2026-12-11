// TiffExportBackend: the production IExportBackend for composite TIFF (Phase 8.2). Qt-free.
//
// Pipeline per planned file:  [box-adjusted PDF copy when needed] -> MupdfRasterizer (own fz_context) -> bands -> optional mirror/invert
// (pixel moves in the FINAL output coordinate system; values are never touched by mirroring) -> TiffWriter (strips, libtiff) -> finish().
// verifyFile() re-reads the staged file and compares tags, geometry, ICC identity and a SHA-256 of the decoded samples with the hash of
// the samples that were written.
//
// Concurrency: one backend instance serves one ExportJob at a time. It stores the settings and snapshot path given to inspect().
//
// Cancellation checkpoints (all documented in PHASE8_2_NOTES.md): before each band render, after each band, before each page, before the
// adjusted-copy save and between pages of verification. A band in flight finishes first (MuPDF's fz_cookie is never written from another
// thread), so the worst-case latency is one band render (~0.3-0.4 s at the default 64 MiB band budget on the 8.0 reference machine).
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "export/ExportInterfaces.h"
#include "export/TiffWriter.h"

namespace pdffix::pexport {

/**
 * Capabilities the 8.2 backend does NOT implement. Each entry is an Error with a stable "unsupported.*" code so a UI can grey the option
 * out and explain that it is deferred. validateSettings() stays generic; this is the backend's own contract.
 */
std::vector<ExportIssue> checkBackendCapabilities(const ExportSettings& settings);

struct ExportFileStats {
    std::string fileName;
    int pages = 0;
    RenderStrategy usedStrategy = RenderStrategy::FullPage;
    std::uint64_t bands = 0;
    std::uint64_t rowsWritten = 0;
    double renderMs = 0, writeMs = 0, verifyMs = 0, totalMs = 0;
    std::uint64_t peakPixmapBytes = 0;     // largest rendered band (incl. overlap)
    std::uint64_t fileBytes = 0;
    std::uint64_t adjustedPdfBytes = 0;
    std::string fileSha256;
    std::vector<std::string> planePresence;  // per plane: "absent", "present_zero", "present_nonzero"
    double cancelLatencyMs = -1;           // time from the first observed cancel request to return, if cancelled
};

class TiffExportBackend final : public IExportBackend {
public:
    struct Options {
        TiffWriteFaults writeFaults;       // test hook: SIMULATED write/finalisation failures
        /** Test hook, called after every band was written: (fileIndex, pageIndex, bandIndex). */
        std::function<void(int, int, int)> afterBand;
        /** Development-only diagnostic banding override (must remain false in production). */
        bool allowDiagnosticBanding = false;
        int bandRowsOverride = 0;
        int overlapRowsOverride = -1;
        std::string software = "LibreXpress";
    };

    TiffExportBackend();
    explicit TiffExportBackend(Options options);
    ~TiffExportBackend() override;

    BackendStatus inspect(const std::string& snapshotPdfPath, const ExportSettings& settings, DocumentFacts* facts, const CancellationToken& token) override;
    BackendStatus exportFile(const ExportPlan& plan, size_t fileIndex, const std::string& tempPath, const CancellationToken& token, const FileProgressFn& progress) override;
    BackendStatus exportFiles(const ExportPlan& plan, const std::vector<StagedOutput>& outputs, const CancellationToken& token, const BatchProgressFn& progress) override;
    BackendStatus verifyFile(const ExportPlan& plan, size_t fileIndex, const std::string& tempPath, const CancellationToken& token) override;
    std::vector<ExportIssue> takeWarnings() override;

    const std::vector<ExportFileStats>& stats() const { return stats_; }
    std::uint64_t peakPixmapBytes() const { return peakPixmapBytes_; }
    std::uint64_t adjustedPdfBytes() const { return adjPdfBytes_; }

private:
    BackendStatus exportPlates(const ExportPlan& plan, const std::vector<StagedOutput>& outputs, const CancellationToken& token,
                               const BatchProgressFn& progress);
    Options opt_;
    ExportSettings settings_;
    std::string snapshotPath_;
    bool inspected_ = false;
    std::vector<ExportIssue> warnings_;
    std::vector<ExportFileStats> stats_;
    std::uint64_t peakPixmapBytes_ = 0;
    std::uint64_t adjPdfBytes_ = 0;
    std::map<std::string, std::vector<std::string>> writtenHashes_;  // file name -> per-page hash of written samples
    std::map<std::string, bool> embeddedIcc_;                        // file name -> an ICC profile was embedded
    std::map<std::string, std::string> embeddedIccSha_;
};

}  // namespace pdffix::pexport
