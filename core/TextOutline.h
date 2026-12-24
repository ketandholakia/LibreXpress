#pragma once

#include <string>
#include <vector>

#include "Cancellation.h"
#include "PdfPublication.h"
#include "PdfSeparationEngine.h"

namespace pdffix {

struct TextOutlineOptions {
    /** < 0: every page; otherwise only that page. */
    int pageIndex = -1;
    /** Convert pages whose text uses fonts that are not embedded (MuPDF's substitute outlines). */
    bool includeNonEmbedded = false;
    /** Render the original and the result and compare every ink plate. */
    bool verify = true;
    /** Raster width used for the comparison. */
    int verifyWidthPx = 1200;
    /** Only the first N converted pages are compared (the rest are reported as not verified). */
    int maxVerifiedPages = 40;
    /**
     * A plate "differs" where the two renders differ by more than `diffLevel` (0..255) beyond a one-pixel
     * tolerance; a page fails verification when more than `maxDiffPercent` of its pixels differ in any plate.
     */
    int diffLevel = 96;
    float maxDiffPercent = 0.1f;
};

enum class OutlinePageStatus {
    NotProcessed,  // outside the requested page range
    NoText,        // nothing to convert
    Converted,
    Skipped,       // left unchanged; see `reason`
    Failed,
};

struct OutlinePageResult {
    int pageIndex = 0;
    OutlinePageStatus status = OutlinePageStatus::NotProcessed;
    std::string reason;
    /** Verification (Converted pages only). */
    bool verified = false;
    bool verifyPassed = false;
    /** Worst plate: percent of pixels that differ by more than `diffLevel`. */
    float worstDiffPercent = 0.f;
    std::string worstPlane;
    /** Fonts still listed on the page after conversion (should be 0). */
    int fontsRemaining = 0;
};

struct TextOutlineStats {
    int pagesConverted = 0;
    int pagesSkipped = 0;
    int pagesWithoutText = 0;
    int pagesFailed = 0;
    int verifyFailures = 0;
    std::vector<OutlinePageResult> pages;
};

/** Result of comparing two renders of the same page. */
struct PlaneComparison {
    bool comparable = false;      // same size and same set of plates
    float worstDiffPercent = 0.f;
    std::string worstPlane;
    std::string note;             // why not comparable
};

/**
 * Compares every ink plate. A difference above `level` counts unless both samples match within
 * `level` in the other image's one-pixel neighbourhood.
 */
PlaneComparison comparePlates(const PageSeparation& a, const PageSeparation& b, int level);

/**
 * Converts text to filled outlines and writes the result to `outPath` (never the input).
 *
 * Per page: text that MuPDF's vectoriser cannot reproduce faithfully is NOT converted and the page is
 * left as it was (Skipped, with the reason): invisible text (Tr 3), stroked or clipping text modes
 * (Tr 1, 2, 4-7), vertical writing, Form XObject nesting beyond the inspection limit, and
 * (unless `includeNonEmbedded`) fonts that are not embedded.
 * With `verify`, every converted page is rendered before and after and compared; any verification
 * failure or incomplete verification aborts publication and leaves no output file.
 */
bool outlineTextInFile(const std::string& inPath, const std::string& outPath,
                       const TextOutlineOptions& options, TextOutlineStats* stats, std::string* error);

bool outlineTextInFile(const std::string& inPath, const std::string& outPath,
                       const TextOutlineOptions& options,
                       const CancellationToken& cancel,
                       const std::shared_ptr<pexport::IFileOps>& ops,
                       const pexport::FileStat* expectedSource,
                       TextOutlineStats* stats,
                       PdfPublishResult* publishResult,
                       std::string* error);

std::string describeOutlineResult(const TextOutlineStats& stats);

}  // namespace pdffix
