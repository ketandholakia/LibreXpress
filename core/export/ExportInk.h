// ExportInk: ink identity, advisory classification, document-wide inventory, absent-ink semantics and
// deterministic Windows-safe output naming. Qt-free and file-system-free (names are computed, never created).
#pragma once

#include <string>
#include <vector>

#include "export/ExportTypes.h"

namespace pdffix::pexport {

/** Per-page presence of an ink (Phase 8.1 brief section 10). */
enum class InkPresence {
    Present,               // declared on the page and inked (non-zero coverage measured)
    PresentZeroCoverage,   // declared on the page but renders no ink; still PRESENT for policy purposes
    Absent,                // known not to occur on the page
    Unavailable            // the scanner could not determine inks for this page (identity unavailable)
};
const char* toString(InkPresence);

/** Where a colorant comes from on a page (Phase 8.3). */
enum class ColorantOrigin { Process, Separation, DeviceN };

/** What a page scanner reports for one ink on one page. maxCoverage < 0 means "not measured". */
struct PageInk {
    InkIdentity ink;
    double maxCoverage = -1.0;      // 0..100 of full ink, at the measurement resolution; negative = not measured
    ColorantOrigin origin = ColorantOrigin::Process;
    int separationIndex = -1;       // position in MuPDF's page separation list (process inks: -1)
    std::string definitionKey;      // structural key of the colour space that declares this colorant ("" = not scanned);
                                    // two different keys for one Separation name = conflicting alternate definitions
};
struct PageInkReport {
    int pageIndex = 0;
    bool identityAvailable = true;  // false => every ink is Unavailable on this page
    std::vector<PageInk> inks;      // inks DECLARED on the page
    int measurementErrors = 0;      // MuPDF content-affecting errors seen while measuring this page (0 = clean)
    std::vector<ExportIssue> issues;  // page-level ink identity problems (warnings), e.g. inks MuPDF does not declare
};

struct InkInventoryEntry {
    InkIdentity ink;
    std::vector<int> pages;               // 0-based page indices of the inventory (parallel to presence)
    std::vector<InkPresence> presence;    // parallel to pages
    bool presentOnAnyPage() const;
    bool absentOnAllPages() const;
};

struct InkInventory {
    std::vector<InkInventoryEntry> inks;  // order: C, M, Y, K when present, then others in first-appearance order
};

/** Advisory classification from the colorant name. Never used to exclude an ink automatically. */
InkCategory classifyInk(const std::string& name);

/** Builds the identity for a colorant name: Cyan/Magenta/Yellow/Black exact names are NOT assumed process here;
 *  the scanner states process-ness via channel. */
InkIdentity makeProcessInk(ProcessChannel channel);
InkIdentity makeSpotInk(const std::string& name);

/**
 * Document-wide inventory: every ink declared on ANY page report gets an entry; presence is computed for `pages` (the exported pages).
 *  an ink that is not
 * declared on a page is Absent there, unless that page's identity is unavailable (then Unavailable for all inks).
 * Process inks are listed first in C,M,Y,K order, but only if some report declares them.
 */
InkInventory buildInkInventory(const std::vector<int>& pages, const std::vector<PageInkReport>& reports);

/** True if `ink` is chosen by `sel`. */
bool inkSelected(const InkSelection& sel, const InkIdentity& ink);

/**
 * Phase 8.3 identity checks over all page reports (document-wide). Returns warnings only; it never merges or drops an
 * ink. Detected: one Separation name declared with different alternate definitions (on a page or across pages), and
 * distinct inks whose names differ only by letter case (separate inks that collide in case-insensitive file names).
 */
std::vector<ExportIssue> inkIdentityIssues(const std::vector<PageInkReport>& reports);

// ---- naming -------------------------------------------------------------------------------------------------------
/** Windows-safe single path component (no separators). Preserves valid Unicode; see ExportInk.cpp for the rules. */
std::string sanitizeFileComponent(const std::string& utf8, size_t maxBytes = 80);

/** Case-folded key (Windows file systems are case-insensitive, Unicode-aware). */
std::string foldCaseKey(const std::string& utf8);

/** Makes `names` unique under case-insensitive comparison by appending "-2", "-3"... to later duplicates, in order. */
void makeUniqueCaseInsensitive(std::vector<std::string>* names);

}  // namespace pdffix::pexport
