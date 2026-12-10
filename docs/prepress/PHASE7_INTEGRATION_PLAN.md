# Phase 7 Integration Readiness Plan (Stage P)

## 1. Branch State (Read-Only Assessment)

* **`main`**: `39ed588`
* **`phase7-image-inspection`**: `18ab82d` (31 commits ahead of `main`, 0 behind; fast-forwardable).
* **Active parallel branches**: `phase5-images-barcodes` (`c6b3765`, uncommitted barcode work in `pdffix_desktop`), `feature/hover-inspector` (`5d70177`), `fix/flattened-rgb-icc` (`f513d2e`), `splash-screen` (`7600dee`), `ui-modern` (`57fea9f`), `live-preview` (`af3de16`).

## 2. Expected Integration Touchpoints & Conflict Areas

* **`CMakeLists.txt`**: New `core/` sources and test targets (`image_inspection_test` through `phase7_8_acceptance_test`).
* **`app/MainWindow.h/.cpp` & `app/PageView.h/.cpp`**: Fifth dock (`dockImages`), `ImageInventoryController`, `PlacementLocator`, `ImageHighlight`, Before/After inventory routing. Likely merge overlap with `feature/hover-inspector` (mouse hover / overlays) and `phase5-images-barcodes` (if barcode UI is later integrated).
* **`core/MupdfContext.h/.cpp` & `core/ObjectScanner.cpp`**: Shared MuPDF lock factory and `ScanOptions::imageDetail`. Must be preserved during any merge with `fix/flattened-rgb-icc` or `feature/hover-inspector`.
* **`core/Preflight.*` & `app/ui/panels/PreflightPanel.*`**: Three independent PPI spinboxes and worst-direction PPI evaluation.

## 3. Recommended Integration Sequence

1. **Create a dedicated integration branch** from `main` (`39ed588`), e.g. `integration/phase7-images`.
2. **Merge `phase7-image-inspection`** first (clean fast-forward from `39ed588`).
3. **Run combined regression gate** on the integration branch: clean checkout build, 23/23 CTest, `render_golden_test`, `scanner_equivalence_test`, `phase7_4_jpx_repro.py`.
4. **If integrating `fix/flattened-rgb-icc` or `feature/hover-inspector` later**: merge onto the integration branch one at a time, preserving `pdffix::newMupdfContext` at every MuPDF context creation site and `PageView::ImageHighlight` / `PlacementLocator` invariants.
5. **Perform manual desktop QA** (live window, drag-docking, 100%/125%/150%/200% DPI, Narrator/NVDA) and **re-verify `scripts/package_windows.bat`** before owner-authorized promotion to `main`.
6. **Rollback reference**: `main` at `39ed588`.

## 4. Readiness Decisions

* **GO for integration** (into an integration branch, subject to project-owner authorization).
* **GO for internal testing** (23/23 CTest, fresh checkout, JPX stress, and local Windows package verified).
* **NO-GO for public release** until: (a) ICC test-fixture redistribution rights are resolved, (b) Qt LGPL and MuPDF AGPL corresponding-source packaging obligations are fulfilled, and (c) pending real-desktop and screen-reader QA are completed.
