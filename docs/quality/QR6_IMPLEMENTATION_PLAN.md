# QR-6 Implementation Plan — Core Correctness and Resource Limits

## 1. Starting Baseline (Stage A)
- **Repository:** `E:\ketan\github\pdffix_quality`
- **Branch:** `quality/core-print-remediation`
- **Starting HEAD:** `dca0623bc65ffd76b9a46a282a69404905e88800` (pushed to `github/quality/core-print-remediation`)
- **Stable `main`:** `60862ce` (unchanged)
- **Detached-checkout baseline at `dca0623`:** `[294/294]` clean Release build, `55/55` serial CTest (251.65 s), `23/23` `render_golden_test`, `10,634` `scanner_equivalence_test` checks (0 failures).
- **Approved golden manifest SHA-256:** `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`

---

## 2. Finding-to-Code Reconciliation

| ID | Classification | Primary Source Files & Symbols | Root Cause / Gap | Planned Remediation |
|---|---|---|---|---|
| **H7** | **Partially remediated → Confirmed** | `core/PageGeometry.cpp` (`scanTransparency`, `collectFonts`), `core/PdfSeparationEngine.cpp` (`extractPage`, `extractRegion`), `core/ObjectScanner.cpp` (`kMaxObjects`, `Flattener`), `core/Preflight.cpp` (`bleed-missing`, `dielineIds`, `registrationIds`) | `scanTransparency` has depth 8 but no visited-set (exponential DAG blowup); `collectFonts` silently drops beyond `depth>=3` / `kMaxForms=64` / `kMaxFonts=96`; `extractPage` caps width (`64..12000`) but allows unbounded height/pixel area up to `INT_MAX` (tall-page OOM); `extractRegion` does not reject `NaN`/`Inf` bounds/scale before `std::clamp`; `Preflight` uses `O(n^2)` `std::find` on `dielineIds`/`registrationIds`. | Add active-cycle + visited-node budgets (`kMaxResourceVisits`, `kMaxTraversalDepth`) and explicit `incomplete` flags; enforce checked pixel-area & byte budget (`kMaxExtractPixels = 64'000'000`, `kMaxExtractBytes = 256 MiB`) before `fz_new_pixmap` in `extractPage`/`extractRegion`; validate finite `x0Pt, y0Pt, x1Pt, y1Pt, scale` in `extractRegion`; replace `O(n^2)` `std::find` in `Preflight.cpp` with `unordered_set`. |
| **H11** | **Confirmed** | `core/PageGeometry.h`, `core/PageGeometry.cpp` (`collectFonts`, `addFont`), `core/Preflight.cpp` (`font-not-embedded`) | Only inspects page + Form `Resources/Font` up to depth 3 / 64 forms / 96 fonts silently; ignores `Pattern` resources, `Annots` `/AP` (`/N`, `/R`, `/D`), and `Type3` `/Resources`; treats `Type3` as unconditionally `embedded = true`; does not validate `FontFile`/`FontFile2`/`FontFile3` stream existence/non-empty length; no `FontStatus` distinction (`Embedded`, `NotEmbedded`, `NotApplicable`, `Unknown`, `Malformed`) or `fontInspectionIncomplete`. | Expand bounded cycle-safe traversal to `Page`, `Form`, `Pattern`, `Type3`, and `Annots /AP`; validate `FontFile`/`FontFile2`/`FontFile3` stream objects and `Type3 /CharProcs`; add `FontStatus` and `fontInspectionIncomplete` on `PageGeometry`; surface `incomplete-scan` in `Preflight` when font traversal hits a budget. |
| **M10** | **Confirmed** | `core/ObjectScanner.cpp` (`matrixScale`, `cbStrokePath`), `core/ObjectModel.h` (`PageObject`), `core/Preflight.cpp` (`hairline`) | `matrixScale` uses `fz_matrix_expansion(ctm)` (geometric mean $\sqrt{\|ad - bc\|}$), misreporting stroke thickness under non-uniform scale or shear; zero-width PDF hairlines (`0 w`) are not distinguished from scaled positive strokes. | Compute exact singular values $(\sigma_{\min}, \sigma_{\max})$ of the $2\times 2$ linear part of `ctm`. Store `strokeWidthPt = linewidth * sigma_min` (minimum effective thickness across all orientations), `strokeWidthMaxPt = linewidth * sigma_max`, and `isHairlineOperator` (`linewidth == 0`). Zero change to PDF artwork or rendering. |
| **M11** | **Confirmed** | `core/Preflight.cpp` (`colorTacPercent`, `tac` rule), `core/Preflight.h` | `colorTacPercent` sums nominal vector CMYK components only, ignoring overlapping objects, overprint (`op` + `OPM=1`), transparency, and CMYK/ICC images. | Keep nominal vector sum and rendered process TAC strictly separate. Compute bounded rendered process TAC (`C+M+Y+K` planes only, never converting spots) when a `PageSeparation` raster is available (capped by `kMaxTacPixels`), and report both rendered process TAC and vector-only fallback/limitation in `Preflight`. |
| **M18** | **Confirmed** | `core/PreflightProfile.cpp` (`JsonParser`, `assignNumber`, `loadPreflightProfile`), `core/export/ExportValidation.cpp` | `JsonParser` accepts `NaN`/`Inf` via `std::strtod`, has no input size limit, silently ignores invalid `severity`/`bleedMode`/non-finite numbers, and mutates `out` non-transactionally without range checks. | Cap JSON input size (`1 MiB`), reject `NaN`/`Inf`/non-finite literals in `JsonParser`, validate all numeric bounds (`std::isfinite` + field ranges) and enums/version transactionally into a candidate `PreflightProfile` before committing `*out`, and audit `ExportValidation.cpp` finite/range checks. |
| **M19** | **Confirmed** | `core/PageGeometry.h`, `core/PageGeometry.cpp` (`readGeometry`), `core/PageBoxes.cpp` (`writePageBoxes`), `core/Preflight.cpp` | `PageGeometry` does not record explicit `MediaBox`/`CropBox` presence, raw box validity, `Rotate`, or `UserUnit`, nor detect boxes extending outside `MediaBox`; `writePageBoxes` does not validate finite `MediaBox` before computing `inverse`. | Record `hasCrop`, `rotate`, `userUnit`, `mediaValid`, `boxesOutsideMedia` in `PageGeometry`; validate finite `MediaBox`/`CropBox` in `writePageBoxes`; keep `PageGeometry`, `PageBoxes`, and `ExportGeometry` free of double `Rotate`/`UserUnit` application. |

