# Combined Integration Report: Phase 7 + Mouse Hover Inspector + ICC Colour Fixes

- **Integration branch**: `integration/phase7-hover-icc` in `D:\ketan\github\pdffix_combined_integration`
- **Base (`main`)**: `39ed588`
- **Incorporated branches**:
  1. `phase7-image-inspection` (`86ad89e`, 35 commits, fast-forward)
  2. `feature/hover-inspector` (`5d70177`, 1 commit, clean merge + Alt-key gating `3889398`)
  3. `fix/flattened-rgb-icc` (`f513d2e`, 1 commit, clean merge + `ObjectScanner` RAII ICC guard `823e1ff` + ICC separation regression test `a9d7385` + approved 10-case golden update `dd402fc`)
  4. Packaging & verification (`b84aeb3`: portable ZIP naming, user guide staging, Inno Setup 6 config)

## Conflict & Semantic Compatibility

* **Textual conflicts**: 0 (both `feature/hover-inspector` and `fix/flattened-rgb-icc` auto-merged cleanly).
* **Semantic conflict found & resolved (`823e1ff`)**: Removing `fz_disable_icc(ctx)` in `PdfSeparationEngine::loadDocument` altered `ObjectScanner`'s `fz_convert_color` outputs for 908 checks across 63 baseline files in `scanner_equivalence_test`. Adding an RAII `fz_disable_icc` / `fz_enable_icc` guard inside `PdfSeparationEngine::scanObjects` restored `10,634/10,634` checks (`0` failures, `16,440` PageObjects unchanged) while keeping plate rendering ICC-enabled.
* **Shared MuPDF context locking**: All production and test `core/`/`app/` contexts use `pdffix::newMupdfContext`; `spikes/phase7_4_jpx_repro.py` passed **41/41** isolated child-process runs (`0` crashed/abnormal terminations, `rc=0`) after the final ICC golden update.

## Verification Summary

* **CTest (25 targets)**: **25/25 pass (100%, 166.70 s)** including `render_golden_test` (23/23 cases), `core_test` (with new `image_icc.pdf` + `cmyk_spot_test.pdf` ICC separation checks), `scanner_equivalence_test`, `image_*`, `images_panel_test`, `phase7_7_integration_test`, `phase7_8_acceptance_test`, `hover_card_test`, `combined_integration_test`, `ui_smoke_test`, `theme_test`, `icons_test`, `segmented_control_test`, `panels_test`, `workspace_test`, `workspace_layout_test`, `screen_geometry_test`, and `accessibility_test`.
* **Fresh-checkout verification (`b84aeb3`)**: Clean detached worktree `D:\ketan\github\pdffix_combined_cleancheck` configured, built (188 Ninja steps), and passed **25/25 CTest targets (172.23 s)** with `render_hashes.txt` SHA-256 `8fb4953f837a141b173645c30b33c2f2345e8f1f9ca63cf331c0be28a5f15d9c`.
* **Packaged executable verification**: Copied `dist/LibreXpress-win64/` to an isolated temp folder with minimal `PATH`, opened `image_icc.pdf` (`VisibleHwnd` `'sample_test.pdf - LibreXpress'`), and closed cleanly via `WM_CLOSE` with **`ExitCode=0`**.
* **Hover during 150-page scan (`combined_integration_test`)**: hover median `39.4 us`, worst `388.2 us`, peak working set `221.4 MB`.
* **Pending manual QA & release blockers**: Clean target-PC QA (without Qt/VS/MuPDF/CorelDRAW), Inno Setup 6 installation authorization to compile `LibreXpress-0.1.0-Setup-x64.exe`, live desktop windowing / Narrator / NVDA screen-reader passes, and Qt LGPL / MuPDF AGPL corresponding-source packaging for public release.
