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
- **Preflight rendered TAC sampling (`measurePageProcessTac`, `core/Preflight.cpp`):** `preflightDocument` samples ink coverage at `150 ppi` or finer (at least `600 px` page width on small pages) in tiles of at most `1,900 px` per side (about 110 MiB per tile at MuPDF's limit of 32 inks, inside the 256 MiB budget) on one page-wide pixel grid. An overlap 1 pt wide therefore always covers a whole pixel. This replaced the fixed `600 px` width; see `TAC_SAMPLING_DIFFERENCE_REPORT.md`.
  - **Very large pages:** above `400,000,000` sampled pixels per page the resolution is reduced, and an `"incomplete-scan"` finding states the width below which heavy ink can be missed. Cancelling is honoured between tiles.
  - The `reverse-text-small` rule keeps its own `600 px` whole-page raster, rendered only when the page has small light text.
- **Region coordinate validation (`extractRegion`):** Rejects non-finite or non-positive coordinates/scale before `std::clamp`.

## 3. Object Scanner Budgets (`core/ObjectScanner.cpp`)
- **Maximum objects per page (`kMaxObjects`):** `250,000` (sets `PageObjects::truncated = true` if exceeded).
- **Path flattener budget:** `20,000` points per path (falls back to bounds if exceeded).

## 4. Configuration & JSON Budgets (`core/PreflightProfile.cpp`, `core/export/ExportValidation.cpp`)
- **Maximum profile JSON size (`kMaxProfileJsonBytes`):** `1 MiB` (`1024 * 1024` bytes).
- **Maximum JSON nesting depth (`kMaxJsonDepth`):** `64` levels.
- **Numeric finiteness & bounds:** Rejects `NaN`, `Infinity`, `-Infinity`, and out-of-range values before committing any profile state (transactional loading).
