# Suggested updates for the untracked files in `pdffix_desktop` (NOT applied)

The brief for Phase 8.1 forbids modifying the untracked `prepress-feature-checklist.md` and `DEVELOPMENT_PLAN.md` in the
`pdffix_desktop` worktree (they sit next to uncommitted barcode work). Apply these by hand, or ask for them to be applied,
when that worktree is next committed. Wording follows the checklist's `[x]` / `[~]` / `[ ]` convention; only items supported
by code, tests or evidence on branch `phase8-print-export` are ticked.

## prepress-feature-checklist.md

Status line: `Status: 2026-12-10 — Phase 8.0 feasibility complete; Phase 8.1 export foundation implemented on branch phase8-print-export (not merged).`

Export section (add or update):

- `[x]` Export feasibility (Phase 8.0): libtiff 4.7.2 static, banded rendering, page boxes/rotation/UserUnit, file-safety, Ghostscript matrix. Evidence `spikes/evidence/phase8/`.
- `[x]` Export settings model, validation and limits, Qt-free (`core/export/ExportTypes`, `ExportValidation`). Test `export_geometry_test`.
- `[x]` Export geometry: page boxes (Media/Crop/Trim/Bleed/Art), rotation, UserUnit, outward pixel rounding, page ranges. Test `export_geometry_test`.
- `[x]` Export planner: files/planes/pages, exact payload bytes, proven size bounds, classic vs BigTIFF choice, band maths, limits. Test `export_planner_test`.
- `[x]` Ink inventory and plate selection rules (document-wide discovery, zero-coverage = present, unavailable never skipped) and Windows-safe file naming. Test `export_planner_test`.
- `[x]` Immutable hashed source snapshot (original or accepted-after-preview), independent of later viewer changes. Test `export_job_test`.
- `[x]` Output transaction: new-file-only publish, rollback, stale-temp sweep, multi-process race handling. Test `export_job_test` (real files; failures are simulated).
- `[x]` Export job state machine with cancellation and cleanup, exercised with a fake backend. Test `export_job_test`.
- `[ ]` Composite TIFF export (CMYK/RGB/gray) — Phase 8.2, not authorised yet.
- `[ ]` Separation TIFF (process/spot/technical, 1-bit, multi-page, BigTIFF, polarity, mirror) — Phase 8.3.
- `[ ]` Export dialog and menu integration — Phase 8.4.
- `[ ]` Vector EPS / PostScript export — **ON HOLD**; Phase 8.5 is a colour-preservation investigation (Ghostscript configurations, possibly Poppler `pdftops`).
- `[ ]` Raster EPS / PostScript — optional, needs its own feasibility tests.
- `[~]` libtiff dependency provenance — version, checksum and licence recorded; upstream signature **not yet verified**.

Roadmap lines: `Phase 8 Professional print export — 8.0 done; 8.1 done (foundation, fake backend only); 8.2 awaiting owner approval; vector EPS/PS on hold behind the 8.5 gate.`

## DEVELOPMENT_PLAN.md

Add a "Phase 8 — Professional print export" entry mirroring `docs/prepress/ROADMAP.md` on the branch, with these points:

- TIFF track GO (libtiff 4.7.2 static, composite and separations, 1-bit, Big/multi-page, polarity, mirror).
- Vector EPS/PS ON HOLD: 8–37 % process-ink loss, overprint loss and black-plate collapse with the tested Ghostscript settings; Phase 8.5 investigates other configurations and possibly Poppler `pdftops` before anything is built.
- Banding tolerance: up to 2/255 only for complex continuous-tone content (still under investigation); exact for flat process colours, solid spots and flat overprint patches; 1-bit output judged separately by binary pixel differences.
- Phase 8.1 delivered the Qt-free `core/export/` foundation; Phase 8.2 (composite TIFF) needs project-owner approval.

Note: the numbering used here (Phase 8 = print export, Phase 9 = barcodes) differs from the older plan wording in
`pdffix_desktop`; `docs/prepress/ROADMAP.md` on the branch is the canonical mapping.
