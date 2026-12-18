// ExportTypes: Qt-free, MuPDF-free, libtiff-free data model for professional print export (Phase 8.1).
//
// Phase 8.1 scope: settings, validation, geometry, planning, source snapshot, output transaction and the
// job framework, all tested with fake backends. No pixels are rendered and no TIFF/EPS/PS bytes are encoded here.
//
// Independence rules (plan Revision 2 A1/A5, Phase 8.1 brief section 7). These concepts are separate fields and
// must never be folded into one another or into Booleans that hide a production colour policy:
//   * ink coverage        - 0..255 measure of ink on paper (0 = none), independent of how it is stored
//   * photometric         - how TIFF readers interpret stored samples (MinIsBlack / MinIsWhite)
//   * polarity            - Positive or Negative image output (an explicit inversion of coverage)
//   * mirroring           - geometric flip, applied to pixel positions only, never to values
//   * display colour      - what the viewer shows; never an export input
//   * production colour   - IccConversionPolicy, RenderingIntent, BlackPointCompensation, IccEmbeddingPolicy
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "PdfSeparationEngine.h"

#include "Cancellation.h"  // DocumentGeneration (Phase 7.1 foundation)

namespace pdffix::pexport {

// ---- format and scope -----------------------------------------------------------------------------------------
enum class ExportFormat {
    Tiff,       // implemented in Phase 8.2+ (libtiff)
    VectorEps,  // ON HOLD: Ghostscript fidelity gate (plan Revision 4). Never selectable.
    VectorPs,   // ON HOLD, same gate.
    RasterEps,  // optional separate mode; needs its own feasibility tests. Not available in 8.1.
    RasterPs,   // same
};

enum class SourceKind {
    OriginalPdf,          // the document as opened
    AcceptedAfterPreview  // the accepted After/Live Preview PDF at a given preview revision
};

struct SourceRef {
    SourceKind kind = SourceKind::OriginalPdf;
    std::string path;                          // UTF-8 path of the PDF to snapshot
    DocumentGeneration generation = 0;         // viewer generation the request was made against
    std::uint64_t previewRevision = 0;         // accepted preview revision (required > 0 for AcceptedAfterPreview)
    std::string expectedSha256;                // optional lower-case hex; verified during snapshot acquisition
};

/** What a snapshot (or a planner caller) knows about the exact bytes being exported. */
struct SourceIdentity {
    SourceKind kind = SourceKind::OriginalPdf;
    std::string path;                  // path of the snapshot (not the viewer's file)
    std::uint64_t sizeBytes = 0;
    std::string sha256;                // lower-case hex of the snapshot bytes
    DocumentGeneration generation = 0;
    std::uint64_t previewRevision = 0;
};

enum class PageScopeKind { CurrentPage, AllPages, SinglePage, CustomRange };

struct PageScope {
    PageScopeKind kind = PageScopeKind::AllPages;
    int currentPageIndex = 0;  // 0-based; used by CurrentPage
    int singlePageIndex = 0;   // 0-based; used by SinglePage
    std::string rangeText;     // 1-based user syntax; used by CustomRange (see ExportGeometry.h)
};

enum class PageBoxKind { Media, Crop, Trim, Bleed, Art };

// ---- raster -----------------------------------------------------------------------------------------------------
enum class Antialias { On, Off };
enum class RenderStrategy {
    Automatic,      // selects FullPage when resource limits permit, else VerifiedBanded within its safe envelope
    FullPage,       // renders each page once and encodes through TIFF strips
    VerifiedBanded  // bounded-memory banded rendering, only within the demonstrated safe operating envelope
};

// ---- TIFF -------------------------------------------------------------------------------------------------------
enum class TiffColorMode { CompositeCmyk, CompositeRgb, Gray, Plates };
enum class TiffBitDepth { Bits8, Bits1 };  // 1-bit requires Gray or Plates and a threshold
enum class TiffCompression { None, Lzw, LzwPredictor, Deflate, DeflatePredictor, PackBits, CcittG4 };
enum class TiffContainer { Auto, Classic, BigTiff };
enum class TiffLayout {
    SingleFile,       // composite/gray: all pages in one multi-page file
    FilePerPage,      // composite/gray: one file per page
    FilePerInk,       // plates: one multi-page file per ink, pages in order (page correspondence preserved)
    FilePerInkPerPage // plates: one single-page file per ink per page
};
enum class Photometric { MinIsBlack, MinIsWhite };
enum class Polarity { Positive, Negative };  // Positive = coverage is stored as ink-is-dark (D5); Negative inverts it
struct Mirror {
    bool horizontal = false;  // flip left/right
    bool vertical = false;    // flip top/bottom
};

// ---- inks -------------------------------------------------------------------------------------------------------
enum class ProcessChannel { None, Cyan, Magenta, Yellow, Black };

// Classification is ADVISORY (derived from the name) and never excludes an ink automatically.
enum class InkCategory { Process, Spot, White, Varnish, Foil, DieCut, Crease, OtherTechnical };

struct InkIdentity {
    std::string name;                           // exact PDF colorant name (UTF-8 bytes), never sanitised
    ProcessChannel channel = ProcessChannel::None;  // != None for the four process inks
    InkCategory category = InkCategory::Spot;   // advisory

