#pragma once

#include "ColorReplace.h"

namespace pdffix {

bool spotTintMatches(float source, float candidate, float tolerance);
bool verifySpotTintOutput(const std::string& input, const std::string& output,
                          const SpotTintEligibility& source, const std::vector<ReplaceRule>& rules,
                          const CancellationToken& cancel, std::string* error);

} // namespace pdffix
