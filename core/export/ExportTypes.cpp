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

std::uint8_t storedSampleForCoverage(std::uint8_t coverage, Photometric p, Polarity pol) {
    std::uint8_t positive = (p == Photometric::MinIsWhite) ? coverage : static_cast<std::uint8_t>(255 - coverage);
    return pol == Polarity::Positive ? positive : static_cast<std::uint8_t>(255 - positive);
}

std::uint8_t coverageForStoredSample(std::uint8_t stored, Photometric p, Polarity pol) {
    std::uint8_t positive = pol == Polarity::Positive ? stored : static_cast<std::uint8_t>(255 - stored);
    return (p == Photometric::MinIsWhite) ? positive : static_cast<std::uint8_t>(255 - positive);
}

bool thresholdIsInk(std::uint8_t coverage, int thresholdPercent) {
    // coverage*100 >= threshold*255, in integers, so the decision has no floating-point edge cases.
    return static_cast<long>(coverage) * 100 >= static_cast<long>(thresholdPercent) * 255;
}

}  // namespace pdffix::pexport