    bool isProcess() const { return channel != ProcessChannel::None; }
    // Identity = (process channel, exact name). A spot literally named "Cyan" is NOT the process cyan.
    bool sameInk(const InkIdentity& o) const { return channel == o.channel && name == o.name; }
};

enum class InkSelectionMode { AllInks, ProcessOnly, SpotsOnly, Explicit };

struct InkSelection {
    InkSelectionMode mode = InkSelectionMode::AllInks;
    std::vector<InkIdentity> explicitInks;  // used by Explicit; matched by InkIdentity::sameInk
};

enum class MissingInkPolicy { SkipAbsentPlates, WriteBlankPlates };

// How non-process inks enter COMPOSITE output (ignored for Plates). Ordinary spots and technical inks are
// controlled separately so a die line or varnish is never folded into the picture by accident (D8).
enum class SpotFoldPolicy { FoldIntoComposite, OmitFromComposite };

struct CompositeInkPolicy {
    SpotFoldPolicy ordinarySpots = SpotFoldPolicy::FoldIntoComposite;
    SpotFoldPolicy technicalInks = SpotFoldPolicy::OmitFromComposite;  // White/Varnish/Foil/DieCut/Crease/Other
    bool acknowledgeTechnicalInkFold = false;
    std::string acknowledgedTechnicalFoldKey;  // bound to source, page scope, mode, and affected technical inks
};

// ---- colour management ------------------------------------------------------------------------------------------
enum class IccConversionPolicy {
    DeviceValuesUnchanged,   // no profile conversion; DeviceCMYK values pass through
    UseOutputIntentOrDefault,// OutputIntent profile when valid, else the pinned default
    ExplicitProfile          // iccProfilePath required
};
enum class RgbDerivation { DirectColourManaged, ProofFromCmyk };  // D7: direct is the default; proof is a separate mode
enum class RenderingIntent { Perceptual, RelativeColorimetric, Saturation, AbsoluteColorimetric };
enum class BlackPointCompensation { Off, On };
enum class IccEmbeddingPolicy { DoNotEmbed, EmbedIfValidated };  // D10: embedding needs verified interpretation + terms

struct ColorPolicy {
    IccConversionPolicy conversion = IccConversionPolicy::UseOutputIntentOrDefault;
    std::string iccProfilePath;  // ExplicitProfile only
    RgbDerivation rgb = RgbDerivation::DirectColourManaged;
    RenderingIntent intent = RenderingIntent::RelativeColorimetric;
    BlackPointCompensation blackPoint = BlackPointCompensation::On;
    IccEmbeddingPolicy embedding = IccEmbeddingPolicy::DoNotEmbed;
};

// ---- destination and limits -------------------------------------------------------------------------------------
// There is intentionally NO overwrite option: existing files are never replaced (D4).
struct Destination {
    std::string folder;    // UTF-8 absolute folder; must exist (or be creatable by the caller beforehand)
    std::string baseName;  // user supplied stem; sanitised for Windows when file names are planned
};

struct ExportLimits {
    double minDpi = 36.0;
    double maxDpi = 9600.0;                       // plan section 8: 9600 dpi A4 is the tested ceiling
    std::uint64_t maxPixelsPerSide = 400000;      // far below the 2^32 TIFF limit; keeps band maths and buffers sane
    std::uint64_t maxPixelsPerPage = 20000000000ULL;     // 2e10 pixels
    std::uint64_t maxBandBytes = 64ULL << 20;     // rendered band budget (plan F3)
    std::uint64_t maxTempDiskBytes = 200ULL << 30;       // proven upper bound for staged files; 0 = no limit
    std::uint64_t maxMemoryBytes = 4ULL << 30;    // estimated peak working set must stay below this
    std::uint64_t mupdfStoreBytes = 64ULL << 20;  // MuPDF store cache budget (bounded, not FZ_STORE_DEFAULT)
    std::uint64_t classicTiffLimitBytes = 3584ULL << 20;  // 3.5 GiB: classic TIFF stays below its 4 GiB offset ceiling
    int maxPages = 100000;
    int maxOutputFiles = 4096;
    int maxOpenWriters = 256;                     // Phase 8.3: bound on TIFF writers (files) open at the same time
    int overlapMarginPx = 16;                     // plan F1: text-seam margin
    double bandPeakFactor = 4.0;                  // legacy estimate multiplier; see MemoryBreakdown in ExportPlanner.h
};

// ---- the settings object ----------------------------------------------------------------------------------------
struct ExportSettings {
    ExportFormat format = ExportFormat::Tiff;
    SourceRef source;
    PageScope pages;
    PageBoxKind pageBox = PageBoxKind::Crop;

