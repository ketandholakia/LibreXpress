# QR-5A: TIFF Export Safety and Qualification Closure Report

**Branch:** `quality/core-print-remediation`  
**Starting HEAD:** `2bffb80` (QR-5 docs; QR-5 implementation `e6adf28`)  
**QR-5A Implementation Commit:** `e7c2059` (`e7c20595836e812d4edcd49a1480271e58a31c9c`)  
**Approved Golden SHA-256:** `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` (unchanged)  
**Local Executable:** `D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe` (`SHA256: 32E0968405AAB0C6FD6FC9832AB01BD91C87B1AB3853B49CB1A64F6403F6CBEE`)  
**Fresh Detached Executable:** `D:\ketan\github\pdffix_quality_deps\qr5a_fresh_build\LibreXpress.exe` (`SHA256: 0A94E0E161270A5DC4B5233474791ABB411893E4619940D7A91A97963B599B58`)

---

## 1. Executive Summary & GO/NO-GO Recommendation

**Recommendation: GO** for QR-5 / QR-5A owner acceptance and proceeding to QR-6.

QR-5A resolves all four closure items identified during the read-only QR-5 final qualification review:
1. **Plan-Bound Technical-Ink Acknowledgement:** `CompositeInkPolicy::acknowledgedTechnicalFoldKey` binds acknowledgement to a deterministic SHA-256 (`computeTechnicalInkFoldKey`) over source SHA-256, source kind (`OriginalPdf` vs `AcceptedAfterPreview`), `DocumentGeneration`, `previewRevision`, composite colour mode, technical-ink fold policy, sorted page indices, and sorted affected technical ink names.
2. **Deterministic Full-Page Cancellation:** Added `setRasterDrawHookForTest()` and `lastRasterAbortedMidDrawForTest()` in `ExportRasterizer`, synchronizing cancellation in `testM3FullPageCancellation` after actual entry into `fz_run_display_list` / `CancelCheckDevice` (replacing the 80 ms sleep).
3. **Actual-Application Export Coverage:** Added Scenario A (missing negative 1-bit plate), Scenario B (technical-ink acknowledgement & `PageScope` invalidation in `ExportForPrintDialog`), and Scenario C (Gray 1-bit UI controls & RGB/CMYK `Bits8` reset) to `export_app_integration_test.cpp` and `export_dialog_test.cpp`.
4. **Complete Mutation Evidence:** Added and verified 4 isolated mutations (`mutation_1_m3_cancel_disabled.log`, `mutation_2_backend_ack_bypass.log`, `mutation_3_stale_ack_accepted.log`, `mutation_4_invalid_mode_bitdepth.log`).

---

## 2. Stage A & B — Plan-Bound Technical-Ink Acknowledgement

- **`core/export/ExportTypes.h` & `ExportPlanner.cpp`:** `computeTechnicalInkFoldKey()` hashes `source.sha256`, `source.kind`, `source.generation`, `source.previewRevision`, `settings.colorMode`, `settings.compositeInks.technicalInks`, sorted `pageIndices`, and sorted `technicalInks`.
- **`ExportPlanner::planExport()` & `TiffExportBackend::exportComposite()`:** Both independently compute and verify `acknowledgedTechnicalFoldKey`. Unrelated settings (`dpi`, `compression`, `destination`) do not invalidate a valid key, while source, preview revision, colour mode, page scope, or affected technical ink changes invalidate it.
- **`app/ui/dialogs/ExportForPrintDialog.cpp`:** Added `exportTechnicalInksPolicy` combo (`OmitFromComposite` default / `FoldIntoComposite`) and `ackTechFoldKey_` / `pendingTechFoldKey_` tracking; changing `PageScope`, source, or affected inks automatically unchecks `ackTechFoldCheck_` and disables Export until re-acknowledged. Neither `acknowledgeTechnicalInkFold` nor `acknowledgedTechnicalFoldKey` is persisted in `QSettings` or JSON presets.
- **Verified in `quality_qr5_core_test.cpp` (Section 5):** Page 1 `DieCut` ack survives `dpi`/`compression` change, invalidates on `AllPages` (naming `DieCut` & `Varnish`), invalidates on `sha256` and `previewRevision` changes, rejects direct `TiffExportBackend::exportFile()` bypass with stale key (`ink.technical_fold_unacknowledged`), does not require ack for `Plates` or ordinary spots, and never bypasses QR-4A `render.unsupported_visibility`.

---

## 3. Stage C — Deterministic Full-Page Cancellation

- `testM3FullPageCancellation` waits deterministically on `setRasterDrawHookForTest()` (fired inside `CancelCheckDevice::ccAborted` during `h_renderBand()` -> `fz_run_display_list`) before calling `job.cancel()`, and asserts `res.terminal == ExportState::Cancelled`, `lastRasterAbortedMidDrawForTest() == true`, `res.published.empty()`, `res.cleanupComplete == true`, and unchanged sentinel destination bytes.
- Documented uninterruptible boundaries remain unchanged: individual in-flight `fz_paint_image` decodes, single giant paths inside `draw-device`, and `h_measurePage()` during `inspectDocument()`.

