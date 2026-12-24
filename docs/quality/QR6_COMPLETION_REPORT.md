# QR-6: Core Correctness and Resource Limits Completion Report

**Branch:** `quality/core-print-remediation`  
**Starting HEAD:** `dca0623` (OE-5B-R2 owner-accepted baseline)  
**Baseline Verification Commit:** `ca83656` (Stage A + Stage B plan)  
**Initial QR-6 Implementation:** `118dfb9` (builds on `de94117`)  
**QR-6 Audit Fixup Implementation:** `af41f2f` (`af41f2f9c6897a179cf1d3191f06071a01bd6cc6`; builds on `3eca8bb`)  
**Approved Golden SHA-256:** `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` (unchanged)  
**Local Executable:** `E:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe` (`SHA256: D6D122C1CD29D8612B0E4A6BD2112BC00E5882AB5D05DBF9925BF1F3784DB866`)  
**Fresh Detached Executable:** `E:\ketan\github\pdffix_quality_deps\qr6_fixup_detached_build\LibreXpress.exe` (`SHA256: 5A15D62C1B21854241E69CFB7797AC4B37868401D0303F9C65C457C16739349C`, cleaned after verification)  

---

## 1. Executive Summary & GO/NO-GO Recommendation

**Recommendation: GO** for QR-6 owner acceptance and proceeding to QR-7 (upon separate authorization).

All six authorized QR-6 findings (**H7, H11, M10, M11, M18, M19**) and all five audit-fixup items were fixed, mutation-tested (**12/12 PASS, all `rc=1` clean assertion failures**), and verified across both local and clean detached-checkout Release builds at `af41f2f` (**56/56 CTest**, **23/23** rendering goldens with unchanged manifest SHA-256, and **10,634/10,634** scanner equivalence checks).

---

## 2. Stage A Baseline at `dca0623`

- Verified `quality/core-print-remediation` at `dca0623bc65ffd76b9a46a282a69404905e88800`, `main` unchanged at `60862ce`, MSVC 14.44.35207 x64, Qt 6.8.3, MuPDF 1.28.7, libtiff 4.7.2, `compile_pool=4;link_pool=1`.
- Fresh detached-checkout Release build at `dca0623` passed `[294/294]`, **55/55** serial CTest (`251.65 s`), **23/23** `render_golden_test`, **10,634/10,634** `scanner_equivalence_test` checks, and unchanged `render_hashes.txt` SHA-256 (`spikes/evidence/quality/qr6/baseline/stage_a_baseline.log`).

---

## 3. Finding Dispositions & Audit Fixups

