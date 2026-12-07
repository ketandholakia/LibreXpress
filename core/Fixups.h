#pragma once
#include "PreflightProfile.h"
#include <map>
#include <string>
#include <vector>

namespace pdffix {
struct FixupSelection {
    bool hairlines = false;
    bool blackText = false;
    bool dielines = false;
    bool spotMapping = false;
    std::map<std::string, std::string> spotNames;
};
struct FixupCount {
    std::string name;
    int willChange = 0;
    int changed = 0;
    int skipped = 0;
    std::vector<std::string> reasons;
    bool verified = false;
    std::string verification;
};
struct FixupReport {
    std::vector<FixupCount> fixes;
    int pages = 0;
    bool appearanceExpectedToChange = false;
};

/** Read-only document-wide preview. Does not write a PDF. */
bool previewFixups(const std::string& input, const PreflightProfile& profile,
                   const FixupSelection& selection, FixupReport* report, std::string* error);
/** Save a NEW PDF after re-opening, rescanning, and verifying every page. */
bool applyFixups(const std::string& input, const std::string& output,
                 const PreflightProfile& profile, const FixupSelection& selection,
                 FixupReport* report, std::string* error);
std::string formatFixupReport(const FixupReport& report);
}
