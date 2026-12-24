#pragma once

#include "Cancellation.h"
#include "PdfPublication.h"
#include "PdfSeparationEngine.h"
#include "export/ExportFileOps.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace pdffix {

/**
 * Moves everything printed in one spot ink onto another spot ink across the whole document and
 * removes the first ink. See docs/prepress/INK_MERGE_SPEC.md. Not the spot-mapping fix-up
 * (FixupSelection::spotNames), which only renames an ink.
 */
struct InkMergeRequest {
    std::map<std::string, std::string> sourceToTarget;  // exact names
};

struct InkMergeReport {
    int plainColours = 0;                // Separation colour settings that will move
    int mixedColours = 0;                // DeviceN colour settings that will be rewritten
    int combined = 0;                    // mixedColours where two or more tints are combined
    std::vector<std::string> blockers;   // empty = can be applied
    std::vector<std::string> warnings;
};

/**
 * Read-only: rewrites and checks a copy in memory and writes no file. Returns true when the document
 * could be inspected; a merge that must be refused is reported in `blockers`, not as an error.
 */
bool previewInkMerge(const std::string& input, const InkMergeRequest& request, InkMergeReport* report,
                     std::string* error, const CancellationToken& cancel = {});

/** Stages the merged PDF, reopens and verifies it, and publishes it to an unused path (publishVerifiedPdf). */
bool applyInkMerge(const std::string& input, const std::string& output, const InkMergeRequest& request,
                   const CancellationToken& cancel, const std::shared_ptr<pexport::IFileOps>& ops,
                   const pexport::FileStat* expectedSource, InkMergeReport* report,
                   PdfPublishResult* publishResult, std::string* error);

/** True for an ink that a merge may use as source or target: not a process ink, /All or /None. */
bool isMergeableInk(const std::string& ink);

/** One line for the pending-changes list. */
std::string describeInkMerge(const std::string& source, const std::string& target);

/** The first difference between a merged page and what the original plates say it should be. */
struct MergedPlateDifference {
    enum class Kind {
        None,
        Layout,       // sizes, ink names or plate counts do not fit together
        SourceLeft,   // a source plate is still there
        PlateAdded,   // a plate the original does not account for
        OtherPlate,   // a plate that has nothing to do with the merge changed
        TargetPlate,  // the target plate is not the combined tint: separate objects overlap
    };
    Kind kind = Kind::None;
    std::string plate;
    std::string source;  // TargetPlate only: the source ink at that pixel
    int x = 0;
    int y = 0;
    std::string note;
};

/**
 * The plate check for an ink merge (specification section 7). Unlike compareMappedPlates, which
 * expects the per-pixel maximum, a target plate must be the combined tint of the original source and
 * target plates. Two levels of difference are allowed where at least two of them have ink, none
 * elsewhere. Both renders must have been made without antialiasing. A blank plate may be missing
 * from `merged`, because a merge removes unused definitions.
 */
MergedPlateDifference compareMergedPlates(const PageSeparation& original, const PageSeparation& merged,
                                          const std::map<std::string, std::string>& sourceToTarget);

/** Tests only: called with the name of every step just before cancellation is checked. */
void setInkMergeStepHookForTest(std::function<void(const char* step)> hook);

}  // namespace pdffix
