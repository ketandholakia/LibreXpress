#pragma once

#include <map>
#include <string>
#include <vector>

#include "Preflight.h"

namespace pdffix {

struct PreflightRuleConfig {
    bool enabled = true;
    Severity severity = Severity::Warning;
};

/** A named, serializable set of preflight limits and per-rule settings. */
struct PreflightProfile {
    std::string name = "Label flexo";
    PreflightLimits limits;
    std::map<std::string, PreflightRuleConfig> rules;
    std::vector<std::string> dielineSpotNames;
    /** Opt-in document-wide fix-ups. Keys unknown to this version are ignored on load. */
    std::map<std::string, bool> fixups;
    /** Bleed fix-up strategy: "mirror", "extend" or "scale". Unknown values keep the default. */
    std::string bleedMode = "mirror";
    /** Explicit source spot name -> destination spot name; never inferred for execution. */
    std::map<std::string, std::string> spotMappings;
};

PreflightProfile labelFlexoProfile();
PreflightProfile offsetProfile();
PreflightProfile digitalProfile();
std::vector<PreflightProfile> builtInProfiles();

/** Unknown JSON keys are ignored; omitted fields retain their profile defaults. */
bool loadPreflightProfile(const std::string& path, PreflightProfile* out, std::string* error);
bool savePreflightProfile(const PreflightProfile& profile, const std::string& path, std::string* error);

}  // namespace pdffix
