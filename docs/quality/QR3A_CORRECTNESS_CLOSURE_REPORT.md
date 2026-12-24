# QR-3A — Targeted Correctness Closure Report

## 1. Handover and Baseline

- **Branch:** `quality/core-print-remediation`
- **Starting HEAD (QR-3 baseline):** `a8e8352772ba0dbfa65d1fee9915f70638584557` (`a8e8352`)
- **Qualified QR-3A implementation commit:** `545afd8bfd9d7b0b36c511a48fde2baefa455a18` (`545afd8`)
- **Local Release build:** `D:\ketan\github\pdffix_quality_deps\release`
- **Local `LibreXpress.exe` SHA-256:** `03A403068191C5BEBB7533E87E5B0EAEF9CB2BD180CE66216763B2D5E3506056`
- **Fresh detached checkout:** `D:\ketan\github\pdffix_quality_deps\qr3a_fresh_source` (`545afd8`) -> `D:\ketan\github\pdffix_quality_deps\qr3a_fresh_build`
- **Fresh `LibreXpress.exe` SHA-256:** `499EAE4E95D20458287B61B59FC0E31C25B5F20DB7F857B47FFE89BE72EA416E`
- **Approved golden-reference SHA-256 (unchanged):** `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`

---

## 2. Requirement-to-Evidence Matrix

| Section | Requirement | Verification / Action | Evidence |
|---|---|---|---|
| **A** | Baseline verification & golden SHA-256 | Verified clean tree, branch, worktrees, and golden SHA-256 `8FB4953F...` | `local_golden_sha256.log`, `fresh_golden_sha256.log` |
| **B** | Shared Form rewriting (`scanPageForms`, `pdf_filter_xobject_instance`) | Added document-wide cross-page Form usage scanning, `scanIncomplete` fail-closed refusal (exceptions/depth>=32/cycles), and `/Annots /AP`, `/ExtGState /SMask`, `/Pattern /Resources` Form refusal (`markNonPageFormRefs`). | `core/Fixups.cpp`, `quality_qr3_core_test` Sections 6a & 6b |
| **C** | Path buffering (`cm`, `W`, `W*`, multi-stream) | Added `pathDirty` flag when `cm()` occurs mid-path so `paint()` skips transforming dirty paths rather than reordering CTM vs path ops. Added multi-stream `W` clip test (`[4 0 R 5 0 R]`). | `core/Fixups.cpp`, `quality_qr3_core_test` Section 6c |
| **D** | Overprint simulation consistency (`ExportRasterizer` + `PdfSeparationEngine`) | Updated `ExportRasterizer.cpp::h_loadPage` (`enableOverprintSim`) and `measurePage` so `CompositeCmyk` and `Plates` TIFF exports create `fz_new_separations(ctx, 0)` even for fill-only `/op` pages, while RGB/Gray TIFF exports remain unaffected. Verified `MupdfRasterizer` pixel output on `/op true /OPM 1` (`px[0]==255 && px[3]==255`). | `core/export/ExportRasterizer.cpp`, `tiff_composite_export_test`, `tiff_separation_export_test`, `quality_qr3_core_test` Section 6e |
| **E** | Missing 6 mutation tests | Executed all 6 isolated mutations and retained logs.Strengthened M5 assertion in `quality_qr3_core_test.cpp` after Mutation 4 revealed `0 G` overprint flag wasn't asserted via `scanObjects`. | `spikes/evidence/quality/qr3a/mutation_1..6*.log` |
| **F** | Spot identity conflict handling (`checkSpotMappingConflicts`) | Fixed `fz_try` / C++ `std::string` unwinding discipline; added malformed `/Separation` (`len != 4` or null alt/fn) rejection, `/DeviceN` watched-name rejection, and 1 MiB tint-transform stream cap. | `core/Fixups.cpp`, `quality_qr3_core_test` Section 6f |
| **G** | Partial-success reporting (Preview vs Apply/Save As) | Generalized `previewSkippedTextShows` -> `previewSkippedOperators` returning both `skippedText` and `skippedForms`, and surfaced `skippedForms` in `previewFixups()` so Preview and Apply report identical skip counts/reasons. | `core/Fixups.cpp`, `quality_qr3_core_test` Section 6a |
| **H** | Full local & fresh-checkout qualification | Local: 63/63 build, 48/48 serial CTest, 23/23 goldens, 10634/10634 scanner, 41/41 JPX. Fresh: 275/275 build, 47/48 serial CTest (`phase7_7_integration_test` timed out under load; standalone passed 2.54s), 23/23 goldens, 10634/10634 scanner. | `local_*.log`, `fresh_*.log`, `fresh_phase7_7_diag.log` |

