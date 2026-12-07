#pragma once

#include <string>
#include <vector>

#include "ObjectModel.h"

namespace pdffix {

/**
 * One colour-replacement rule. Rules are applied by COLOUR VALUE, not by object: every use of a
 * matching colour in the page content (fills and strokes alike) is rewritten. This is how
 * MuPDF's colour filter works, and it is the usual semantics of a global "replace colour" tool.
 */
struct ReplaceRule {
    enum class Mode {
        SetCmyk,        // write `cmyk` as DeviceCMYK
        ConvertToCmyk,  // convert the matched colour to DeviceCMYK through its own alternate
    };

    Mode mode = Mode::SetCmyk;
    /** ConvertToCmyk only: match every Separation / DeviceN colour. */
    bool anySpot = false;
    /** Match the source's colour space and colorants regardless of tint (spots). */
    bool anyTint = false;
    /** Colour to match (ignored when `anySpot`). */
    ObjColor source;
    /** Target for SetCmyk, components 0..1. */
    float cmyk[4] = {0.f, 0.f, 0.f, 0.f};
    /** Component tolerance (0..1) for exact matches. */
    float tolerance = 0.005f;
};

struct ReplaceStats {
    int pagesProcessed = 0;
    /** Colour settings (fills + strokes) that were rewritten. */
    int colorsReplaced = 0;
    /** Matches that could not be converted and were left unchanged. */
    int conversionFailures = 0;
    /** Colours that could not be read and were left unchanged. */
    int unreadableColors = 0;
};

/** First rule that matches `color`, or nullptr. Order matters: put specific rules first. */
const ReplaceRule* firstMatchingRule(const std::vector<ReplaceRule>& rules, const ObjColor& color);

/** One-line description for the pending-changes list. */
std::string describeRule(const ReplaceRule& rule);

/**
 * Opens `inPath` (a PDF) in its own MuPDF context, rewrites page colours according to `rules`
 * (first matching rule wins) and writes the result to `outPath`. The input file and the viewer's
 * open document are never modified.
 *
 * `pageIndex` < 0 processes every page; otherwise only that page.
 * Not processed: annotations, tiling patterns, shadings, images. Form XObjects used by the page
 * are rewritten in place (so every page using them changes).
 */
bool replaceColorsInFile(const std::string& inPath, const std::string& outPath,
                         const std::vector<ReplaceRule>& rules, int pageIndex, ReplaceStats* stats,
                         std::string* error);

}  // namespace pdffix
