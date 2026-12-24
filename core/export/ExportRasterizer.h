// ExportRasterizer: production MuPDF band renderer for print export (Phase 8.2 Stage C/D/E/F/G).
//
// Independence from the viewer (hard rules, enforced by construction):
//   * owns its own fz_context created with newMupdfContext() and its own fz_document opened from the immutable export snapshot
//   * never touches the viewer's context, display list, raster cache, zoom, 4096 px limit, theme, overlays, hover, selection,
//     visible plates, TAC highlight or display proof settings. Nothing from the application layer is an input.
//   * renders at the exact physical resolution requested, in bounded bands, one band pixmap alive at a time
//   * cancellation is token based and polled between bands; fz_cookie is never written from another thread
//   * every MuPDF object is released on every path (close(), destructor, error paths)
//
// Colour decisions (ColorPolicy), all explicit, none silently substituted:
//   CMYK  DeviceValuesUnchanged   -> fz_device_cmyk   (DeviceCMYK values pass through unchanged; untagged output)
//         UseOutputIntentOrDefault-> the document's first valid CMYK OutputIntent profile, else DeviceCMYK (warning); the OutputIntent
//                                    profile describes the pixels and may be embedded when the caller allows it
//         ExplicitProfile         -> NOT AVAILABLE for CMYK in 8.2 (conversion accuracy cannot be independently verified): refused
//   RGB / Gray  device spaces, or an explicit RGB/Gray ICC profile (validated structurally, accepted by MuPDF, and analytically verified
//         in tiff_composite_export_test with synthetic matrix/TRC profiles)
//   RenderingIntent/BlackPointCompensation: MuPDF takes the intent from the document content; a policy override is not available (refused
//         by TiffExportBackend before rendering).
//
// Page content = fz_new_display_list_from_page, i.e. page contents plus annotations/widgets exactly as the viewer's engine renders
// them (PdfSeparationEngine uses fz_run_page). Overprint is simulated for CMYK output. RGB/Gray output does NOT simulate overprint
// (reported per page as warning render.overprint_not_simulated).
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "export/ExportInterfaces.h"
#include "export/IccProfile.h"

namespace pdffix::pexport {

bool mupdfAvailable();
void setRasterDrawHookForTest(std::function<void()> hook);
bool lastRasterAbortedMidDrawForTest();

struct RasterColorInfo {
    enum class ProfileSource { None, OutputIntent, ExplicitFile };
    std::string pixelSpace;                 // human readable description of what the output pixels are
    bool profileDescribesPixels = false;    // true => `profile` describes the output pixel values
    ProfileSource profileSource = ProfileSource::None;
    std::vector<std::uint8_t> profile;      // validated bytes (OutputIntent or user file); NEVER a built-in MuPDF/Artifex profile
    std::string profileSha256, profileDescription;
    int outputIntentCount = 0;
};

struct RasterStats {
    std::uint64_t bands = 0;
    double renderMs = 0;
    std::uint64_t peakPixmapBytes = 0;
    std::uint64_t pagesPrepared = 0;
};

class MupdfRasterizer final : public IExportRasterizer {
public:
    MupdfRasterizer();
    ~MupdfRasterizer() override;
    MupdfRasterizer(const MupdfRasterizer&) = delete;
    MupdfRasterizer& operator=(const MupdfRasterizer&) = delete;

    BackendStatus open(const std::string& snapshotPdfPath, const ExportSettings& settings, const CancellationToken& token) override;
    BackendStatus facts(DocumentFacts* out, const CancellationToken& token) override;
    BackendStatus renderBand(const BandRequest& request, const BandSink& sink, const CancellationToken& token) override;
    void close() override;

    const RasterColorInfo& colorInfo() const;
    const RasterStats& stats() const;
    std::vector<std::string> currentPageSeparationNames() const;
    std::vector<ExportIssue> takeWarnings();

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

/** One page whose CropBox is replaced by the selected export box (unrotated user space, as ExportGeometry reports it). */
struct AdjustedPageBox {
    int pageIndex = 0;
    Rect rect;
};

/**
 * Phase 8.0 method (finding F2), production form: writes a COPY of `srcPath` at `dstPath` (must not exist) in which each listed page
 * has /CropBox := rect, so MuPDF renders artwork that lies outside the original CropBox. The source is opened read-only and never
 * modified. The copy is reopened and verified: page count, adjusted page sizes (within 0.01 pt after rotation/UserUnit) and that every
 * unlisted page keeps its original size. Errors: adjust.open, adjust.save, adjust.verify, adjust.exists.
 */
BackendStatus makeBoxAdjustedPdf(const std::string& srcPath, const std::string& dstPath, const std::vector<AdjustedPageBox>& pages,
                                 const CancellationToken& token);

}  // namespace pdffix::pexport
