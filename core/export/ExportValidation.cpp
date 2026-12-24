#include "export/ExportValidation.h"

#include <cmath>

namespace pdffix::pexport {
namespace {
void err(std::vector<ExportIssue>& v, const char* code, const std::string& msg) {
    v.push_back({IssueSeverity::Error, code, msg});
}
void warn(std::vector<ExportIssue>& v, const char* code, const std::string& msg) {
    v.push_back({IssueSeverity::Warning, code, msg});
}
}  // namespace

std::vector<ExportIssue> validateSettings(const ExportSettings& s) {
    std::vector<ExportIssue> v;

    // --- format gate (owner decision, Phase 8.1 brief section 5) ---
    switch (s.format) {
        case ExportFormat::Tiff: break;
        case ExportFormat::VectorEps:
        case ExportFormat::VectorPs:
            err(v, "format.on_hold",
                std::string(toString(s.format)) +
                    " is on hold: Ghostscript conversion changed process inks (8-37% loss), lost overprint and collapsed the black "
                    "plate in the Phase 8.0 tests. It becomes available only after the colour-preservation investigation passes.");
            break;
        case ExportFormat::RasterEps:
        case ExportFormat::RasterPs:
            err(v, "format.unavailable",
                std::string(toString(s.format)) + " is not available yet: it needs its own feasibility tests. Vector export is never silently converted to raster.");
            break;
    }

    // --- source ---
    if (s.source.path.empty()) err(v, "source.path", "No source PDF was given.");
    if (s.source.kind == SourceKind::AcceptedAfterPreview && s.source.previewRevision == 0)
        err(v, "source.preview_revision", "Exporting the accepted After preview requires its preview revision.");
    if (s.source.generation == 0) err(v, "source.generation", "The request is not stamped with a document generation.");
    if (!s.source.expectedSha256.empty()) {
        bool ok = s.source.expectedSha256.size() == 64;
        for (char c : s.source.expectedSha256)
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) ok = false;
        if (!ok) err(v, "source.sha256", "expectedSha256 must be 64 lower-case hexadecimal characters.");
    }

    // --- page scope ---
    switch (s.pages.kind) {
        case PageScopeKind::CurrentPage:
            if (s.pages.currentPageIndex < 0) err(v, "scope.current", "The current page index is negative.");
            break;
        case PageScopeKind::SinglePage:
            if (s.pages.singlePageIndex < 0) err(v, "scope.single", "The single page index is negative.");
            break;
        case PageScopeKind::CustomRange:
            if (s.pages.rangeText.empty()) err(v, "scope.range_empty", "The page range is empty.");
            break;
        case PageScopeKind::AllPages: break;
    }

    // --- raster ---
    const auto& L = s.limits;
    if (!std::isfinite(L.minDpi) || !std::isfinite(L.maxDpi) || !(L.minDpi > 0) || !(L.maxDpi >= L.minDpi))
        err(v, "limits.dpi", "Invalid DPI limits.");
    if (!std::isfinite(s.dpi) || s.dpi <= 0) {
        err(v, "dpi.invalid", "DPI must be a positive finite number.");
    } else if (s.dpi < L.minDpi || s.dpi > L.maxDpi) {
        err(v, "dpi.range", "DPI must be between " + std::to_string(L.minDpi) + " and " + std::to_string(L.maxDpi) + ".");
    }
    if (L.maxBandBytes == 0 || L.maxPixelsPerSide == 0 || L.maxPixelsPerPage == 0 || L.maxPages <= 0 || L.maxOutputFiles <= 0 ||
        L.classicTiffLimitBytes == 0 || !std::isfinite(L.bandPeakFactor) || !(L.bandPeakFactor >= 1.0))
        err(v, "limits.invalid", "Export limits contain a zero or invalid value.");
    if (L.overlapMarginPx < 0 || L.overlapMarginPx > 1024) err(v, "limits.margin", "Overlap margin must be 0..1024 pixels.");

    // --- TIFF ---
    if (s.format == ExportFormat::Tiff) {
        const bool plates = s.colorMode == TiffColorMode::Plates;
        const bool composite = s.colorMode == TiffColorMode::CompositeCmyk || s.colorMode == TiffColorMode::CompositeRgb;
        if (isOneBit(s)) {
            if (composite) err(v, "tiff.bitdepth", "1-bit output is only available for Gray and Plates, not composite colour.");
            if (s.thresholdPercent < 1 || s.thresholdPercent > 100) err(v, "threshold.range", "Threshold must be 1..100 percent.");
        } else {
            if (s.compression == TiffCompression::CcittG4) err(v, "tiff.compression_bitdepth", "CCITT G4 is only valid for 1-bit output.");
        }
        if (isOneBit(s) && (s.compression == TiffCompression::LzwPredictor || s.compression == TiffCompression::DeflatePredictor))
            err(v, "tiff.predictor_bitdepth", "Predictors are only valid for 8-bit output.");
        if (plates) {
            if (s.layout == TiffLayout::SingleFile || s.layout == TiffLayout::FilePerPage)
                err(v, "tiff.layout_plates", "Plate output needs FilePerInk or FilePerInkPerPage layout.");
        } else {
            if (s.layout == TiffLayout::FilePerInk || s.layout == TiffLayout::FilePerInkPerPage)
                err(v, "tiff.layout_composite", "Per-ink layouts are only valid for Plates output.");
            if (s.inks.mode == InkSelectionMode::Explicit && s.inks.explicitInks.empty())
                err(v, "ink.explicit_empty", "Explicit ink selection is empty.");
        }
        if (plates && s.inks.mode == InkSelectionMode::Explicit && s.inks.explicitInks.empty())
            err(v, "ink.explicit_empty", "Explicit ink selection is empty.");
        if (s.colorMode == TiffColorMode::CompositeRgb && s.photometric == Photometric::MinIsWhite)
            warn(v, "tiff.photometric_ignored", "Photometric interpretation applies to Gray and Plates; RGB and CMYK composites ignore it.");
        if (composite && s.polarity == Polarity::Negative)
            warn(v, "tiff.negative_composite", "Negative output of a composite inverts colour channels; confirm this is intended.");
    }

    // --- colour ---
    if (s.color.conversion == IccConversionPolicy::ExplicitProfile && s.color.iccProfilePath.empty())
        err(v, "color.profile_missing", "An explicit ICC conversion needs a profile path.");
    if (s.color.conversion != IccConversionPolicy::ExplicitProfile && !s.color.iccProfilePath.empty())
        warn(v, "color.profile_unused", "A profile path is set but the conversion policy does not use it.");
    if (s.color.intent == RenderingIntent::AbsoluteColorimetric && s.color.blackPoint == BlackPointCompensation::On)
        err(v, "color.bpc_absolute", "Black point compensation cannot be combined with absolute colorimetric intent.");
    if (s.color.embedding == IccEmbeddingPolicy::EmbedIfValidated && s.color.conversion == IccConversionPolicy::DeviceValuesUnchanged)
        warn(v, "color.embed_unconverted", "ICC embedding with unchanged device values only describes the data if the profile is the verified interpretation.");

    // --- destination ---
    if (s.destination.folder.empty()) err(v, "dest.folder", "No destination folder was given.");
    if (s.destination.baseName.empty()) err(v, "dest.name", "No output base name was given.");
    return v;
}

}  // namespace pdffix::pexport
