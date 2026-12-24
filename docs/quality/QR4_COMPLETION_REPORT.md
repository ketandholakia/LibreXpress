# QR-4 — Print Rendering Intent and Output Visibility Correctness Report

## 1. Handover, Branch, and Commits

- **Branch:** `quality/core-print-remediation`
- **Starting HEAD (QR-3B):** `6050249`
- **Qualified QR-4 implementation commit:** `5214e5aca00df8d3138b171c9f4a347e6ccf8fce` (`5214e5a`)
- **Local Release build:** `D:\ketan\github\pdffix_quality_deps\release`
- **Local `LibreXpress.exe` SHA-256:** `EF1FD23B4E45C355ADAC8859F42B913C5CB764424D3E0184C1F592B5B4D9F3A6`
- **Fresh detached checkout:** `D:\ketan\github\pdffix_quality_deps\qr4_fresh_source` (`5214e5a`) -> `D:\ketan\github\pdffix_quality_deps\qr4_fresh_build`
- **Fresh `LibreXpress.exe` SHA-256:** `BFB3E1C10EE879BA8FBE33F2882C658D6665E08AD94B50CD8AB702425459D2D3`
- **Approved golden-reference SHA-256 (unchanged):** `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`

---

## 2. H6 Reproduction & MuPDF 1.28.7 Findings

- **H6 Baseline Reproduction (`spikes/evidence/quality/qr4/h6_baseline_repro.log`):**
  - Screen-only annotation (`/F 0`, Cyan) appeared in baseline print-oriented separation (`screenOnlyCyan=255`, expected `Print=0`).
  - Print-only annotation (`/F 36` = `Print | NoView`, Magenta) was omitted (`printOnlyMagenta=0`, expected `Print=255`).
  - View-only OCG (`/Usage /Print /PrintState /OFF`, Yellow) appeared (`viewOnlyYellow=255`, expected `Print=0`).
  - Print-only OCG (`/Usage /View /ViewState /OFF`, Spot `/PrintSpot`) was omitted (`printOnlySpot=0`, expected `Print=255`).
- **MuPDF 1.28.7 Capabilities (`QR4_MUPDF_USAGE_FEASIBILITY.md`):**
  - `pdf_run_page_with_usage(ctx, pdfPage, dev, ctm, usage, cookie)` and `pdf_new_run_processor(..., usage, ...)` natively evaluate `"View"` vs `"Print"` for page contents, annotations, widgets, and OCGs.
  - **Pinned MuPDF 1.28.7 limitations:** (a) an OCG listed in `/D /OFF` (or `/BaseState /OFF`) with `/Usage /Print /PrintState /ON` (or `/AS`) remains hidden in `pdf_is_ocg_hidden_imp`; (b) `/OCMD /VE` visibility expressions are unimplemented (`return 0` -> always visible). `PdfSeparationEngine::detectUnsupportedVisibility()` detects both and surfaces concise diagnostics in `Print` mode without modifying shared MuPDF.

---

## 3. Architecture & Implemented Changes

