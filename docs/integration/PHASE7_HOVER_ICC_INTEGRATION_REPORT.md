# Combined Integration Report: Phase 7 + Mouse Hover Inspector + ICC Colour Fixes

- **Integration branch**: `integration/phase7-hover-icc` in `D:\ketan\github\pdffix_combined_integration`
- **Base (`main`)**: `39ed588`
- **Incorporated branches**:
  1. `phase7-image-inspection` (`86ad89e`, 35 commits, fast-forward)
  2. `feature/hover-inspector` (`5d70177`, 1 commit, clean merge + Alt-key gating `3889398`)
  3. `fix/flattened-rgb-icc` (`f513d2e`, 1 commit, clean merge + `ObjectScanner` RAII ICC guard `823e1ff` + ICC separation regression test `a9d7385` + approved 10-case golden update `dd402fc`)
  4. Packaging, deployment docs & stability (`b84aeb3`, `3325387`, `703d222`: portable ZIP naming, user guide staging, Inno Setup 6 config, deployment guides, and `ObjectScanner::walkCurve` point-budget null-dereference fix)

## Conflict & Semantic Compatibility

* **Textual conflicts**: 0 (both `feature/hover-inspector` and `fix/flattened-rgb-icc` auto-merged cleanly).
* **Semantic conflict found & resolved (`823e1ff`)**: Removing `fz_disable_icc(ctx)` in `PdfSeparationEngine::loadDocument` altered `ObjectScanner`'s `fz_convert_color` outputs for 908 checks across 63 baseline files in `scanner_equivalence_test`. Adding an RAII `fz_disable_icc` / `fz_enable_icc` guard inside `PdfSeparationEngine::scanObjects` restored `10,634/10,634` checks (`0` failures, `16,440` PageObjects unchanged) while keeping plate rendering ICC-enabled.
* **Shared MuPDF context locking**: All production and test `core/`/`app/` contexts use `pdffix::newMupdfContext`; `spikes/phase7_4_jpx_repro.py` passed **41/41** isolated child-process runs (`0` crashed/abnormal terminations, `rc=0`) after the final ICC golden update.

## Verification Summary

* **CTest (25 targets)**: **25/25 pass (100%, 166.04 s at `703d222`)** including `render_golden_test` (23/23 cases; `render_hashes.txt` SHA-256 `8fb4953f837a141b173645c30b33c2f2345e8f1f9ca63cf331c0be28a5f15d9c`), `core_test` (with `image_icc.pdf` + `cmyk_spot_test.pdf` ICC separation checks and `testPathPointBudgetCurveCrash`), `scanner_equivalence_test`, `image_*`, `images_panel_test`, `phase7_7_integration_test`, `phase7_8_acceptance_test`, `hover_card_test`, `combined_integration_test`, `ui_smoke_test`, `theme_test`, `icons_test`, `segmented_control_test`, `panels_test`, `workspace_test`, `workspace_layout_test`, `screen_geometry_test`, and `accessibility_test`.
* **Fresh-checkout verification (`b84aeb3`)**: Clean detached worktree `D:\ketan\github\pdffix_combined_cleancheck` configured, built (188 Ninja steps), and passed **25/25 CTest targets (172.23 s)** with `render_hashes.txt` SHA-256 `8fb4953f837a141b173645c30b33c2f2345e8f1f9ca63cf331c0be28a5f15d9c` (subsequent `703d222` code fix verified with full 25/25 CTest).
* **Packaged executable & portable deployment**:
  - Local isolated-temp minimal-`PATH` verification (`ExitCode=0`, `WM_CLOSE` on `sample_test.pdf - LibreXpress`).
  - User-confirmed portable launch: LibreXpress `0.1.0` portable ZIP launched and working on another Windows PC (refreshed ZIP at `703d222`: `60,352,988` bytes, SHA-256 `a62006ee8a22dc07329df1cbb8fbb30984b7c7be3e201adb27809627270ffaa3`); full feature-by-feature clean-PC QA remains tracked separately in `docs/deployment/CLEAN_PC_QA_REPORT.md`.
* **Hover during 150-page scan (`combined_integration_test`)**: hover median `39.4 us`, worst `388.2 us`, peak working set `221.4 MB`.
* **Remaining installer, accessibility & licensing requirements**:
  - **Installer**: Inno Setup 6 (`ISCC.exe`) is not installed on the build host; authorize installation to compile `dist/LibreXpress-0.1.0-Setup-x64.exe` from `scripts/LibreXpress.iss`.
  - **Accessibility & live QA**: Manual Windows Narrator / NVDA screen-reader pass, live multi-DPI / drag-docking desktop QA, and full 10-item clean-PC feature walkthrough.
  - **Public distribution licensing**: Complete AGPL-3.0 (MuPDF) / LGPL-3.0 (Qt 6.8.3) corresponding-source / written-offer packaging and confirm no restricted ICC profiles are bundled before any public release.

## Fast-Forward-Only `main` Promotion Plan (Pending Authorization)

`main` (`39ed588`) is a direct ancestor of `integration/phase7-hover-icc` (`49` commits ahead at `703d222`, prior to this doc commit) and is not currently checked out in any worktree (leaving `pdffix_desktop` on `phase5-images-barcodes` `c6b3765` untouched).

1. **Pre-promotion check**: Confirm `git merge-base --is-ancestor 39ed588 integration/phase7-hover-icc` exits `0` and all worktrees (`pdffix_desktop`, `pdffix_phase7`, `pdffix_hover`, `pdffix_iccfix`) are undisturbed.
2. **Promote in a temporary clean worktree** (never touching `pdffix_desktop`):
   ```powershell
   git -C D:\ketan\github\pdffix_combined_integration worktree add D:\ketan\github\pdffix_main_promote main
   git -C D:\ketan\github\pdffix_main_promote merge --ff-only integration/phase7-hover-icc
   git -C D:\ketan\github\pdffix_combined_integration worktree remove D:\ketan\github\pdffix_main_promote
   ```
3. **Rollback reference**: If `main` needs to be reverted after promotion, restore `39ed588`:
   ```powershell
   git -C D:\ketan\github\pdffix_combined_integration branch -f main 39ed588
   ```
