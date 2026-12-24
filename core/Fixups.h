#pragma once
#include "Cancellation.h"
#include "PdfPublication.h"
#include "PreflightProfile.h"
#include "export/ExportFileOps.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace pdffix {

/** Automatic-bleed strategy for the "bleed" fix-up. */
enum class BleedMode {
    Mirror,        // wrap the page in a Form XObject and mirror the edge artwork
    ExtendEdges,   // fill the bleed strips with each edge's flat process color
    ScaleArtwork,  // scale a single full-trim background about the trim center
};

struct FixupSelection {
    bool hairlines = false;
    bool blackText = false;
    bool dielines = false;
    bool spotMapping = false;
    std::map<std::string, std::string> spotNames;
    bool bleed = false;
    BleedMode bleedMode = BleedMode::Mirror;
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
    /** True when the scale-artwork bleed mode changes the trim content by design. */
    bool trimContentScaledByDesign = false;
};

/** Read-only document-wide preview. Does not write a PDF. */
bool previewFixups(const std::string& input, const PreflightProfile& profile,
                   const FixupSelection& selection, FixupReport* report, std::string* error);
/** Save a NEW PDF after re-opening, rescanning, and verifying every page. */
bool applyFixups(const std::string& input, const std::string& output,
                 const PreflightProfile& profile, const FixupSelection& selection,
                 FixupReport* report, std::string* error);
bool applyFixups(const std::string& input, const std::string& output,
                 const PreflightProfile& profile, const FixupSelection& selection,
                 const CancellationToken& cancel,
                 const std::shared_ptr<pexport::IFileOps>& ops,
                 const pexport::FileStat* expectedSource,
                 FixupReport* report,
                 PdfPublishResult* publishResult,
                 std::string* error);
/** True when the profile lists this ink as a technical die-line spot. */
bool isDielineSpot(const std::string& ink, const PreflightProfile& profile);
std::string formatFixupReport(const FixupReport& report);
}
