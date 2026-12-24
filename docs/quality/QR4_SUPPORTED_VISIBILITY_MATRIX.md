# QR-4 — Supported Visibility Matrix

| Feature / Path | View (`RenderUsage::View`) | Print (`RenderUsage::Print`) | Verification |
|---|---|---|---|
| Viewer canvas & separations (`PdfSeparationEngine::extractPage`) | Supported (default) | Supported (via status-bar `View \| Print` control) | `quality_qr4_core_test`, `quality_qr4_ui_test` |
| Hover detail & ink sampling (`extractRegion`, `sampleInk`) | Supported | Supported (cache-keyed by `RenderUsage`) | `quality_qr4_core_test` |
| Before / After & Live Preview | Same `viewerUsage_` on both sides | Same `viewerUsage_` on both sides | `MainWindow` `PropertyContext` |
| Object / Image canvas scan (`ObjectScanner`, `ImageIdentityAdapter`) | Supported | Supported (`ScanOptions::usage`) | `quality_qr4_core_test`, `scanner_equivalence_test` |
| Print-oriented Preflight (`preflightDocument`) | Available via explicit arg | **Default (`RenderUsage::Print`)** | `quality_qr4_core_test` |
| Composite & Separation TIFF Export (`ExportRasterizer`) | Not exposed for print export | **Always `RenderUsage::Print`** (immutable snapshot) | `quality_qr4_core_test`, `tiff_*_export_test` |
| Structural Image Inventory (`ImageInventory`) | Structural + View | Structural scope preserved | `image_inventory_test`, `phase7_7_integration_test` |
| Unsupported OCG (`/D /OFF + /PrintState /ON`, `/OCMD /VE`) | Detected on Print inspect | Reported via `detectUnsupportedVisibility()` | `quality_qr4_core_test` |
