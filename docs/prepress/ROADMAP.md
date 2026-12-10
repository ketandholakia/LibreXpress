# Prepress roadmap (canonical numbering)

Updated 2026-12-10 for owner decision D1 (Phase 8 print export plan).

| Phase | Scope | Status |
|---|---|---|
| 7 | Image inspection (7.0-7.8), hover inspector, ICC plate rendering | Accepted for integration; on main |
| **8** | **Professional print export: composite and separation TIFF, vector EPS/PostScript, raster fallbacks** (`PHASE8_PRINT_EXPORT_PLAN.md`) | **8.0 feasibility in progress; 8.1+ not authorized** |
| 9 | Barcode inspection (was Phase 8) | Not started on this line; unfinished spike lives on branch `phase5-images-barcodes` |
| 10 | ICC-aware display (was Phase 9) | Largely delivered by the hover/ICC integration; remaining scope to be reviewed |
| 12 | PDF/X conformance rules (was Phase 11) | Not started |

`PHASE7_IMAGE_INSPECTION_PLAN.md` keeps its original wording (Phase 8 = barcodes, 9 = ICC display, 11 = PDF/X) as a
historical record; this file supersedes it. The untracked `DEVELOPMENT_PLAN.md` in the `pdffix_desktop` worktree uses a
different scheme and was deliberately not edited by this change.
