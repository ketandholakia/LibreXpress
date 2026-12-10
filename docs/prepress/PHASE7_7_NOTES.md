# Phase 7.7 — Image selection, page navigation, highlighting and Before/After preview integration

Branch `phase7-image-inspection` (worktree `D:\ketan\github\pdffix_phase7`), continuing from Phase 7.6 (`421855d`) on `main` `39ed588`. MuPDF 1.28.7, Qt 6.8.3, MSVC 14.44, Release x64. No merge, rebase, push, tag or publish. `main`, the other worktrees and the uncommitted barcode work in `pdffix_desktop` were not touched.

## 1. Selection identity contract (Stage B)

`pdffix::PlacementLocator` (`core/ImageInspection.h`) is a session-scoped locator carrying:
- `generation` (`DocumentGeneration` from `MainWindow::inventoryGeneration_`),
- `version` (`pdffix::DocumentVersion`: `Original` or `Preview`),
- `previewRevision` (`std::uint64_t`),
- `requestId` (`std::uint64_t` from `ImageInventorySession`),
- `pageIndex`, `paintOrdinal`, optional `resourceKey`, optional `objectId`, and `scanDetail`.

Table row indexes and PDF resource object numbers (`xref`) are never used as `PageObject` selection IDs. `PlacementLocator::matchesContext(gen, ver, rev)` rejects stale locators across document replacement, Before/After switches, and Live Preview refreshes. Locators are never persisted.

## 2. Panel-to-canvas & cross-page navigation (Stage C)

* Activating a placement row (`QTableView::activated` on double-click or Enter/Return) or clicking **Reveal** / **Zoom** emits `placementActivated`, `placementRevealRequested`, or `placementZoomRequested`.
* If the target is on the current page and ready, `MainWindow::applyImageLocator` selects the `PageObject`, updates `PageView::setImageHighlights`, and calls `ensureImageRectVisible` (preserving zoom) or `zoomToImageRect` (clamped to `1%–6400%`).
* If the target is on another page, `MainWindow` stores `pendingImageLocator_` + `pendingImageZoom_` and navigates via `pageSpin_->setValue(pageIndex + 1)`. Selection, highlight, and reveal/zoom apply deterministically inside `onRenderFinished()` when the matching render and object scan arrive.
* Sorting and filtering in `ImagesProxyModel` never alter placement identity.

## 3. Canvas-to-panel synchronization (Stage D)

* Clicking a canvas image updates `MainWindow::updateSelectionUi()`, which maps `primary_` (`PageObject::id`) via `ImagesInventoryModel::observationForObject(pageIndex_, primary_)`, selects and scrolls the matching row in `ImagesPanel::selectPlacement` under a recursion guard (`syncingSelection_` / `syncingImagePanel_`), and preserves the active `Placements` or `Resources` view and active filters.
* If the current page's inventory is not yet loaded in single-page scope, `MainWindow` requests only a single-page scan (`startPageScan(pageIndex_)`) — never a full-document scan.
* Selecting a non-image object or clearing selection immediately clears `activeImageLocator_`, `PageView::clearImageHighlights()`, and `ImagesPanel::clearImageSelection()`.

## 4. Resource reuse navigation (Stage E)

* `ImagesInventoryModel::placementsForResource(key)` returns all verified observations in deterministic `(pageIndex, paintOrdinal)` order.
* `ImagesPanel` provides `<` (**Previous resource placement**), `>` (**Next resource placement**), a counter (`N / M (p.P)`), and a placement list in the Properties pane with explicit scope wording (`document-wide` vs `in scope (partial inventory)`).

## 5. Canvas highlights, reveal & zoom (Stages F & G)

* `PageView::ImageHighlight` renders a distinct cyan-teal (`overlay_colors::kImageHighlightOutline` / `kImageHighlightFill`) cosmetic-pen polygon over the page in base image-pixel coordinates.
* Verified 4-corner placement parallelograms (`PlacementGeometry::corners[0..3]`) are used whenever available (`approximate = false`, solid outline) so rotated and sheared placements align accurately under zoom, panning, mirroring, shear, CropBox offsets, UserUnit, and high DPI. When only axis-aligned bounds are available, `approximate = true` renders a dashed outline.
* `PageView::ensureImageRectVisible` pans only when needed (zero jitter when already visible) and preserves current zoom. `PageView::zoomToImageRect` fits the image within `PageView::kMinZoom`..`kMaxZoom` (`1%–6400%`).