---

## 3. Issues Discovered and Fixes Applied

1. **Cross-page & non-page Form XObject references (`core/Fixups.cpp`):**
   - `scanPageForms` previously tracked Form usage per page without marking Forms referenced by annotation appearances (`/Annots /AP`), soft masks (`/ExtGState /SMask`), or patterns (`/Pattern /Resources`), and could leave partial results active if traversal hit depth/cycle limits.
   - **Fix:** Added `scanIncomplete` fail-closed marking across all collected Forms on any `fz_catch`, depth `>= 32`, or cycle, and added `markNonPageFormRefs()` to mark `/Annots /AP`, `/ExtGState /SMask`, and `/Pattern` referenced Forms as `unsupported = true`.

2. **Mid-path `cm` operator ordering (`core/Fixups.cpp`):**
   - A `cm` operator issued after path construction operators (`m`/`l`/`c`/`re`) and before painting could cause buffered path ops to be emitted after `cm` or state changes.
   - **Fix:** `cm()` flushes buffered path ops and sets `pathDirty = true` when `pathCount > 0`; `paint()` skips transforming dirty paths.

3. **Fill-only `/op` overprint simulation in TIFF export (`core/export/ExportRasterizer.cpp`):**
   - MuPDF's `fz_page_uses_overprint()` only detects `/OP` (stroke), missing fill-only `/op`. `PdfSeparationEngine.cpp` already worked around this in QR-3, whereas `ExportRasterizer.cpp` still gated `fz_new_separations()` on `st->usesOverprint`.
   - **Fix:** `h_loadPage` accepts `int enableOverprintSim` (`1` for `TiffColorMode::CompositeCmyk` and `TiffColorMode::Plates`, `0` for RGB/Gray) and `measurePage` always enables `fz_new_separations` when `!seps` on CMYK/Plates paths.

4. **Spot identity bounds & `fz_try` unwinding (`core/Fixups.cpp`):**
   - Moved `std::string` objects out of `fz_throw` paths inside `checkSpotMappingConflicts` to prevent MSVC fastfail (`0xc0000409`) during C++ stack unwinding across `fz_try`.
   - Added explicit rejection for malformed `/Separation` arrays (`pdf_array_len != 4` or missing alternate/tint-transform), `/DeviceN` arrays containing watched spot names, and tint-transform streams exceeding 1 MiB.

5. **Preview vs Apply `skippedForms` reporting (`core/Fixups.cpp`):**
   - `previewFixups()` previously only reported `skippedText`, omitting `skippedForms` that `applyFixups()` reported.
   - **Fix:** `previewSkippedOperators()` returns both `skippedText` and `skippedForms`, and `previewFixups()` adds `skippedForms` to `count->skipped` and `count->reasons`.

6. **M5 test assertion gap discovered during Mutation 4 (`core/tests/quality_qr3_core_test.cpp`):**
   - `0 G` (DeviceGray) over Cyan knocks out even when `/OP true` is mistakenly left active, so pixel plate comparison alone did not catch Mutation 4 (`strokeG`/`strokeCs`/`strokeColor` failing to clear `dieStroke`).
   - **Fix:** Strengthened H2 and M5 assertions in `quality_qr3_core_test.cpp` to assert `oAct.objects.size() == oExp.objects.size()` and `oAct.objects[i].overprint == oExp.objects[i].overprint`.

---

## 4. Mutation Testing Results (Section E)

All 6 isolated mutations were compiled, verified to fail their target tests, and then cleanly restored:

