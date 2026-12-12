# Phase 8.4C application-level TIFF acceptance

## Disposition

**GO for supervised owner QA of the existing QA2 candidate; not a production-release or
distribution approval.** The development-only offscreen application harness completed all 22
planned scenarios, and the current configured Release build passed all 32 CTest tests. Desktop
visual/accessibility review, owner-operated packaged-app QA, another-PC verification, and RIP
qualification remain open. Do not distribute or replace QA2 without owner authorization. Phase
8.5 remains out of scope.

No TIFF production behavior or packaging artifact was changed in this phase. The test addition is
development-only and exercises `MainWindow` → registered `file.exportForPrint` action → the real
modeless export dialog/controller → the production planner/job/TIFF backend.

## Application matrix

The final run is `APPLICATION_MATRIX_RERUN_FINAL.log`. It reports 22 scenarios, 45 TIFF files
independently opened and decoded through libtiff, 41 additional decodes through Python/Pillow, four
Group 4 decodes through MuPDF, 169,087,295 decoded samples, and zero failures.

Coverage includes composite CMYK/RGB/gray; process, selected spot, and technical inks; 8-bit
positive and negative polarity; 1-bit threshold/Group 4; all mirror combinations; multipage
composite and per-ink output; mixed page dimensions; page-range and BleedBox selection; Accepted
After preview; collision refusal with owned-sentinel preservation; unsafe-DPI refusal; cancellation;
and controlled reservation failure/cleanup. The run checked TIFF geometry, resolution, channel
count, bit depth, photometric, compression, orientation, nonzero data, selected analytical pixels,
and multipage organization. The lifecycle case covers modeless operation, reopen, navigation,
source-generation invalidation, and preset persistence.

The application harness's independent readers are separate from the TIFF writer but are not all
independent of each other: libtiff provides the primary TIFF readback; Python/Pillow independently
decoded non-Group-4 outputs; MuPDF decoded Group 4 output. The repository's pure-Python Group 4
decoder is included in the manual owner procedure and is not claimed as run by the final matrix.
Manifest/sample semantics not asserted by the harness remain part of owner QA.

## Regressions and evidence

- Fresh detached checkout from `d2bcf1d53f80d46e2467ebe49e0ebaeffd3d7974`, with the candidate
  CMake/test changes applied: configure succeeded, all **225/225** Release build steps succeeded,
  and `D:\ketan\github\pdffix_export_deps\phase8_4c_fresh` CTest passed **32/32**. The log is
  `FRESH_CHECKOUT_CTEST.log`.
- The fresh-checkout run includes `export_app_integration_test`, `ui_smoke_test`, and
  `render_golden_test`. `ui_smoke_test` also passed alone (`UI_SMOKE_ISOLATED.log`).
- A diagnostic run in the original build tree overlapped the fresh build and reported 31/32 due
  to a transient `ui_smoke_test` before/after view-hash assertion. The fresh-checkout full run and
  isolated rerun both passed; no product/test adjustment was made for this load-related result.
- The golden-render test passed all 23 cases in the CTest run. The pre-existing Phase 8.2 golden
  reference digest is `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
- The supervised owner checklist is `OWNER_SUPERVISED_QA.md`. It records actual candidate/fixture
  paths and manual checks; it is a procedure, not owner test evidence.
- QA2 was re-identified before this work as 61,554,705 bytes with SHA-256
  `bd2eabf2b14be3a32e967e744f9a402ca12c6a2023d7b482beccf74a06c83d5a`. It was not rebuilt or
  replaced.

The fresh-checkout verification above covers the Phase 8.4C build and test addition. Prior Phase
8.4B fresh-checkout results remain historical evidence only.

## Qualifications still open

- Real desktop Light/Dark screenshots, keyboard/focus/accessibility review, display scaling, and
  long-string/resize checks.
- Owner-supervised exports and manifest hash/pixel checks against the packaged QA2 candidate.
- Another Windows PC/clean-PC launch; CorelDRAW/production RIP interoperability; BigTIFF >4 GiB.
- Any release, publication, or replacement of QA2 requires explicit owner authorization.
