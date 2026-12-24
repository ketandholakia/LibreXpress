#pragma once

#include <string>
#include <map>
#include <vector>

#include "ObjectModel.h"
#include "Cancellation.h"
#include "export/ExportFileOps.h"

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
        SetSpotTint,    // change only the tint of the qualified Separation
    };
    enum class OverprintChange { Preserve, Enable, Disable };
    enum class OpmChange { Preserve, Zero, One };
    enum class ChannelScope { FillAndStroke, FillOnly, StrokeOnly };

    Mode mode = Mode::SetCmyk;
    /** False for overprint-only rules (preserves source colour operands and ink identity). */
    bool changeColor = true;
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
    /** OE-3 rule: compare only explicit DeviceCMYK settings, never an alternate or ICCBased space. */
    bool deviceCmykOnly = false;
    float spotTint = 0.f;
    std::string spotDefinition;
    std::string spotSourceSha256;
    OverprintChange fillOverprint = OverprintChange::Preserve;
    OverprintChange strokeOverprint = OverprintChange::Preserve;
    OpmChange opm = OpmChange::Preserve;
    ChannelScope channelScope = ChannelScope::FillAndStroke;
};

inline bool hasOverprintChange(const ReplaceRule& rule) {
    return rule.fillOverprint != ReplaceRule::OverprintChange::Preserve ||
           rule.strokeOverprint != ReplaceRule::OverprintChange::Preserve ||
           rule.opm != ReplaceRule::OpmChange::Preserve;
}

/**
 * A spot ink given CMYK values. `cmyk` is the full tint; lighter tints get proportionally lighter
 * values. Reaches nested artwork like ConvertToCmyk, but not gradients, images, DeviceN colours or
 * annotations (see SpotInkUse.h).
 */
inline bool isSpotToCmykRule(const ReplaceRule& rule) {
    return rule.mode == ReplaceRule::Mode::SetCmyk && rule.anyTint && !rule.anySpot && !rule.deviceCmykOnly &&
           rule.source.kind == ColorSpaceKind::Separation;
}

inline bool isNoOpRule(const ReplaceRule& rule) {
    return !rule.changeColor && !hasOverprintChange(rule);
}

struct SpotTintEligibility {
    struct Ink {
        std::string definition;
        std::vector<float> explicitTints;
    };
    std::map<std::string, Ink> inks;
    std::string sourceSha256;
    std::string reason;
    bool eligible() const { return !sourceSha256.empty() && reason.empty(); }
};

/** Admission is whole-document and read-only. Results describe the exact bytes inspected. */
SpotTintEligibility inspectSpotTintEligibility(const std::string& path, const CancellationToken& cancel = {});
bool spotTintRuleEligible(const SpotTintEligibility& eligibility, const ReplaceRule& rule, std::string* error);

struct ReplaceStats {
    int pagesProcessed = 0;
    /** Colour settings (fills + strokes) that were rewritten. */
    int colorsReplaced = 0;
    /** Matches that could not be converted and were left unchanged. */
    int conversionFailures = 0;
    /** Colours that could not be read and were left unchanged. */
    int unreadableColors = 0;
    /** Spot -> CMYK values rules: inks still in the result, with where, e.g. "Gold (gradients)". */
    std::vector<std::string> spotsLeft;
};

/** First rule that matches `color`, or nullptr. Order matters: put specific rules first. */
const ReplaceRule* firstMatchingRule(const std::vector<ReplaceRule>& rules, const ObjColor& color);

/** One-line description for the pending-changes list. */
std::string describeRule(const ReplaceRule& rule);

/**
 * Opens `inPath` (a PDF) in its own MuPDF context, rewrites page colours according to `rules`
 * (first matching rule wins) and writes the result to an unused path in the caller's private
 * staging directory. Use saveVerifiedReplacement for publishing a user-selected destination.
 *
 * `pageIndex` must be negative: legacy recursive filtering of page resources can
 * modify shared Forms. The DeviceCMYK editor only filters page content streams;
 * legacy spot conversion retains recursive filtering for document-wide runs.
 */
bool replaceColorsInFile(const std::string& inPath, const std::string& outPath,
                         const std::vector<ReplaceRule>& rules, int pageIndex, ReplaceStats* stats,
                         std::string* error, const CancellationToken& cancel = {});

bool replacementSourceMatches(pexport::IFileOps& ops, const std::string& path,
                              const pexport::FileStat& expected);

/** Stage, reopen and verify, then atomically publish to an unused destination. */
bool saveVerifiedReplacement(const std::string& input, const std::string& output,
                             const pexport::FileStat& expectedSource, int expectedPages,
                             const std::vector<ReplaceRule>& rules,
                             const CancellationToken& cancel,
                             const std::shared_ptr<pexport::IFileOps>& ops,
                             ReplaceStats* stats, std::string* error);

}  // namespace pdffix