---

## 4. Stage D — Actual-Application Export Scenarios

- **Scenario A (`export_app_integration_test.cpp`):** Opens 2-page PDF (`SpotMiss` on page 1 only, absent on page 2) in `MainWindow`, exports `Plates` + `Bits1` + `CcittG4` + `Negative` + `All pages` via `ExportForPrintDialog`, verifies `FillOrder=1`, decodes via MuPDF `fz_open_faxd` and `readTiffBack()`, and confirms page 2 sample SHA differs from all-zero paper.
- **Scenario B (`export_app_integration_test.cpp`):** Opens 2-page PDF (Page 1 `DieCut`, Page 2 `Varnish`), switches to `CompositeCmyk` + `FoldIntoComposite`, verifies `exportSubmit` disabled until `exportAcknowledgeTechnicalFold` is checked, expands scope to `All pages` and confirms `exportAcknowledgeTechnicalFold` unchecks and `exportSubmit` disables, then re-acknowledges, exports, and decodes via Python Pillow 13.0.0.
- **Scenario C (`export_dialog_test.cpp`):** Verifies `Gray` exposes `exportBitDepth`, `Bits1` exposes `exportThreshold`, `TIFF photometric interpretation`, and `CcittG4`, `Plate polarity` stays hidden, switching to `CompositeRgb` or `CompositeCmyk` resets `exportBitDepth` to `Bits8` and removes `CcittG4`, and `CompositeRgb + Bits1` is rejected by `checkBackendCapabilities()`.

---

## 5. Stage E — Mutation Evidence

| Mutation | Target | Result | Evidence |
|---|---|---|---|
| **1. Disabled M3 cooperative cancel** | `ExportRasterizer.cpp` `ccAborted()` returns `false` | **DETECTED** (`FAIL 455: lastRasterAbortedMidDrawForTest()`, `EXIT=1`) | `spikes/evidence/quality/qr5a/mutation_1_m3_cancel_disabled.log` |
| **2. Backend ack bypass** | `TiffExportBackend.cpp` `exportComposite()` guard bypassed | **DETECTED** (`FAIL 548/549: !bs.isOk()`, `EXIT=1`) | `spikes/evidence/quality/qr5a/mutation_2_backend_ack_bypass.log` |
| **3. Stale ack accepted** | `ExportPlanner.cpp` ignores `acknowledgedTechnicalFoldKey` mismatch | **DETECTED** (`5 FAILURE(S)`, `EXIT=1`) | `spikes/evidence/quality/qr5a/mutation_3_stale_ack_accepted.log` |
| **4. Invalid mode/bitdepth** | `ExportValidation.cpp` allows `composite + Bits1` | **DETECTED** (`FAIL 266: validateSettings`, `EXIT=1`) | `spikes/evidence/quality/qr5a/mutation_4_invalid_mode_bitdepth.log` |

---

## 6. Stage F — Qualification Results

| Check | Local (`release`) | Fresh Detached (`e7c2059`) | Evidence |
|---|---|---|---|
| **Release Build (Compile 4 / Link 1)** | PASS (`[72/72]`) | PASS (`[283/283]`) | `local_build.log`, `fresh_build.log` |
| **Serial CTest (`-j 1`)** | **51/51 PASS** (`436.17 s`) | **51/51 PASS** (`393.68 s`) | `local_ctest.log`, `fresh_ctest.log` |
| **Rendering Goldens (`23/23`)** | **23/23 PASS** | **23/23 PASS** | `local_goldens.log`, `fresh_goldens.log` |
| **Golden Manifest SHA-256** | `8FB4953F...A5F15D9C` | `8FB4953F...A5F15D9C` | `local_golden_sha256.log`, `fresh_golden_sha256.log` |
| **Scanner Equivalence** | **10,634/10,634 PASS** | **10,634/10,634 PASS** | `local_scanner.log`, `fresh_scanner.log` |
| **JPX Concurrency (`5` rounds)** | **41/41 PASS** (`0` crashes) | — | `local_jpx.log` |
| **QR-3B 10x `phase7_7_integration_test`** | **10/10 PASS** (`61` checks/run) | — | `local_phase7_7_10x.log` |

---

## 7. Remaining Limitations

- External commercial RIP / CTP hardware validation, screening/halftoning, and real `>4 GiB` BigTIFF decoding remain outside QR-5/QR-5A scope.
- QR-6 (`H7`, `H11`, `M10`, `M11`, `M18`, `M19`) and QR-7 (`H10`, `M12–M17`, `M20`) remain open for their respective phases.
