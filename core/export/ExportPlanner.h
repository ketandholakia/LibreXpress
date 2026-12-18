// ExportPlanner: deterministic, inspectable plan produced BEFORE anything is written (Phase 8.1 brief section 9).
//
// Size semantics (never conflated):
//   * uncompressedPayloadBytes  - exact: rowBytes * rows summed over planes (what an uncompressed encoding would store).
//   * SizeBound{bytes, proven}  - proven=true: a mathematically guaranteed UPPER BOUND on the file size for the chosen
//     compression (None exact, PackBits/Deflate/LZW from the formats' worst cases, plus all metadata). proven=false:
//     no bound is known (CCITT G4); `bytes` is then only the uncompressed size as a planning HEURISTIC.
//   * Nothing here predicts how well data will compress; typical compressed sizes are not estimated at all.
// All arithmetic is checked 64-bit; overflow becomes an error issue, never a wrapped value, and no buffers are allocated.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "export/ExportGeometry.h"
#include "export/ExportInk.h"
#include "export/ExportTypes.h"

namespace pdffix::pexport {

/** What a document reader (later: the MuPDF rasterizer) reports; the planner never opens a PDF. */
struct DocumentFacts {
    int pageCount = 0;
    std::vector<PageBoxData> pages;          // size == pageCount
    std::vector<PageInkReport> pageInks;     // may be empty (=> inks Unavailable)
    std::uint64_t iccProfileBytes = 0;       // size of a profile that WOULD be embedded (0 = none)
};

struct SizeBound {
    std::uint64_t bytes = 0;
    bool proven = false;  // true = guaranteed upper bound; false = heuristic (no bound exists/known)
};

struct PlannedPage {
    int pageIndex = 0;
    EffectivePageBox box;
    RasterSize raster;
};

struct PlannedPlane {
    int pageIndex = 0;
    int inkIndex = -1;     // index into ExportPlan::outputInks; -1 for composite/gray output
    bool blank = false;    // ink absent on this page and policy says write a blank plate
};

struct PlannedFile {
    std::string fileName;                  // sanitised, unique, with ".tif"
    std::string fullPath;                  // destination folder + separator + fileName
    std::vector<PlannedPlane> planes;      // pages in ascending order
    TiffContainer container = TiffContainer::Classic;  // resolved: never Auto
    std::uint64_t uncompressedPayloadBytes = 0;
    SizeBound outputBound;
};

struct MemoryEstimate {
    std::uint64_t rawRasterBytes = 0;           // active pixmap (full page or 1 band + overlap)
    std::uint64_t intermediateAllocBytes = 0;   // MuPDF draw/color-conversion/display-list intermediate allocations
    std::uint64_t mupdfCacheBytes = 0;          // bounded MuPDF store cache (limits.mupdfStoreBytes)
    std::uint64_t encoderBufferBytes = 0;       // libtiff strip buffer + compression state + row transform buffer
    std::uint64_t verificationBufferBytes = 0;  // readTiffBack strip decode buffer + SHA-256 state
    std::uint64_t baselineProcessBytes = 0;     // process/DLL/snapshot overhead
    std::uint64_t totalWorkingSetBytes = 0;     // conservative sum of the components above
};

struct ExportPlan {
    SourceIdentity source;
    ExportFormat format = ExportFormat::Tiff;
    std::string requestedScope;            // human description
    std::vector<PlannedPage> pages;        // resolved, ascending
    InkInventory inventory;                // document-wide for the exported pages
    std::vector<InkIdentity> outputInks;   // plates: selected inks in output order (explicit-but-missing ones included)
    std::vector<std::string> compositeFolded;   // names folded into composite (informational)
    std::vector<std::string> compositeOmitted;  // names left out of composite
    std::string technicalFoldKey;               // immutable key binding technical-ink fold acknowledgement
    std::vector<PlannedFile> files;
    std::string manifestFileName;          // plates: "<base>_manifest.json", published with the files ("" otherwise)

    // resources
    RenderStrategy requestedStrategy = RenderStrategy::Automatic;
    RenderStrategy selectedStrategy = RenderStrategy::FullPage;  // resolved: FullPage or VerifiedBanded (never Automatic)
    std::uint64_t uncompressedTotalBytes = 0;
    int bandRows = 0;                      // rows per rendered band (equals maxH for FullPage)
    int overlapRows = 0;                   // extra rows rendered on each side of a band (0 for FullPage)
    int renderedComponents = 0;            // pixmap components rendered per band (process + spot planes)
    std::uint64_t bandBytes = 0;           // exact raw size of one rendered band (incl. overlap)
    MemoryEstimate memory;                 // decomposed memory estimate for the selected strategy
    MemoryEstimate fullPageMemory;         // decomposed memory estimate for FullPage (for adaptive fallback decisions)
    std::uint64_t estimatedPeakMemoryBytes = 0;  // equals memory.totalWorkingSetBytes
    SizeBound tempDisk;                    // staged files + adjusted-PDF copy
    bool needsAdjustedPdf = false;
    std::uint64_t adjustedPdfCopyBytes = 0;

    std::vector<ExportIssue> issues;       // warnings and errors; plan is executable iff no errors
    bool ok() const { return !hasErrors(issues); }

    /** Stable, line-based dump for inspection and determinism tests. */
    std::string describe() const;
};

/** Pure function: same inputs => identical plan. Never allocates raster buffers, never touches the file system. */
ExportPlan planExport(const ExportSettings& settings, const SourceIdentity& source, const DocumentFacts& facts);

/** Computes the deterministic key binding technical-ink fold acknowledgement to source, page scope, mode, and ink names. */
std::string computeTechnicalInkFoldKey(const ExportSettings& settings, const SourceIdentity& source,
                                       const std::vector<int>& pageIndices,
                                       const std::vector<std::string>& technicalInks);

// Exposed for tests of the arithmetic.
SizeBound planeSizeBound(std::uint32_t widthPx, std::uint32_t heightPx, int samples, int bitsPerSample, TiffCompression c,
                         TiffContainer container, bool* overflow);
std::uint64_t planePayloadBytes(std::uint32_t widthPx, std::uint32_t heightPx, int samples, int bitsPerSample, bool* overflow);

}  // namespace pdffix::pexport
