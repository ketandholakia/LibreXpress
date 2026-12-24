#pragma once
#include "Cancellation.h"
#include "Fixups.h"
#include "PdfPublication.h"
#include "PreflightProfile.h"
#include "export/ExportFileOps.h"
#include <memory>
#include <string>
#include <vector>

namespace pdffix {

const char* bleedModeName(BleedMode mode);
/** Accepts "mirror", "extend", "scale" (case-insensitive); false on anything else. */
bool bleedModeFromName(const std::string& name, BleedMode* out);
/** The per-mode verification note reported after a verified Save As. */
std::string bleedVerificationNote(BleedMode mode);

/** One page's plan: add bleed or skip with the exact user-facing reason. */
struct BleedPageDecision {
    int page = 0;          // 0-based
    bool fix = false;
    std::string reason;    // empty when fix
    /** Mode 2 only: the flat CMYK edge fill colors (0..1), edge order
     *  left (x0), bottom (y0), right (x1), top (y1). Valid only when fix. */
    float edgeColors[4][4] = {};
};

struct BleedPlan {
    BleedMode mode = BleedMode::Mirror;
    float amountPt = 0.f;
    std::vector<BleedPageDecision> pages;
    int fixCount() const;
    int skipCount() const;
};

/** Read-only per-page plan (no PDF is written). Mode 2 renders the edge strips
 *  to detect flat colors, so this can take a moment on large documents. */
bool planBleed(const std::string& input, const PreflightProfile& profile,
               BleedMode mode, BleedPlan* plan, std::string* error);

/** Writes a NEW PDF adding bleed to exactly the plan's fixed pages; skipped
 *  pages and their boxes are left untouched. */
bool writeBleed(const std::string& input, const std::string& output, const BleedPlan& plan,
                std::string* error);

/** Full Save-As flow: plan, write to a private staging dir, verify, and publish without replace.
 *  Documents with nothing to fix are copied and verified (like the other fix-ups).
 *  Never overwrites; removes staging files on any failure. */
bool applyBleed(const std::string& input, const std::string& output,
                const PreflightProfile& profile, BleedMode mode,
                FixupCount* report, std::string* error);
bool applyBleed(const std::string& input, const std::string& output,
                const PreflightProfile& profile, BleedMode mode,
                const CancellationToken& cancel,
                const std::shared_ptr<pexport::IFileOps>& ops,
                const pexport::FileStat* expectedSource,
                FixupCount* report,
                PdfPublishResult* publishResult,
                std::string* error);

/** Re-opens `output` and verifies every page the plan fixed: raw boxes
 *  (TrimBox unchanged, BleedBox = TrimBox +/- amount, Crop/Media enclosing),
 *  spot names unchanged, preflight bleed findings gone; modes Mirror and
 *  ExtendEdges also require a 0% inside-trim plate compare, Mirror also that
 *  every mirrored strip equals the flipped inside strip (a 0.5% tolerance
 *  absorbs sub-pixel antialiasing of exactly mirrored glyph edges; the trim
 *  line itself cannot sit on the raster grid, so one trim-adjacent pixel
 *  column is excluded), ExtendEdges also that each filled strip renders as the
 *  detected flat color, ScaleArtwork geometrically (the single background must
 *  cover the bleed box). Skipped pages must keep their boxes unchanged. */
bool verifyBleedOutput(const std::string& original, const std::string& output,
                       const PreflightProfile& profile, const BleedPlan& plan,
                       std::string* error);

}  // namespace pdffix
