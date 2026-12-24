# QR-6 Resource Limit Policy

This policy defines the quantitative bounds enforced across untrusted PDF traversal, raster extraction, TAC analysis, and configuration parsing in `pdffix_core`.

## 1. Resource Traversal (`core/PageGeometry.cpp`)
- **Maximum traversal depth (`kMaxTraversalDepth`):** `16` levels across nested Form XObjects, tiling `Pattern`s, `Type 3` `/Resources`, and annotation `/AP` streams.
- **Active-cycle vs. shared DAG distinction:** `TraversalGuard` maintains both an active DFS stack (`active[kMaxTraversalDepth + 2]`) and a per-page visited object set (`visited[kMaxVisitedResources]`, `kMaxVisitedResources = 2048`).
  - Re-visiting an already inspected shared resource (DAG node) is skipped cleanly without marking the scan incomplete.
  - Encountering an object on the active DFS stack (true cycle) sets both `fontCycleDetected = true` (for font traversal) and `fontInspectionIncomplete = true` (or `transparencyInspectionIncomplete = true`).
  - Exceeding `kMaxTraversalDepth` or `kMaxVisitedResources` halts that branch and sets `fontInspectionIncomplete = true` or `transparencyInspectionIncomplete = true`.
- **Per-page collection caps:**
  - `kMaxFonts = 256` (sets `fontInspectionIncomplete = true` if exceeded)
  - `kMaxSpots = 256` (sets `spotInspectionIncomplete = true` if exceeded)
- **Blend mode metadata (`nonNormalBlend`):** Flat `/BM` array capped at `64` entries; non-name elements or oversized arrays set `blendInspectionIncomplete = true` and fail closed as non-Normal.
- **Preflight propagation & export policy (`core/Preflight.cpp`):** Any incomplete flag (`page.truncated`, `fontInspectionIncomplete`, `transparencyInspectionIncomplete`, `spotInspectionIncomplete`, or `renderedTac.budgetExceeded`) emits `"incomplete-scan"` (`Severity::Warning`), ensuring incomplete analysis is never reported as a clean pass. By design, `"incomplete-scan"` is a **preflight Warning only** and does **not** block TIFF export (export enforces its own raster/memory and visibility checks).

## 2. Separation Raster & TAC Budgets (`core/PdfSeparationEngine.cpp`, `core/Preflight.cpp`)
- **Maximum raster width (`kMaxRasterWidth`):** `12,000` px.
- **Maximum pixel area (`kMaxExtractPixels`, `kMaxTacPixels`):** `64,000,000` px (`64 MP`), checked in `uint64_t` arithmetic before `fz_new_pixmap` or TAC plane iteration.
- **Maximum pixmap byte budget (`kMaxExtractBytes`):** `256 MiB` (`256ULL * 1024 * 1024`), checked via `pixels > kMaxExtractBytes / (4 + spots)` before `fz_new_pixmap`.
- **Preflight rendered TAC sampling width (`core/Preflight.cpp`):** `preflightDocument` renders the page separation raster at **`600 px` width** (proportional height, clamped to `kMaxRasterWidth` and bounded by `kMaxExtractPixels` / `kMaxExtractBytes`) whenever `reverse-text-small` or `tac` rules are enabled.
  - **Downsampling trade-off:** On oversized pages (e.g., wide-format banners), sampling at `600 px` width keeps preflight memory and runtime bounded but may miss sub-pixel features smaller than `pageWidthPt / 600`.
- **Region coordinate validation (`extractRegion`):** Rejects non-finite or non-positive coordinates/scale before `std::clamp`.

## 3. Object Scanner Budgets (`core/ObjectScanner.cpp`)
- **Maximum objects per page (`kMaxObjects`):** `250,000` (sets `PageObjects::truncated = true` if exceeded).
- **Path flattener budget:** `20,000` points per path (falls back to bounds if exceeded).

## 4. Configuration & JSON Budgets (`core/PreflightProfile.cpp`, `core/export/ExportValidation.cpp`)
- **Maximum profile JSON size (`kMaxProfileJsonBytes`):** `1 MiB` (`1024 * 1024` bytes).
- **Maximum JSON nesting depth (`kMaxJsonDepth`):** `64` levels.
- **Numeric finiteness & bounds:** Rejects `NaN`, `Infinity`, `-Infinity`, and out-of-range values before committing any profile state (transactional loading).
