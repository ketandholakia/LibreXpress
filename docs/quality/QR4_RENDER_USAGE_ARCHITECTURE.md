# QR-4 — Render Usage Architecture (Stage E)

## 1. Core Qt-Free Representation

Defined in `core/PdfSeparationEngine.h` (reused by `core/export/` and `app/`):

```cpp
enum class RenderUsage {
    View = 0,
    Print = 1
};

inline const char* renderUsageName(RenderUsage usage) {
    return usage == RenderUsage::Print ? "Print" : "View";
}
```

## 2. Operation-to-Usage Mapping

| Operation | Usage | Notes |
|---|---|---|
| Viewer canvas (`MainWindow`) | Selected `viewerUsage_` (`View` default, or `Print`) | User-selectable via toolbar segmented control (`View` / `Print`) |
| Viewer separation plates, coverage, TAC, hover sampling | Selected `viewerUsage_` | Matches what the viewer displays; cache keys include `RenderUsage` |
| Before / After & Live Preview | Same `viewerUsage_` on both sides | Switching usage invalidates stale Before/After renders |
| Print-oriented Preflight (`preflightDocument`) | `RenderUsage::Print` (explicit parameter, default `Print`) | Rendered/visible rules (`tac`, `hairline`, `black-text-no-overprint`, `dieline-not-overprint`, `white-overprint`, `low-res-image`, `rgb-image`, `reverse-text-small`) evaluate Print-visible content; structural rules (`non-embedded-font`, `transparency`, `missing-bleed`, `spot-colors`) remain structural |
| Composite TIFF export | `RenderUsage::Print` | Captured in immutable export snapshot (`TiffExportRequest::usage`) |
| Separation TIFF export (8-bit & 1-bit) | `RenderUsage::Print` | Measurement (`measurePage`) and display list (`h_loadPage`) both use `RenderUsage::Print` |
| Structural Image Inventory (`ImageInventory`) | Structural (`RenderUsage::View` + structural resources) | Document-wide structural inventory; does not erase Print-hidden entries |
| Object / Image Inspection on Canvas | Explicit `viewerUsage_` | `ScanOptions::usage` matches viewer usage; `PropertyContext` & `PlacementLocator` include `RenderUsage` |

## 3. Cache Identity & Concurrency

- `PdfSeparationEngine`:
  - `baseRenderUsage_` stored alongside `basePageIndex_` and `baseRenderWidth_`.
  - `regionRenderUsage_` stored alongside `regionPageIndex_` and `regionRect_`.
  - Any mismatch in `RenderUsage` is a cache miss (a View raster is never returned for Print, or vice versa).
  - `sampleInk()` / `inkCoverage()` / `totalAreaCoverage()` require matching `RenderUsage` in `baseRaster_`.
- `MainWindow`:
  - `PropertyContext` and `PlacementLocator` include `RenderUsage`.
  - `RenderResult` includes `RenderUsage`; `onRenderFinished()` rejects stale results whose `RenderUsage` does not match the current `viewerUsage_` (re-rendering if needed).
- `ExportRasterizer`:
  - `ExportRasterizerOptions` / `H_DocState` captures `RenderUsage` (default `Print`) immutably when the export job starts; UI usage switches cannot alter an active export.
