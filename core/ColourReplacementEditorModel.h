#pragma once

#include "ColorReplace.h"
#include "InkComponentModel.h"

#include <array>
#include <optional>

namespace pdffix {

using CmykComponents = std::array<float, 4>;

std::optional<CmykComponents> replacementSample(const InkChannelInspection& paint);
const InkComponent* spotReplacementSample(const InkChannelInspection& paint);
std::optional<ReplaceRule> makeSpotTintReplacement(const InkComponent& source, float target,
                                                   const SpotTintEligibility& context,
                                                   std::string* error);
std::optional<float> replacementNativeValue(double percent);
double replacementPercent(float native);
double replacementProcessSum(const CmykComponents& native);

/** A draft only. Returning a rule never changes the pending edit list. */
std::optional<ReplaceRule> makeCmykReplacement(const CmykComponents& source,
                                              const CmykComponents& target, float tolerance);

struct ReplacementDraftContext {
    PropertyContext paint;
    uint64_t ruleRevision = 0;
    uint64_t previewSessionRevision = 0;
    bool operator==(const ReplacementDraftContext& other) const {
        return paint == other.paint && ruleRevision == other.ruleRevision &&
               previewSessionRevision == other.previewSessionRevision;
    }
};

} // namespace pdffix
