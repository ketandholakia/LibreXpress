# QR-6: Core Correctness and Resource Limits Completion Report

**Branch:** `quality/core-print-remediation`  
**Starting HEAD:** `dca0623` (OE-5B-R2 owner-accepted baseline)  
**Baseline Verification Commit:** `ca83656` (Stage A + Stage B plan)  
**QR-6 Implementation Commit:** `118dfb9` (`118dfb9245dc6339b7a9c8de0a994a1e1f7e31cc`; builds on `de94117`)  
**Approved Golden SHA-256:** `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` (unchanged)  
**Local Executable:** `E:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe` (`SHA256: 179070CDAC6AF2792698C0ADB7A3364C6EA2F5ABB2104FF56C2D2A3944D975E5`)  
**Fresh Detached Executable:** `E:\ketan\github\pdffix_quality_deps\qr6_detached_build\LibreXpress.exe` (`SHA256: 8565C3FABDF5274296FAF944E6A3C86ACB0D9F655D0896322056DEEEC1145531`, cleaned after verification)  

---

## 1. Executive Summary & GO/NO-GO Recommendation

**Recommendation: GO** for QR-6 owner acceptance and proceeding to QR-7 (upon separate authorization).

All six authorized QR-6 findings (**H7, H11, M10, M11, M18, M19**) were audited, fixed, mutation-tested (12/12 detected, 10 clean assertion exits + 2 defense-in-depth backstops), and verified across both local and clean detached-checkout Release builds (**56/56 CTest**, **23/23** rendering goldens with unchanged manifest SHA-256, **10,634/10,634** scanner equivalence checks, **41/41** JPX child runs, and all repeated UI stability gates).

---

## 2. Stage A Baseline at `dca0623`

- Verified `quality/core-print-remediation` at `dca0623bc65ffd76b9a46a282a69404905e88800` (pushed to `github`), `main` unchanged at `60862ce`, MSVC 14.44.35207 x64, Qt 6.8.3, MuPDF 1.28.7, libtiff 4.7.2, `compile_pool=4;link_pool=1`.
- Fresh detached-checkout Release build at `dca0623` passed `[294/294]`, **55/55** serial CTest (`251.65 s`), **23/23** `render_golden_test`, **10,634/10,634** `scanner_equivalence_test` checks, and unchanged `render_hashes.txt` SHA-256 (`spikes/evidence/quality/qr6/baseline/stage_a_baseline.log`).
- Preserved historical OE-5B-R2 mutation-test notes accurately (four earlier OE-5B-R2 mutations reported failed assertions followed by access-violation exit codes).

---

## 3. Finding Dispositions

| ID | Disposition | Summary of Fix |
|---|---|---|
| **H7** | **Fixed & verified** | `PageGeometry.cpp` introduces `TraversalGuard` (`kMaxTraversalDepth=16`, `kMaxVisitedResources=2048`, `kMaxFonts=256`, `kMaxSpots=256`) separating active recursion cycles (`activePath` stack) from shared DAG resources (`visited`), sets `fontInspectionIncomplete`/`transparencyInspectionIncomplete`, and records `resourceVisits`. `PdfSeparationEngine.cpp` enforces `kMaxExtractPixels=64,000,000` and `kMaxExtractBytes=256 MiB` in `extractPage` and `extractRegion`. `Preflight.cpp` replaces O(n²) linear rule scans with `std::unordered_set<int>` (`dielineIdSet`, `registrationIdSet`) and emits `incomplete-scan` when traversal or TAC budgets trigger. |
| **H11** | **Fixed & verified** | `PageGeometry.h/.cpp` extends font traversal across Page `/Resources`, inherited `/Resources`, nested `/XObject /Form`, `/Pattern`, `/Type3` `/Resources`, and `/Annots /AP` streams (`collectAnnotApFonts`), validates `FontFile`/`FontFile2`/`FontFile3` via `pdf_is_stream` *before* `pdf_resolve_indirect`, and classifies each font into `FontStatus` (`Embedded`, `NotEmbedded`, `NotApplicable`, `Unknown`, `Malformed`, `InspectionIncomplete`). Type 3 fonts without external font programs report `NotApplicable` rather than false unembedded errors. |
| **M10** | **Fixed & verified** | `ObjectModel.h` & `ObjectScanner.cpp` add `strokeWidthMaxPt`, `strokeWidthKnown`, and `isHairlineOperator`; `computeStrokeWidthBounds` computes exact 2×2 singular values ($\sigma_{\min}, \sigma_{\max}$) of the stroke matrix instead of `fz_matrix_expansion` geometric mean. Zero-width `0 w` PDF strokes are flagged `isHairlineOperator=true` / `strokeWidthKnown=false` and evaluated separately from finite thin strokes in `Preflight.cpp`. |
| **M11** | **Fixed & verified** | `Preflight.h/.cpp` adds `TacMeasurement` and `measureRenderedProcessTac()`, rendering C+M+Y+K process plates via `PdfSeparationEngine` at bounded pixel/byte budget (`150 DPI` capped by `maxDim=2048 px` / `64M` pixels) and summing only C+M+Y+K process coverage (never spot plates). `Preflight.cpp` distinguishes rendered page process TAC from single-object nominal CMYK component sums and marks budget exhaustion via `incomplete-scan`. |
| **M18** | **Fixed & verified** | `PreflightProfile.cpp` enforces a `1 MiB` JSON size cap, rejects `NaN`/`Inf` literals in `JsonParser`, and transactionally validates `schemaVersion`, numeric finiteness/ranges, and enums before updating state (preserving tolerant `bleedMode` string fallback for existing `core_test`). `ExportValidation.cpp` adds explicit `std::isfinite` checks on `L.minDpi`, `L.maxDpi`, and `L.bandPeakFactor`. |
| **M19** | **Fixed & verified** | `PageGeometry.h/.cpp` records `hasCrop`, `rotate`, `userUnit`, `mediaValid`, and `boxesOutsideMedia` (comparing raw Crop/Bleed/Trim/Art boxes against raw MediaBox without double-applying `UserUnit` or `Rotate`). `PageBoxes.cpp` validates finiteness and non-degeneracy of `mediaBox` and `crop` before rewriting. |