| ID | Disposition | Summary of Fix |
|---|---|---|
| **H7** | **Fixed & verified** | `PageGeometry.cpp` enforces `TraversalGuard` (`kMaxTraversalDepth=16`, `kMaxVisitedResources=2048`, `kMaxFonts=256`, `kMaxSpots=256`), calling `pdf_to_num` on indirect references **before** `pdf_resolve_indirect` so active-stack cycle detection (`fontCycleDetected`) and shared-DAG deduplication actually fire. Exceeding `kMaxSpots` sets `spotInspectionIncomplete`. `PdfSeparationEngine.cpp` enforces `kMaxExtractPixels=64,000,000` and `kMaxExtractBytes=256 MiB` in `extractPage` and `extractRegion`. `Preflight.cpp` emits `"incomplete-scan"` (`Severity::Warning`, warning-only; does not block TIFF export) for `page.truncated`, `fontInspectionIncomplete`, `transparencyInspectionIncomplete`, `spotInspectionIncomplete`, and `renderedTac.budgetExceeded`. |
| **H11** | **Fixed & verified** | `PageGeometry.h/.cpp` traverses Page `/Resources`, inherited `/Resources`, nested `/XObject /Form`, `/Pattern`, `/Type3` `/Resources`, and `/Annots /AP` streams (`collectAnnotApFonts`). Type 0 (CID) fonts traverse `/DescendantFonts[0]` → `/FontDescriptor` → `/FontFile`/`/FontFile2`/`/FontFile3` (validating via `pdf_is_stream` before `pdf_resolve_indirect`). Valid Type 3 fonts (with valid `CharProcs`) map to `FontStatus::NotApplicable` (not flagged by `font-not-embedded`); missing/invalid `CharProcs` map to `FontStatus::Malformed`. |
| **M10** | **Fixed & verified** | `ObjectModel.h` & `ObjectScanner.cpp` compute exact 2×2 singular values ($\sigma_{\min}, \sigma_{\max}$) in `computeStrokeWidthBounds`. Zero-width `0 w` PDF strokes set `strokeWidthKnown=true`, `isHairlineOperator=true`, `strokeWidthPt=0.f`; `Preflight.cpp` always flags `o.isHairlineOperator` when the `hairline` rule is enabled, even if `minLineWidthPt == 0.f`. MuPDF 1.28.7 scales page CTM by `/UserUnit` once (`0.2 w` with `/UserUnit 2` yields `0.4 pt`, verified in `quality_qr6_core_test`); no redundant multiplication is applied in preflight. |
| **M11** | **Fixed & verified** | `Preflight.h/.cpp` adds `TacMeasurement` and `measureRenderedProcessTac()`, summing only C, M, Y, K process separation planes (`kMaxTacPixels=64,000,000`; spot inks excluded). `preflightDocument` renders the page separation raster at **`600 px` width** (clamped to `kMaxRasterWidth=12,000 px`, bounded by `kMaxExtractPixels=64,000,000` and `kMaxExtractBytes=256 MiB`) whenever `reverse-text-small` **or `tac`** is enabled. `DeviceN` mixing `/Cyan` + `/Magenta` + `/PANTONE 185 C` is verified to count `~200%` rendered process TAC while excluding the spot plate. `core_test::testLazyReverseRaster` isolates the lazy reverse-text raster contract by disabling `tac`. |
| **M18** | **Fixed & verified** | `PreflightProfile.cpp` enforces `kMaxProfileJsonBytes = 1 MiB` (`1,048,576` bytes), `kMaxJsonDepth = 64`, `NaN`/`Inf` rejection, and transactional schema/range/enum validation. `ExportValidation.cpp` adds explicit `std::isfinite` checks on `L.minDpi`, `L.maxDpi`, `s.dpi`, and `L.bandPeakFactor`. |
| **M19** | **Fixed & verified** | `PageGeometry.h/.cpp` records `hasCrop`, `rotate`, `userUnit`, `mediaValid`, and raw `boxesOutsideMedia` without double-applying `UserUnit` or `Rotate`. `PageBoxes.cpp` validates finiteness and non-degeneracy of `mediaBox` and `crop` before rewriting. |

---

## 4. Quantitative Resource Limits & Policy

See [QR6_RESOURCE_LIMIT_POLICY.md](QR6_RESOURCE_LIMIT_POLICY.md) and [QR6_CORRECTNESS_TEST_MATRIX.md](QR6_CORRECTNESS_TEST_MATRIX.md):

- Traversal depth cap: `kMaxTraversalDepth = 16` (`enterObject` called for both Form XObject and its `/Resources` dict).
- Visited-resource budget: `kMaxVisitedResources = 2048`.
- Per-page caps: `kMaxFonts = 256`, `kMaxSpots = 256` (both set incomplete flags -> `"incomplete-scan"` Warning).
- Object scanner budget: `kMaxObjects = 250,000`; path flattener budget: `20,000` points/path.
- Raster extraction & TAC budgets: `kMaxRasterWidth = 12,000 px`, `kMaxExtractPixels = kMaxTacPixels = 64,000,000 px`, `kMaxExtractBytes = 256 MiB`.
- Preflight rendered TAC sampling width: `600 px` (downsampling trade-off on oversized pages documented in `QR6_RESOURCE_LIMIT_POLICY.md`).
- JSON profile caps: `kMaxProfileJsonBytes = 1 MiB`, `kMaxJsonDepth = 64`.
- `"incomplete-scan"` policy: `Severity::Warning` in preflight only; does **not** block TIFF export.

---

## 5. Mutation Verification (Stage K — Re-run after Fixup)

All 12 targeted mutations (`M1`–`M12`) were executed against `quality_qr6_core_test.exe` (`spikes/evidence/quality/qr6/mutation_verification.log`) with `baseline_control` passing (`rc=0`):