| # | Mutation | Target | Result | Evidence Log |
|---|---|---|---|---|
| 1 | Unintended stroke overprint (`gsBothOn` instead of `gsFillOn`) | `quality_qr3_core_test` | **FAILED** (`FAIL 507: applyFixups(...)`, Cyan plate diff 15058 px) | `mutation_1_stroke_overprint.log` |
| 2 | Graphics-state leakage (`afterText` disabled in text show ops) | `quality_qr3_core_test` | **FAILED** (`FAIL 530: !last.overprint && last.opmKnown && last.opm == 0`) | `mutation_2_state_leakage.log` |
| 3 | Default-state substitution for inherited Forms (`resetProcessor`) | `quality_qr3_core_test` | **FAILED** (`FAIL 307: findFix(rep, "black-text-overprint")->changed == 1`) | `mutation_3_form_default_state.log` |
| 4 | Missing technical-ink colour transition (`strokeG`/`strokeCs`/`strokeColor`) | `quality_qr3_core_test` | **FAILED** (`FAIL 394: oAct.objects[i].overprint == oExp.objects[i].overprint`) | `mutation_4_tech_ink_transition.log` |
| 5 | Preview vs Apply `skippedForms` disagreement (`previewFixups`) | `quality_qr3_core_test` | **FAILED** (`FAIL 456: findFix(prevRep, "black-text-overprint")->skipped >= 1`) | `mutation_5_preview_apply_mismatch.log` |
| 6 | Verification bypass before publication (`applyFixups` scaled Form check) | `core_test` | **FAILED** (`FAIL core_test.cpp:1710 & 1711`) | `mutation_6_verification_bypass.log` |

---

## 5. Supported and Unsupported Transformation Boundaries

- **Supported:**
  - `100% K` DeviceCMYK fill text (`k` and `/DeviceCMYK cs sc`) with render modes `0`, `2`, `4`, `6` (for `2`/`6`, requires `strokeOverprint == false` or `OPM == 1`).
  - Technical-ink die-line strokes/fills using qualified `/Separation` colour spaces matching configured die-line names, with exact state-transition tracking (`k`/`K`, `g`/`G`, `rg`/`RG`, `cs`/`CS`, `sc`/`SC`, `scn`/`SCN`, pattern/shading, `q`/`Q`).
  - Uniform-inherited-state Form XObjects referenced only from page content streams within depth `< 32`.
  - Clipping paths (`W`/`W*`) without mid-path `cm`.
- **Conservatively Refused / Skipped:**
  - Shared Forms invoked under conflicting inherited states (within a page or across pages), or referenced by `/Annots /AP`, `/ExtGState /SMask`, or `/Pattern` resources, or encountering incomplete traversal (depth `>= 32`, cycles, exceptions).
  - Combined fill/stroke text (`Tr 2` or `6`) when `strokeOverprint && opm == 0`.
  - Paths with `cm` issued mid-path (`pathDirty`).
  - Spot mapping when same-named `/Separation` definitions conflict, `/Separation` is malformed, `/DeviceN` contains a watched spot name, or a tint-transform stream exceeds 1 MiB.

---

## 6. Build and Qualification Summary

- **Local Release build (`local_build.log`):** PASS (63/63 incremental targets).
- **Local serial CTest (`local_ctest.log`):** **48/48 PASSED** (279.58 s).
- **Local goldens (`local_goldens.log`):** 23/23 PASSED; golden SHA-256 unchanged (`8FB4953F...`).
- **Local scanner equivalence (`local_scanner.log`):** 10,634 checks, 0 failures.
- **Local JPX concurrency (`local_jpx.log`):** 41 child runs, 0 crashes/abnormal terminations.
- **Fresh detached Release build (`fresh_build.log`):** PASS (275/275 targets).
- **Fresh serial CTest (`fresh_ctest.log`):** **47/48 PASSED**; `#40 phase7_7_integration_test` failed 5/55 UI wait checks under load (standalone diagnostic `fresh_phase7_7_diag.log` PASSED in 2.54 s; retained as open QR-7 reliability item).
- **Fresh goldens (`fresh_goldens.log`):** 23/23 PASSED; golden SHA-256 unchanged (`8FB4953F...`).
- **Fresh scanner equivalence (`fresh_scanner.log`):** 10,634 checks, 0 failures.

---

## 7. Remaining Risks and Recommendation

- **Remaining Risks:**
  - `phase7_7_integration_test` UI wait timeout under heavy load (tracked for QR-7).
  - External production RIP qualification has not been executed (internal MuPDF separation-plane verification only).
  - H4 (`Bleed.cpp` stream concatenation), H6 (Print intent / QR-4), H12 & M1–M4 (TIFF export / QR-5), H7/H11/M10/M11/M18/M19 (Preflight / QR-6), and H10/M12–M17/M20 (Responsiveness / QR-7) remain open for their scheduled phases.
- **Recommendation:** **GO** for QR-3 owner acceptance. Do not begin QR-4 without separate owner authorization.
