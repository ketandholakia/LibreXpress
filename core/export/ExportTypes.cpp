#include "export/ExportTypes.h"

namespace pdffix::pexport {

bool hasIssue(const std::vector<ExportIssue>& v, const std::string& code) {
    for (const auto& i : v)
        if (i.code == code) return true;
    return false;
}

const char* toString(ExportFormat f) {
    switch (f) {
        case ExportFormat::Tiff: return "TIFF";
        case ExportFormat::VectorEps: return "Vector EPS";
        case ExportFormat::VectorPs: return "Vector PostScript";
        case ExportFormat::RasterEps: return "Raster EPS";
        case ExportFormat::RasterPs: return "Raster PostScript";
    }
    return "?";
}

const char* toString(SourceKind k) {
    switch (k) {
        case SourceKind::OriginalPdf: return "OriginalPdf";
        case SourceKind::AcceptedAfterPreview: return "AcceptedAfterPreview";
    }
    return "?";
}

const char* toString(PageBoxKind b) {
    switch (b) {
        case PageBoxKind::Media: return "MediaBox";
        case PageBoxKind::Crop: return "CropBox";
        case PageBoxKind::Trim: return "TrimBox";
        case PageBoxKind::Bleed: return "BleedBox";
        case PageBoxKind::Art: return "ArtBox";
    }
    return "?";
}

const char* toString(TiffCompression c) {
    switch (c) {
        case TiffCompression::None: return "None";
        case TiffCompression::Lzw: return "LZW";
        case TiffCompression::LzwPredictor: return "LZW+predictor";
        case TiffCompression::Deflate: return "Deflate";
        case TiffCompression::DeflatePredictor: return "Deflate+predictor";
        case TiffCompression::PackBits: return "PackBits";
        case TiffCompression::CcittG4: return "CCITT G4";
    }
    return "?";
}

const char* toString(InkCategory c) {
    switch (c) {
        case InkCategory::Process: return "Process";
        case InkCategory::Spot: return "Spot";
        case InkCategory::White: return "White";
        case InkCategory::Varnish: return "Varnish";
        case InkCategory::Foil: return "Foil";
        case InkCategory::DieCut: return "DieCut";
        case InkCategory::Crease: return "Crease";
        case InkCategory::OtherTechnical: return "OtherTechnical";
    }
    return "?";
}

const char* toString(TiffColorMode m) {
    switch (m) {
        case TiffColorMode::CompositeCmyk: return "CompositeCmyk";
        case TiffColorMode::CompositeRgb: return "CompositeRgb";
        case TiffColorMode::Gray: return "Gray";
        case TiffColorMode::Plates: return "Plates";
    }
    return "?";
}

const char* toString(TiffBitDepth b) {
    switch (b) {
        case TiffBitDepth::Bits8: return "8";
        case TiffBitDepth::Bits1: return "1";
    }
    return "?";
}

const char* toString(TiffContainer c) {
    switch (c) {
        case TiffContainer::Auto: return "Auto";
        case TiffContainer::Classic: return "Classic";
        case TiffContainer::BigTiff: return "BigTIFF";
    }
    return "?";
}

const char* toString(TiffLayout l) {
    switch (l) {
        case TiffLayout::SingleFile: return "SingleFile";
        case TiffLayout::FilePerPage: return "FilePerPage";
        case TiffLayout::FilePerInk: return "FilePerInk";
        case TiffLayout::FilePerInkPerPage: return "FilePerInkPerPage";
    }
    return "?";
}

const char* toString(Photometric p) {
    switch (p) {
        case Photometric::MinIsBlack: return "BlackIsZero";
        case Photometric::MinIsWhite: return "WhiteIsZero";
    }
    return "?";
}

const char* toString(Polarity p) {
    switch (p) {
        case Polarity::Positive: return "Positive";
        case Polarity::Negative: return "Negative";
    }
    return "?";
}

const char* toString(InkSelectionMode m) {
    switch (m) {
        case InkSelectionMode::AllInks: return "AllInks";
        case InkSelectionMode::ProcessOnly: return "ProcessOnly";
        case InkSelectionMode::SpotsOnly: return "SpotsOnly";
        case InkSelectionMode::Explicit: return "Explicit";
    }
    return "?";
}

const char* toString(MissingInkPolicy p) {
    switch (p) {
        case MissingInkPolicy::SkipAbsentPlates: return "SkipAbsentPlates";
        case MissingInkPolicy::WriteBlankPlates: return "WriteBlankPlates";
    }
    return "?";
}

const char* toString(IccConversionPolicy p) {
    switch (p) {
        case IccConversionPolicy::DeviceValuesUnchanged: return "DeviceValuesUnchanged";
        case IccConversionPolicy::UseOutputIntentOrDefault: return "UseOutputIntentOrDefault";
        case IccConversionPolicy::ExplicitProfile: return "ExplicitProfile";
    }
    return "?";
}

const char* toString(RenderStrategy s) {
    switch (s) {
        case RenderStrategy::Automatic: return "Automatic";
        case RenderStrategy::FullPage: return "FullPage";
        case RenderStrategy::VerifiedBanded: return "VerifiedBanded";
    }
    return "?";
}

int samplesPerPixel(TiffColorMode m) {
    switch (m) {
        case TiffColorMode::CompositeCmyk: return 4;
        case TiffColorMode::CompositeRgb: return 3;
        case TiffColorMode::Gray:
        case TiffColorMode::Plates: return 1;
    }
    return 1;
}

// ---- plate output transform: see the comment above the declarations in ExportTypes.h -------------------------------

std::uint8_t outputCoverageFor(std::uint8_t coverage, Polarity polarity) {
    return polarity == Polarity::Positive ? coverage : static_cast<std::uint8_t>(255 - coverage);
}

std::uint8_t storedSampleForOutputCoverage(std::uint8_t outputCoverage, Photometric photometric) {
    // Both interpretations show ink as dark: BlackIsZero stores paper as 255, WhiteIsZero stores paper as 0.
    return photometric == Photometric::MinIsWhite ? outputCoverage : static_cast<std::uint8_t>(255 - outputCoverage);
}

bool outputCoverageIsInk(std::uint8_t outputCoverage, int thresholdPercent) {
    // outputCoverage*100 >= thresholdPercent*255, in integers: no floating-point rounding, identical on every platform.
    return static_cast<int>(outputCoverage) * 100 >= thresholdPercent * 255;
}

int thresholdBoundary(int thresholdPercent) {
    if (thresholdPercent < 1) thresholdPercent = 1;
    if (thresholdPercent > 100) thresholdPercent = 100;
    // ceil(t*255/100) in integers: the smallest c with c*100 >= t*255.
    return (thresholdPercent * 255 + 99) / 100;
}

int storedBitForInk(bool ink, Photometric photometric) {
    // WhiteIsZero: 0 = white, 1 = black, so ink is bit 1. BlackIsZero: 0 = black, 1 = white, so ink is bit 0.
    if (photometric == Photometric::MinIsWhite) return ink ? 1 : 0;
    return ink ? 0 : 1;
}

std::uint8_t storedSampleForCoverage(std::uint8_t coverage, Photometric p, Polarity pol) {
    return storedSampleForOutputCoverage(outputCoverageFor(coverage, pol), p);
}

std::uint8_t coverageForStoredSample(std::uint8_t stored, Photometric p, Polarity pol) {
    std::uint8_t positive = pol == Polarity::Positive ? stored : static_cast<std::uint8_t>(255 - stored);
    return (p == Photometric::MinIsWhite) ? positive : static_cast<std::uint8_t>(255 - positive);
}

bool thresholdIsInk(std::uint8_t coverage, int thresholdPercent) {
    return outputCoverageIsInk(coverage, thresholdPercent);
}

}  // namespace pdffix::pexport