- **`core/PdfSeparationEngine.{h,cpp}`:** Added `enum class RenderUsage { View, Print }`, `renderUsageName()`, `PageSeparation::usage`, `CachedRaster::usage`, usage-aware `extractPage()` / `extractRegion()`, `sampleInk()` usage-identity enforcement, and `detectUnsupportedVisibility()`.
- **`core/ImageInspection.h`, `core/ImageIdentityAdapter.{h,cpp}`, `core/ObjectScanner.cpp`:** Added `ScanOptions::usage`, `PlacementLocator::usage` (included in `matchesContext()` and `operator==`), and `"View"` / `"Print"` propagation through `runPageWithIdentity()` and fallback `pdf_run_page_with_usage`.
- **`core/ObjectProperties.h`:** Added `PropertyContext::renderUsage` so View and Print object/property contexts cannot be conflated.
- **`core/Preflight.{h,cpp}`:** Updated `preflightDocument()` to default to `RenderUsage::Print` for rendered/visible rules while keeping structural rules (`pageGeometry` / fonts) intact.
- **`core/export/ExportTypes.h`, `core/export/ExportRasterizer.cpp`:** Added `ExportSettings::renderUsage = RenderUsage::Print` (immutable snapshot) and propagated it into both `h_measurePage()` and `h_loadPage()`. Updated `tiff_composite_export_test.cpp` (`annot_ap_stroke` fixture given `/F 4` Print flag so it tests a printable annotation appearance).
- **`app/MainWindow.{h,cpp}`, `app/ui/dialogs/ExportForPrintDialog.cpp`:**
  - Added compact `View | Print` `SegmentedControl` in the status bar (`usageSegment_`, default `View`, Light/Dark/System theme compatible, keyboard accessible) without overflowing the 1280 px main toolbar (`segmented_control_test` passes).
  - Switching usage invalidates stale detail rasters, highlights, and selection, and triggers re-render; stale background renders/details from a prior usage are rejected via `PropertyContext::renderUsage` and `DetailResult::usage`.
  - Before/After uses the same `viewerUsage_` on both sides.
  - `ExportForPrintDialog` notes that exports use PDF Print rendering usage.

---

## 4. Mutation & Stability Results

| Mutation | Target | Result | Evidence |
|---|---|---|---|
| 1. Print requests using View usage (`PdfSeparationEngine.cpp`) | `quality_qr4_core_test` | **FAILED** (`FAIL 163: platesExactMatch(sPrint, sExpP)`) | `mutation_1_print_uses_view.log` |
| 2. TIFF export using View usage (`ExportRasterizer.cpp`) | `quality_qr4_core_test` | **FAILED** (`FAIL 275: cmykBuf[offView + 0] == 0 ...`) | `mutation_2_export_uses_view.log` |
| 3. Preflight using View usage (`Preflight.cpp`) | `quality_qr4_core_test` | **FAILED** (`FAIL 237: !hasTac`) | `mutation_3_preflight_uses_view.log` |

- **QR-3B 10x stability (`local_phase7_7_10x.log`):** **10/10 PASSED** (2.90 s – 3.03 s per run).

---

## 5. Complete Qualification Summary

- **Local Release build (`local_build_final.log`):** PASS (21/21 incremental).
- **Local serial CTest (`local_ctest_final.log`):** **50/50 PASSED** (379.51 s, including `quality_qr4_core_test` and `quality_qr4_ui_test`).
- **Local goldens / scanner / JPX:** 23/23 goldens PASSED (`8FB4953F...` unchanged), 10,634/10,634 scanner checks, 41/41 JPX runs (0 crashes).
- **Fresh detached Release build (`fresh_build.log`):** PASS (281/281).
- **Fresh serial CTest (`fresh_ctest.log`):** **50/50 PASSED** (274.03 s).
- **Fresh goldens / scanner:** 23/23 goldens PASSED (`8FB4953F...` unchanged), 10,634/10,634 scanner checks.

---

## 6. Owner Acceptance Checklist & Recommendation

- **Executable:** `D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe` (SHA-256 `EF1FD23B4E45C355ADAC8859F42B913C5CB764424D3E0184C1F592B5B4D9F3A6`).
- **Scope distinction:** Automated qualification (50/50 local & fresh CTest, 23/23 goldens, 10,634/10,634 scanner, 41/41 JPX) is complete; desktop visual acceptance and external production RIP qualification remain separate owner/external steps.
- **Remaining unsupported cases:** `/D /OFF` OCGs relying on `/PrintState /ON` or `/AS`, and `/OCMD /VE` visibility expressions (explicitly diagnosed via `detectUnsupportedVisibility()`); QR-5 (TIFF), QR-6 (Preflight budgets), and QR-7 (responsiveness) remain open for their scheduled phases.
- **Recommendation:** **GO** for QR-4 owner acceptance. Stop here prior to QR-5 authorization.
