# QR-2 Completion Report — PDF Publication Integrity and Source Protection

**Status: QR-2 complete — GO for owner review only. QR-3+ and public release remain NO-GO without new authorization.**

## 1. Starting and Final HEAD
- **Starting HEAD:** `0ff7918c9c34892cb990ba6c24285179b5821bba`
- **Final production/test HEAD:** `a0c0bea` (`test(qr2): add publication safety, collision, and fault-injection tests`)
- **Documentation & evidence commit:** follows `a0c0bea` (contains only `docs/` and `spikes/evidence/quality/qr2/`).

## 2. Branch and Working-Tree State
- **Branch:** `quality/core-print-remediation`
- **Worktree:** `D:\ketan\github\pdffix_quality`
- **Fresh detached source:** `D:\ketan\github\pdffix_quality_deps\qr2_fresh_source` (detached at `a0c0bea`)
- **Fresh Release build:** `D:\ketan\github\pdffix_quality_deps\qr2_fresh_build`

## 3. Commit List
- `d48a2bb` — `docs(qr2): audit PDF write paths and define shared publication contract`
- `21cbb6f` — `core(qr2): add shared verified PDF publication lifecycle`
- `0767363` — `core(qr2): remediate TextOutline H5 publication and verification gate`
- `dc73bf2` — `core(qr2): migrate Fixups PDF publication to OutputTransaction`
- `eb06c34` — `core(qr2): migrate Bleed and PageBoxes PDF publication`
- `a0c0bea` — `test(qr2): add publication safety, collision, and fault-injection tests`

## 4. Original Defects Reproduced and Remediated
- **H5 (`TextOutline.cpp` / `MainWindow.cpp`):** Direct write to `outPath`, exact-string `inPath == outPath` check, UI missing `DontConfirmOverwrite` and existence check, and unconditional publication/return `true` despite `verifyFailures > 0` or incomplete verification.
- **Unsafe `Fixups.cpp`, `Bleed.cpp`, `PageBoxes.cpp` publication paths:** Check-then-rename (`fs::exists` + `fs::rename` which overwrites on MSVC), ad-hoc `.tmp` files outside `OwnedTempDir`, `fs::copy_file` no-op bypasses, missing `FileStat::sameFile` source-alias/source-mutation checks, and missing cancellation hooks.
- **TextOutline form-depth silent truncation:** `scanDoForm` at depth `>= 4` now marks `depthLimitHit` so the page is reported `Skipped` rather than silently vectorized.

## 5. PDF Writing Paths Audited
All persistent, preview, and test PDF write paths are catalogued in `docs/quality/QR2_PDF_WRITE_PATH_AUDIT.md`.

## 6. Shared Publication Architecture
`core/PdfPublication.{h,cpp}` (`publishVerifiedPdf` and `sourceIdentityMatches`) reuses `pexport::OutputTransaction`, `pexport::OwnedTempDir`, `pexport::IFileOps`, and `pexport::FileStat` in `pdffix_core` (Qt-free). See `docs/quality/PDF_PUBLICATION_CONTRACT.md` for the 9-stage lifecycle and commit-point semantics.

## 7. TextOutline Changes
- Migrated `outlineTextInFile` (`core/TextOutline.{h,cpp}`) to `publishVerifiedPdf`.
- Added overload accepting `CancellationToken`, `IFileOps`, `expectedSource`, and `PdfPublishResult`.
- Verification now gates publication: failed reopen, page-count mismatch, crop/media box drift, untargeted-page plate drift, failed page scan/vectorization, `verifyFailures > 0`, or exceeding `maxVerifiedPages` when `verify == true` all abort publication and leave no output file.
- `app/MainWindow.cpp` (`outlineText`) now uses `QFileDialog::DontConfirmOverwrite`, `QFileInfo::exists(outPath)`, and case-insensitive source comparison.

## 8. Fixups Changes
- Migrated `applyFixups` (`core/Fixups.{h,cpp}`) to `publishVerifiedPdf`.
- Intermediate step files are staged next to `stagedPath` inside `OwnedTempDir` with RAII cleanup; final output (including no-op copy when `temporaries.empty()`) is verified by reopening in `PdfSeparationEngine` and published via `MoveFileExW(..., 0)`.
- Existing overprint, clipping, and graphics-state algorithms (H1/H2/H3/M5/M6) were preserved untouched for QR-3.

## 9. Bleed and Page-Box Changes
- Migrated `applyBleed` (`core/Bleed.{h,cpp}`) and `writePageBoxes` (`core/PageBoxes.{h,cpp}`) to `publishVerifiedPdf`.
- `writePageBoxes` verification additionally checks that untargeted pages preserve their `crop`, `media`, `trim`, `bleed`, and `art` boxes.
- `app/MainWindow.cpp` (`editPageBoxes`) now uses `QFileDialog::DontConfirmOverwrite` and case-insensitive source comparison.
- Existing bleed and box-geometry algorithms (H4/M7/M19) were preserved untouched.