    double dpi = 300.0;
    RenderUsage renderUsage = RenderUsage::Print;
    RenderStrategy renderStrategy = RenderStrategy::Automatic;
    Antialias compositeAntialias = Antialias::On;    // D6
    Antialias separationAntialias = Antialias::On;   // explicit separate setting; AA-off is not "calibrated RIP output"

    TiffColorMode colorMode = TiffColorMode::CompositeCmyk;
    TiffBitDepth bitDepth = TiffBitDepth::Bits8;
    TiffCompression compression = TiffCompression::Lzw;  // D11 default for 8-bit
    TiffContainer container = TiffContainer::Auto;
    TiffLayout layout = TiffLayout::SingleFile;

    InkSelection inks;
    MissingInkPolicy missingInk = MissingInkPolicy::WriteBlankPlates;
    CompositeInkPolicy compositeInks;

    Photometric photometric = Photometric::MinIsBlack;
    Polarity polarity = Polarity::Positive;
    Mirror mirror;
    int thresholdPercent = 50;  // 1-bit only: coverage*100/255 >= threshold => ink

    ColorPolicy color;
    Destination destination;
    ExportLimits limits;
};

// ---- issues -----------------------------------------------------------------------------------------------------
enum class IssueSeverity { Warning, Error };

struct ExportIssue {
    IssueSeverity severity = IssueSeverity::Error;
    std::string code;     // stable machine-readable id, e.g. "dpi.range"
    std::string message;  // human readable, English
};

inline bool hasErrors(const std::vector<ExportIssue>& v) {
    for (const auto& i : v)
        if (i.severity == IssueSeverity::Error) return true;
    return false;
}
bool hasIssue(const std::vector<ExportIssue>& v, const std::string& code);

// ---- helpers (pure) ---------------------------------------------------------------------------------------------
const char* toString(ExportFormat);
const char* toString(SourceKind);
const char* toString(PageBoxKind);
const char* toString(TiffColorMode);
const char* toString(TiffBitDepth);
const char* toString(TiffCompression);
const char* toString(TiffContainer);
const char* toString(TiffLayout);
const char* toString(Photometric);
const char* toString(Polarity);
const char* toString(InkCategory);
const char* toString(InkSelectionMode);
const char* toString(MissingInkPolicy);
const char* toString(RenderStrategy);
const char* toString(IccConversionPolicy);

/** Number of samples per pixel written for a colour mode (Plates and Gray = 1). */
int samplesPerPixel(TiffColorMode);

// ---- plate output transform (Phase 8.3) --------------------------------------------------------------------------
// Canonical coverage is the rendered ink amount: 0 = no ink, 255 = solid ink. The transform to stored TIFF data is a
// FIXED ORDER of independent steps; each step is one pure function below and nothing else may combine them:
//   1. output coverage    = outputCoverageFor(coverage, polarity)          Negative inverts, Positive keeps
//   2. 8-bit stored sample = storedSampleForOutputCoverage(outputCoverage, photometric)
//      1-bit decision      = outputCoverageIsInk(outputCoverage, thresholdPercent), then
//          stored bit      = storedBitForInk(decision, photometric)
// Negation therefore acts on the coverage BEFORE the threshold comparison, never on the final bit. Mirroring is a
// geometric step (pixel positions) and is independent of all of this.
std::uint8_t outputCoverageFor(std::uint8_t coverage, Polarity);
std::uint8_t storedSampleForOutputCoverage(std::uint8_t outputCoverage, Photometric);
bool outputCoverageIsInk(std::uint8_t outputCoverage, int thresholdPercent);
/** Smallest output coverage (0..255) that thresholds to ink for thresholdPercent 1..100. */
int thresholdBoundary(int thresholdPercent);
int storedBitForInk(bool ink, Photometric);

/**
 * Compatibility form of steps 1 and 2 for 8-bit output.
 *   Positive + MinIsBlack: stored = 255 - coverage   (ink is dark: solid ink reads as black)
 *   Positive + MinIsWhite: stored = coverage         (ink is dark: solid ink reads as black)
 *   Negative inverts the coverage before the photometric conversion.
 */
std::uint8_t storedSampleForCoverage(std::uint8_t coverage, Photometric, Polarity);

/** Inverse of the above (used by verification). */
std::uint8_t coverageForStoredSample(std::uint8_t stored, Photometric, Polarity);

/** 1-bit decision on canonical (positive) coverage. True = ink present. */
bool thresholdIsInk(std::uint8_t coverage, int thresholdPercent);

}  // namespace pdffix::pexport
