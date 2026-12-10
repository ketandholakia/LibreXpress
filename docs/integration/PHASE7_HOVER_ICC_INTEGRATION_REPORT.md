# Combined Integration Report: Phase 7 + Mouse Hover Inspector + ICC Colour Fixes

- **Integration branch**: `integration/phase7-hover-icc` in `D:\ketan\github\pdffix_combined_integration`
- **Base (`main`)**: `39ed588`
- **Incorporated branches**:
  1. `phase7-image-inspection` (`86ad89e`, 35 commits, fast-forward)
  2. `feature/hover-inspector` (`5d70177`, 1 commit, clean merge + Alt-key gating `3889398`)
  3. `fix/flattened-rgb-icc` (`f513d2e`, 1 commit, clean merge + `ObjectScanner` RAII ICC guard `823e1ff`; golden hashes held at `main` pending approval)

## Conflict & Semantic Compatibility

* **Textual conflicts**: 0 (both `feature/hover-inspector` and `fix/flattened-rgb-icc` auto-merged cleanly).
* **Semantic conflict found & resolved (`823e1ff`)**: Removing `fz_disable_icc(ctx)` in `PdfSeparationEngine::loadDocument` altered `ObjectScanner`'s `fz_convert_color` outputs for 908 checks across 63 baseline files in `scanner_equivalence_test`. Adding an RAII `fz_disable_icc` / `fz_enable_icc` guard inside `PdfSeparationEngine::scanObjects` restored `10,634/10,634` checks (`0` failures, `16,440` PageObjects unchanged) while keeping plate rendering ICC-enabled.
* **Shared MuPDF context locking**: All production and test `core/`/`app/` contexts use `pdffix::newMupdfContext`; `spikes/phase7_4_jpx_repro.py` passed `10/10` child-process scenarios (`rc=0`) after ICC integration.

## Verification Summary

* **CTest (25 targets)**: 24/25 pass (`core_test`, `image_*`, `scanner_equivalence_test`, `ui_smoke_test`, `theme_test`, `icons_test`, `segmented_control_test`, `images_panel_test`, `phase7_7_integration_test`, `phase7_8_acceptance_test`, `hover_card_test`, `combined_integration_test`, `panels_test`, `workspace_test`, `workspace_layout_test`, `screen_geometry_test`, `accessibility_test`); `render_golden_test` reports the 10 expected ICC/spot differences (`docs/integration/ICC_RENDERING_DIFFERENCE_REPORT.md`).
* **Hover during 150-page scan (`combined_integration_test`)**: hover median `39.4 us`, worst `388.2 us`, peak working set `221.4 MB`.
* **Pending manual QA & release blockers**: Live desktop windowing, mouse drag-docking, multi-DPI scaling, Narrator/NVDA screen-reader passes, ICC fixture redistribution rights, Qt LGPL / MuPDF AGPL corresponding-source packaging, and project-owner approval of the 10 ICC golden hashes.
