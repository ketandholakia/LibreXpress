# Prepress roadmap (canonical numbering)

Updated 2026-12-11 for the Phase 8.2 composite TIFF implementation and its outstanding band-fidelity gate.

| Phase | Scope | Status |
|---|---|---|
| 7 | Image inspection (7.0-7.8), hover inspector, ICC plate rendering | Accepted for integration; on main |
| **8** | **Professional print export: composite and separation TIFF, vector EPS/PostScript, raster fallbacks** (`PHASE8_PRINT_EXPORT_PLAN.md`) | **8.0, 8.1, and 8.2/8.2A complete: adaptive `Automatic`/`FullPage`/`VerifiedBanded` rasterization, strict fidelity, decomposed memory model, and unsafe-output rejection verified (29/29 CTest, 23/23 goldens); pending owner review and fresh-checkout gate before Phase 8.3.** |
| 8 (TIFF track) | Composite, process/spot/technical plates, 1-bit, classic/Big/multi-page TIFF, polarity, mirror | libtiff 4.7.2 archive and signature verified. Composite CMYK/RGB/gray implementation verified in Phase 8.2A (`PHASE8_2A_RENDERING_FIDELITY_REPORT.md`). Plates and 1-bit remain Phase 8.3. |
| 8 (vector EPS/PS track) | Vector EPS and PostScript through Ghostscript | **ON HOLD.** Colour loss measured in 8.0 is unacceptable. Phase 8.5 is an investigation gate (other Ghostscript configurations, possibly Poppler `pdftops`); nothing is implemented until the owner authorises it afterwards. Raster EPS/PS is a separate optional mode with its own feasibility tests |
| 9 | Barcode inspection (was Phase 8) | Not started on this line; unfinished spike lives on branch `phase5-images-barcodes` |
| 10 | ICC-aware display (was Phase 9) | Largely delivered by the hover/ICC integration; remaining scope to be reviewed |
| 12 | PDF/X conformance rules (was Phase 11) | Not started |

`PHASE7_IMAGE_INSPECTION_PLAN.md` keeps its original wording (Phase 8 = barcodes, 9 = ICC display, 11 = PDF/X) as a
historical record; this file supersedes it. The untracked `DEVELOPMENT_PLAN.md` in the `pdffix_desktop` worktree uses a
different scheme and was deliberately not edited by this change.