---

## 4. Quantitative Resource Limits & Policy

See [QR6_RESOURCE_LIMIT_POLICY.md](QR6_RESOURCE_LIMIT_POLICY.md) and [QR6_CORRECTNESS_TEST_MATRIX.md](QR6_CORRECTNESS_TEST_MATRIX.md) for full budgets, invariants, and test mapping:

- Traversal depth cap: `16`; visited-resource budget: `2048`; font cap: `256`; spot cap: `256`.
- Raster extraction budget (`PdfSeparationEngine`): `64,000,000` pixels and `256 MiB` total plate bytes.
- Rendered TAC raster budget (`Preflight`): `150 DPI` capped at `2048 px` max dimension (`kMaxExtractPixels=64,000,000`).
- JSON profile size cap: `1 MiB` (`1,048,576` bytes).

---

## 5. Mutation Verification (Stage K)

All 12 targeted QR-6 mutations (`M1`–`M12`) were executed in `qa_temp` (`spikes/evidence/quality/qr6/mutation_verification.log`) with `baseline_control` passing (`rc=0`):

- **Clean semantic assertion failures (`rc=1`, 10/12):** `M1` (bypass depth limit), `M4` (incomplete traversal treated as complete), `M5` (skip nested Form/Annot font inspection), `M6` (falsely infer font embedding), `M7` (reintroduce scalar geometric-mean stroke width), `M8` (treat vector-only component sum as full-page TAC), `M9` (remove finite-value check), `M10` (accept partially validated JSON config), `M11` (apply UserUnit twice), `M12` (apply rotation/origin twice).
- **Defense-in-depth backstops (2/12):** `M2` (bypass cycle detection) caught by `depth >= 16` backstop (`rc=1`); `M3` (remove checked pixel/byte arithmetic) caught by MuPDF `fz_new_pixmap` allocator OOM guard (`rc=1`).

---

## 6. Stage L Performance & Peak Working Set

Measured on Windows 11 x64 (`spikes/evidence/quality/qr6/stage_l_perf.log`):

- `quality_qr6_core_test.exe`: `0.161 s` wall, `8.86 MiB` peak working set.
- `scanner_equivalence_test.exe` (63 baseline PDFs + 2 extended PDFs, 261 pages, 16,440 objects, 10,634 checks): `1.512 s` wall, `13.51 MiB` peak working set.
- `quality_qr5_core_test.exe` (includes 1200 DPI FullPage render + cancel): `2.897 s` wall, `1030.92 MiB` peak working set.

---

## 7. Stage M Qualification Results

| Check | Local (`release` at `118dfb9`) | Fresh Detached (`118dfb9`) | Evidence |
|---|---|---|---|
| **Release Build (Compile 4 / Link 1)** | **PASS** (`[46/46]` after final edit) | **PASS** (`[296/296]`) | `local_ctest.log`, `detached_ctest.log` |
| **Serial CTest (`-j 1`)** | **56/56 PASS** (`245.92 s`) | **56/56 PASS** (`266.74 s`) | `local_ctest.log`, `detached_ctest.log` |
| **Rendering Goldens (`23/23`)** | **23/23 PASS** (`1.47 s`) | **23/23 PASS** | `local_gates.log`, `detached_ctest.log` |
| **Golden Manifest SHA-256** | `8FB4953F...A5F15D9C` | `8FB4953F...A5F15D9C` | `local_gates.log`, `detached_ctest.log` |
| **Scanner Equivalence** | **10,634/10,634 PASS** | **10,634/10,634 PASS** | `local_gates.log`, `detached_ctest.log` |
| **JPX Concurrency (`5` rounds)** | **41/41 PASS** (`0` crashes) | — | `local_gates.log` |
| **10x `phase7_7_integration_test`** | **10/10 PASS** | — | `local_gates.log` |
| **5x `oe1a_properties_panel_test`** | **5/5 PASS** | — | `local_gates.log` |
| **5x `oe3_replacement_ui_test`** | **5/5 PASS** | — | `local_gates.log` |
| **5x `oe5a_integrated_ui_test`** | **5/5 PASS** | — | `local_gates.log` |
| **QR-6 Mutations (`M1`–`M12`)** | **12/12 DETECTED** | — | `mutation_verification.log` |

Stable `main` remains untouched at `60862ce`. No protected backups, historical worktrees, or shared dependencies were modified.

---

## 8. Remaining Limitations & Out-of-Scope Items

- GUI-thread engine mutex responsiveness and app-layer stale-result/failed-open/preview-close/ICC-order items (`H10`, `M12–M17`, `M20`) remain out of QR-6 scope for **QR-7** / **QR-8**.
- Rendered TAC measurement is sampled at bounded resolution (`150 DPI`, `<= 2048 px`) and does not guarantee sub-pixel continuous-curve maxima.
- External RIP/CTP hardware validation remains pending.

---

## 9. Owner Visual Acceptance Steps

1. Launch `E:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe`.
2. Open a multi-page or rich-black CMYK PDF and run Preflight to verify font inspection, thin-line / hairline reporting, and rendered TAC summary.
3. Verify page-box geometry, Overprint/Colour Replacement, and Print TIFF export remain unchanged on production PDFs.
