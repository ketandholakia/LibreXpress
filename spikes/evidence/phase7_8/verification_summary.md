# Phase 7.8 Verification Summary & Screenshot Index

- **Branch / Candidate**: `phase7-image-inspection` (`18ab82d`), `main` = `39ed588`
- **Fresh-checkout CTest**: 23/23 passed (100%, 150.17 s) in `pdffix_phase7_cleancheck`
- **JPX concurrency**: 10/10 child-process scenarios passed (`rc=0`, 0 crashes)
- **Golden hashes**: `testdata/golden/render_hashes.txt` (SHA-256 `D4EEAB9F8DF6B301823CC0890C012653C332677684DDC45CA52A44C32B443854`, 23 hashes, unchanged vs `main`)

## Screenshot Index (`testdata/ui_baseline/phase7_8/{light,dark}/`, `QT_QPA_PLATFORM=offscreen`, 100% DPI)

| File | Fixture | State | Width |
|---|---|---|---|
| `01_empty_application.png` | — | Empty application | 1280x800 |
| `02_current_page_inventory.png` | `phase7_images.pdf` | Current-page inventory | 1360x860 |
| `03_entire_document_placements.png` | `phase7_images.pdf` | All-pages Placements view | 1360x860 |
| `04_resource_view.png` | `phase7_images.pdf` | Resources view | dock |
| `05_low_res_filtered.png` | `phase7_images.pdf` | Below minimum resolution filter | dock |
| `06_selected_image_highlight.png` | `phase7_images.pdf` | Selected image + 4-corner highlight | 1360x860 |
| `07_rotated_image.png` | `phase7_images.pdf` | Rotated image highlight | 1360x860 |
| `08_sheared_image.png` | `phase7_5_shear.pdf` | Sheared image parallelogram highlight | 1360x860 |
| `09_dock_{260,300,340,400}px.png` | `phase7_images.pdf` | Narrow dock widths (260–400 px) | 260–400x640 |