## 6. Non-selectable observations

* Observations without a `Selectable` disposition (`ClippedAway`, `InsidePatternTile`, `InsideSoftMask`, `StencilClipOnly`, `Degenerate`, `Unrecorded`) never fabricate `PageObject` IDs or hit-test rectangles. Activating one clears canvas selection and highlights, optionally navigates to its page, and displays its metadata and reason in the Properties pane and status bar.

## 7. Before/After, Live Preview, ownership & cache safety (Stages H, I & J)

* `ImageInventoryController::setSource(activeEngine(), activeDocumentVersion(), previewRevision_)` routes scans to `engine_` (`Original`) in Before mode and `previewEngine_` (`Preview`) in After/Live Preview mode.
* `ImageInventoryController::onFinished()` rejects any result whose `(requestVersion_, requestPreviewRevision_)` or `(generation_, requestId)` no longer matches.
* A bounded LRU-style cache (max 8 entries) stores completed `InventoryJobResult`s keyed by `(generation, version, previewRevision, wholeDocument, pageIndex)` so toggling Before ↔ After is instant when already scanned, and `invalidatePreviewCache()` / `clearCache()` drops obsolete revisions on preview refresh or document replacement.
* `MainWindow` calls `imageInventoryController_->cancelAndWait()` before `engine_.loadDocument()`, `previewEngine_.loadDocument()`, `previewEngine_.closeDocument()`, and in `~MainWindow()`, preventing use-after-free or unsynchronized document access.
* `MainWindow::syncImagesThresholds()` keeps `ImagesPanel` colour/gray/1-bit thresholds synchronized with `activeProfile_.limits` (worst-direction PPI semantics unchanged from Phase 7.5).

## 8. Accessibility & keyboard navigation (Stage K)

* `ImagesPanel` interactive controls (`<`, `>`, `Reveal`, `Zoom`, `Scan`, `Scope`, `View`, `Filter`, `Search`, `Table`, `Properties`) carry accessible names and tooltips; `QTableView::activated` supports Enter/Return keyboard activation; `Ctrl+Shift+5` (`panels.images`) is preserved with zero shortcut conflicts and zero unlabelled interactive widgets.

## 9. Performance & responsiveness (Stage N)

Measured in `phase7_7_integration_test` (Release x64, `QT_QPA_PLATFORM=offscreen`):
- 5 ms `QTimer` event-loop scheduling delay during 150-page `preflight_big.pdf` scan (`N=63` samples): **median 0.00 ms, P95 0.15 ms, P99 83.35 ms, worst 83.35 ms**.
- `phase7_images.pdf`: open + initial page scan `133 ms`; selection-to-highlight `21 ms`; zoom-to-image `21 ms`; cross-page navigation `103 ms`; Before → After switch + inventory routing `135 ms`; cancellation (`cancelAndWait`) `0 ms`; document replacement `127 ms`.
- `phase7_perf_images.pdf` (100 pages, 5,100 placements): all-pages scan `168 ms`.
- Peak working set memory: `193.3 MB`.

## 10. Known limitations & pending manual QA

* **Offscreen vs real desktop QA**: Automated tests and screenshot grabs run under `QT_QPA_PLATFORM=offscreen` (Windows offscreen platform has no system font renderer, so text renders as glyph boxes in offscreen PNGs). Real desktop visual inspection, mouse-driven dock dragging, high-DPI multi-monitor scaling, and screen-reader (Narrator/NVDA) passes remain **pending for Phase 7.8**.
* **MuPDF pathological-page hang**: Page-level cancellation cannot interrupt a single pathological MuPDF page decode (documented residual risk from Phase 7.3/7.4).

## 11. Reproduction commands

```powershell
cmake --build build -j 2
ctest --test-dir build --output-on-failure
$env:LX_PHASE7_7_GRAB_DIR = "D:\ketan\github\pdffix_phase7\testdata\ui_baseline\phase7_7"
build\phase7_7_integration_test.exe
```