## 10. Source and Destination Protection
Protected and verified against: exact source path, case-insensitive alias, relative `./` alias, Windows hard link, pre-existing destination file, directory passed as filename, deterministic publication-time collision (`RacingReplacementOps`), source modification before commit, Unicode paths, and >260-char paths (note: `OutputTransaction` uses `\\?\` long paths while MuPDF's `pdf_save_document` is subject to Win32 `MAX_PATH` without LongPathsEnabled and aborts cleanly as `GenerationFailed`).

## 11. Verification Criteria
Every persistent PDF write verifies: reopened document validity, page count, applicable page geometry, operation-specific content/plate checks, untargeted page preservation, source `FileStat` unchanged before commit, and pre-commit cancellation.

## 12. Fault-Injection and Mutation Results
- `quality_qr2_core_test` exercises `RacingReplacementOps`, `SourceChangeOps`, `CancelAtCommitOps`, `CleanupFailOps`, and `FaultOps` (`kErrAccessDenied`, `kErrDiskFull` simulated failures).
- **Mutation test (`spikes/evidence/quality/qr2/mutation_verification_gate.log`):** Temporarily disabling `return false;` on failed `TextOutline` verification caused `quality_qr2_core_test` to fail at line 230; restoring the guard restored 100% pass.

## 13. Cancellation and Cleanup Results
- Pre-staging, generation-time, and pre-commit (`OutputTransaction::commit` before `moveNoReplace`) cancellations all return `CancelledBeforePublish`, leave no destination file, and clean up `OwnedTempDir`.
- Post-commit cancellation preserves the published output and returns `committed = true` / `Published`.
- Simulated `removeDirectory` failure returns `committed = true` / `CleanupIncomplete` with `leftovers` populated and `"Could not remove:"` in `error`.

## 14. Local Build and Complete CTest Results
- **Build (`spikes/evidence/quality/qr2/local_build.log`):** Exit 0 (`[89/89]`), `ninja: no work to do` (`local_ninja_dry_run.log`).
- **CTest (`spikes/evidence/quality/qr2/local_ctest.log`):** **47/47 PASSED** in 136.05 s (serial `-j 1`). (Note: an initial attempt without `python.exe` on `PATH` failed `export_app_integration_test` and is retained in `local_ctest_attempt1_no_python_path.log`.)

## 15. Fresh-Checkout Build and Complete CTest Results
- **Build (`spikes/evidence/quality/qr2/fresh_build.log`):** Exit 0 (`[273/273]`), `ninja: no work to do` (`fresh_ninja_dry_run.log`).
- **CTest (`spikes/evidence/quality/qr2/fresh_ctest.log`):** **47/47 PASSED** in 359.31 s (serial `-j 1`).

## 16. Golden, Scanner and JPX Results
- **Rendering goldens:** **23/23** passed in both local (`local_goldens.log`) and fresh (`fresh_goldens.log`) builds.
- **Approved golden SHA-256:** `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` unchanged in both local (`local_golden_sha256.log`) and fresh (`fresh_golden_sha256.log`).
- **Scanner equivalence:** **10,634 checks, 0 failures** in both local (`local_scanner.log`) and fresh (`fresh_scanner.log`).
- **JPX concurrency:** **10/10** isolated scenarios `ok(rc=0)`, `0` crashed/abnormal terminations (`local_jpx.log`).

## 17. Protected Worktree Verification
`spikes/evidence/quality/qr2/protected_worktrees.log` records `git worktree list` confirming all unrelated worktrees (`pdffix_objectedit`, `pdffix_export`, `pdffix_desktop`, `main`, etc.) remain untouched.

## 18. Remaining Risks and Unresolved Findings
- H1, H2, H3, M5, M6 (overprint/clipping/graphics-state) remain open for QR-3.
- H4 (`/Contents` array concatenation in `Bleed.cpp`), M7 (bleed corners), M19 (MediaBox/CropBox validation) remain tracked.
- H6 (Print intent) remains open for QR-4.
- H10 / M16 (GUI-thread blocking on `saveDocumentFixups` / `editPageBoxes` / `previewBleedInViewer`) remains open for QR-7.
- H11 (general font-traversal completeness in `PageGeometry.cpp`) remains open for QR-6.
- MuPDF's `pdf_save_document` is subject to Win32 `MAX_PATH` without LongPathsEnabled (aborts cleanly as `GenerationFailed`).

## 19. Final Executable Path and SHA-256
- **Local executable:** `D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe`
  - **SHA-256:** `14F8E2C56BB79FE4D7B78A2E97A2728FAF767920E5545246B19FED90755909F9`
- **Fresh executable:** `D:\ketan\github\pdffix_quality_deps\qr2_fresh_build\LibreXpress.exe`
  - **SHA-256:** `5277070BEE9139CFC419A29A1F438C25138B16783DD19F24A2BD9236729BD3C6`

## 20. Requirement-to-Evidence Matrix
See `docs/quality/QUALITY_REGRESSION_MATRIX.md` for the updated QR-2 requirement-to-evidence mapping.

## 21. Owner Acceptance Checklist
- [x] All audited persistent PDF output paths migrated to `OutputTransaction` / `publishVerifiedPdf`.
- [x] Source documents and pre-existing destinations preserved byte-for-byte on all collisions and failures.
- [x] Failed or incomplete `TextOutline` verification prevents publication.
- [x] Local and fresh Release builds and 47/47 serial CTest suites pass.
- [x] 23/23 rendering goldens and golden SHA-256 unchanged.
- [x] Protected worktrees untouched.

## 22. GO/NO-GO Recommendation for QR-3
**GO for owner review of QR-2.** **NO-GO to start QR-3** without separate owner authorization.
