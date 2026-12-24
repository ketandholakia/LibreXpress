# QR-4 — Render Usage Audit (Stage B)

Baseline commit: `6050249` (`quality/core-print-remediation`).

## Summary

Every page-execution, separation-extraction, object-scanning, preflight, and TIFF-export rendering path in the baseline codebase invokes `fz_run_page(...)`, `pdf_run_page(...)`, or `pdf_new_run_processor(..., "View", ...)`, which all hardcode PDF `"View"` usage in MuPDF 1.28.7. As a result, screen-only annotations appear in print exports and separations, `Print`-only (`Print | NoView`) annotations are omitted from print outputs, and Optional Content Groups configured with `/Usage /Print /PrintState /OFF` leak into print rendering, coverage, preflight, and TIFF files.

## Path Inventory

| Subsystem / File | Entry Point | Current MuPDF Call | Effective Usage | Contents / Annots / Widgets / OCG | Overprint Sim | Cache / Identity | Existing Tests | Inconsistency (H6) |
|---|---|---|---|---|---|---|---|---|
| `core/PdfSeparationEngine.cpp` | `extractPage()` (L451) | `fz_run_page` | `"View"` | All three + OCG | Yes (`seps` + QR-3 `/op`) | `basePageIndex_`, `baseRenderWidth_` (no usage) | `render_golden_test`, `core_test`, `quality_qr1_core_test` | Print-oriented separation/coverage/TAC & Print Preview use View; cache lacks usage |
| `core/PdfSeparationEngine.cpp` | `extractRegion()` (L712) | `fz_run_page` | `"View"` | All three + OCG | Yes | `regionPageIndex_`, `regionRect_` (no usage) | `quality_qr1_core_test` | Hover detail raster uses View even when Print is inspected; cache lacks usage |
| `core/ObjectScanner.cpp` | `scanObjects()` (L1041) | `fz_run_page` fallback or `imgid::runPageWithIdentity` | `"View"` | All three + OCG | N/A (custom dev) | `PageObjects` | `scanner_equivalence_test`, `image_inspection_test` | Cannot scan Print-visible objects |
| `core/ImageIdentityAdapter.cpp` | `runAnnot` (L594), `runContents`, `runWidgets` | `pdf_new_run_processor(..., "View", ...)` | `"View"` | All three + OCG | N/A | `AdapterState` | `image_identity_test`, `scanner_equivalence_test` | Hardcoded `"View"` usage string |
| `core/export/ExportRasterizer.cpp` | `measurePage()` (L555) | `fz_run_page` | `"View"` | All three + OCG | Yes (`seps`) | Per-call | `tiff_composite_export_test`, `tiff_separation_export_test` | Page/spot ink measurement for Print TIFF export uses View |
| `core/export/ExportRasterizer.cpp` | `h_loadPage()` (L820) -> `fz_run_display_list` | `fz_run_page` | `"View"` | All three + OCG | Yes (`seps` + QR-3A `/op`) | `H_DocState` display list | `tiff_*_export_test`, `export_app_integration_test` | Composite & Separation TIFF export (full-page & banded) render View instead of Print |
| `core/Preflight.cpp` | `preflightDocument()` (L783, 834, 864) | `engine.scanObjects` + `engine.extractPage` | `"View"` | All three + OCG | Yes (in `extractPage`) | `PreflightResult` | `image_preflight_test`, `core_test` | Print-oriented preflight rules (TAC, hairline, overprint, low-res) evaluate View instead of Print |
| `core/ImageInventory.cpp` | `scanDocument()` (L144) | `engine.scanObjects` | `"View"` (structural) | Structural + View | N/A | `InventoryGeneration` | `image_inventory_test` | Structural inventory is intentionally document-wide; scope must be documented honestly |
| `core/ColorReplace.cpp` | `verifyOutput()` (L578) | `pdf_run_page` | `"View"` | All three + OCG | N/A (bbox dev) | None | `oe3_replacement_test` | Post-rewrite bbox verification only |
| `core/Fixups.cpp` / `TextOutline.cpp` / `SpotTintReplacement.cpp` | `pdf_process_contents` | `pdf_process_contents` | None (`usage=NULL`) | Page/Form contents only | N/A (stream rewrite) | Staged PDF | `quality_qr2_core_test`, `quality_qr3_core_test` | Stream rewriters; `Fixups`/`TextOutline` verify reopened pages via `PdfSeparationEngine` / `scanObjects` |
| `app/MainWindow.cpp` | `renderCurrentPage()`, `scheduleDetail()`, `startPreflight()`, `Before/After` | Calls `extractPage`, `extractRegion`, `scanObjects`, `preflightDocument` | `"View"` | All three + OCG | Yes | `PropertyContext`, `PlacementLocator`, `RenderResult` | `ui_smoke_test`, `phase7_7_integration_test` | No View/Print usage selector; Print Preview & Print preflight unavailable; caches lack usage |