- **12/12 PASS (`rc=1`, clean semantic assertion failures):**
  - `M1_bypass_depth_limit` (`kMaxTraversalDepth=64`) → line 147 `geom.fontInspectionIncomplete`
  - `M2_bypass_cycle_detection` → line 113 `geom.fontInspectionIncomplete`
  - `M3_remove_checked_raster_budget` → line 202 `err.find("memory safety budget") != std::string::npos`
  - `M4_treat_incomplete_as_complete` → line 113 `geom.fontInspectionIncomplete`
  - `M5_skip_nested_form_fonts` → line 113 `geom.fontInspectionIncomplete`
  - `M6_falsely_infer_font_embedding` → line 324 `fFdOnly->status == NotEmbedded`
  - `M7_scalar_stroke_width_approx` → line 384 `strokeWidthPt - 0.01f`
  - `M8_vector_only_tac` → line 460 `hasFinding(findingsWithRaster, "tac")`
  - `M9_remove_finite_check` → line 549 `!issues.empty()`
  - `M10_accept_invalid_version` → line 523 `!loadPreflightProfile(...)`
  - `M11_double_userunit` → line 575 `geom.cropWidthPt - 400.f`
  - `M12_double_rotation` → line 586 `eff.widthPt - 400.0`

---

## 6. Stage L Performance & Peak Working Set

Recorded at initial QR-6 build (`spikes/evidence/quality/qr6/stage_l_perf.log`):

- `quality_qr6_core_test.exe`: `0.161 s` wall, `8.86 MiB` peak working set.
- `scanner_equivalence_test.exe` (63 baseline PDFs + 2 extended PDFs, 261 pages, 16,440 objects, 10,634 checks): `1.512 s` wall, `13.51 MiB` peak working set.
- `quality_qr5_core_test.exe` (includes 1200 DPI FullPage render + cancel): `2.897 s` wall, `1030.92 MiB` peak working set.

---

## 7. Stage M Qualification Results (`af41f2f`)

| Check | Local (`release` at `af41f2f`) | Fresh Detached (`af41f2f`) | Evidence |
|---|---|---|---|
| **Release Build (Compile 4 / Link 1)** | **PASS** (`[106/106]` + `core_test`) | **PASS** (`[296/296]`) | `local_ctest.log`, `detached_ctest.log` |
| **Serial CTest (`-j 1`)** | **56/56 PASS** (`194.12 s`) | **56/56 PASS** (`229.97 s`) | `local_ctest.log`, `detached_ctest.log` |
| **Rendering Goldens (`23/23`)** | **23/23 PASS** | **23/23 PASS** | `local_goldens_scanner.log`, `detached_goldens_scanner.log` |
| **Golden Manifest SHA-256** | `8FB4953F...A5F15D9C` | `8FB4953F...A5F15D9C` | unchanged |
| **Scanner Equivalence** | **10,634/10,634 PASS** | **10,634/10,634 PASS** | `local_goldens_scanner.log`, `detached_goldens_scanner.log` |
| **QR-6 Mutations (`M1`–`M12`)** | **12/12 PASS (`rc=1`)** | — | `mutation_verification.log` |

*Prior local-only stability gates recorded at `118dfb9` (`spikes/evidence/quality/qr6/local_gates.log`): `phase7_4_jpx_repro.py` 41/41 (0 crashes), `phase7_7_integration_test` 10/10, `oe1a_properties_panel_test` 5/5, `oe3_replacement_ui_test` 5/5, `oe5a_integrated_ui_test` 5/5.*

Stable `main` remains untouched at `60862ce`. No push, merge, tag, or package was performed.

---

## 8. Remaining Limitations & Out-of-Scope Items

- GUI-thread engine mutex responsiveness and app-layer lifecycle items (`H10`, `M12–M17`, `M20`) remain out of scope for **QR-7** / **QR-8**.
- Rendered TAC measurement in `preflightDocument` samples at **`600 px` width** (clamped/bounded by `12,000 px`, `64 MP`, `256 MiB`) and may miss sub-pixel features on oversized pages.
- `"incomplete-scan"` is a preflight Warning only and does not block export.
- External RIP/CTP hardware validation remains pending.