---

## 3. Quantitative Resource Budgets (Policy)
- **Resource traversal (`PageGeometry`):**
  - `kMaxFontFormDepth = 16`, `kMaxTransDepth = 16`
  - `kMaxVisitedResources = 2048` (distinct object numbers per page scan)
  - `kMaxFonts = 256` (with explicit `fontInspectionIncomplete = true` if exceeded)
  - `kMaxForms = 256`, `kMaxSpots = 256`
- **Raster extraction (`PdfSeparationEngine`):**
  - `kMaxRasterWidth = 12000` (existing)
  - `kMaxExtractPixels = 64'000'000` (64 MP, e.g. `12000 x 5333` or `8000 x 8000`)
  - `kMaxExtractBytes = 256ULL * 1024 * 1024` (256 MiB checked `width * height * (4 + spots)` before `fz_new_pixmap`)
- **JSON configuration (`PreflightProfile`):**
  - `kMaxProfileJsonBytes = 1024 * 1024` (1 MiB)
  - `kMaxJsonDepth = 64`

---

## 4. Milestone Order
1. **Milestone 1 (Stage A + B):** Baseline verification at `dca0623` + `QR6_IMPLEMENTATION_PLAN.md` + `QR6_RESOURCE_LIMIT_POLICY.md`.
2. **Milestone 2 (Stage C — H7):** Bounded traversal, cycle/DAG distinction, checked raster pixel/byte budgets, `Preflight` `O(n)` sets.
3. **Milestone 3 (Stage D — H11):** Complete qualified font inspection (`Page`, `Form`, `Pattern`, `Type3`, `Annots /AP`, `FontFile` stream checks, `FontStatus`).
4. **Milestone 4 (Stage E — M10):** Singular-value transformed stroke-width geometry (`sigma_min`/`sigma_max`, `0 w` hairline distinction).
5. **Milestone 5 (Stage F — M11):** Qualified rendered process TAC vs nominal component sum reporting.
6. **Milestone 6 (Stage G — M18):** Transactional JSON & finite/range numeric validation in `PreflightProfile` and `ExportValidation`.
7. **Milestone 7 (Stage H — M19):** Page-box metadata, containment, `Rotate`/`UserUnit` consistency.
8. **Milestone 8 (Stages I–N):** Dedicated `quality_qr6_core_test` suite, 12-mutation suite, performance measurements, full local + fresh detached-checkout qualification, and final documentation.

## 5. Risks and Stop Conditions
- **Golden stability:** Any change to rendering output (`render_golden_test`) is a hard stop. Inspection/preflight fixes must not alter PDF rendering or artwork.
- **Scanner equivalence:** `scanner_equivalence_test` (10,634 checks) must remain 0 failures.
- **Performance:** Normal single-page preflight/scan must not regress materially; TAC raster reuse must stay bounded.
