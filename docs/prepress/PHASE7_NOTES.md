# Phase 7 — Professional Image Inspection Architecture & Summary

Phase 7 (7.0–7.8) adds Qt-free PDF image inspection, resource metadata, document-wide asynchronous inventory, worst-direction preflight resolution semantics, the `Images` dockable panel, and bidirectional canvas/preview integration to LibreXpress.

## Architecture Overview

1. **Identity Adapter (`core/ImageIdentityAdapter.h/.cpp`)**: Option A MuPDF processor hooks attribute `fill_image` / `fill_image_mask` / `clip_image_mask` callbacks to XObject xrefs (`x<xref>`) or inline containers (`i:<container>:<ordinal>`), with automatic self-test and fail-safe Option C geometry fallback.
2. **Metadata Reader (`core/ImageMetadataReader.h/.cpp`)**: Reads declared image dictionary fields into `Meta<T>` five-state values (`Known`, `ConfirmedAbsent`, `Unavailable`, `Unsupported`, `Malformed`) with per-document caching.
3. **Placement Geometry (`core/ImageGeometry.h/.cpp`)**: Double-precision SVD-based `ppiMin` (worst-direction), `ppiMax`, `ppiU`, `ppiV`, `rotationDeg`, `skewDeg`, `mirrored`, `axisRatio`, `distortionRatio`, and 4-corner placement parallelograms (`corners[4]`). MuPDF already applies `/UserUnit` to the delivered CTM.
4. **Inventory & Concurrency (`core/ImageInventory.h/.cpp`, `core/MupdfContext.h/.cpp`, `core/Cancellation.h/.cpp`)**: Page-granular `runInventoryJob` with `ImageInventorySession` (`requestId` + `DocumentGeneration`) and process-wide shared MuPDF locks (`pdffix::newMupdfContext`).
5. **Preflight Integration (`core/Preflight.h/.cpp`)**: Production low-resolution rules evaluate worst-direction `ppiMin` with independent colour, grayscale, and 1-bit thresholds; optional rules (`image-nonuniform-scale`, `image-16bit`, `image-mask-low-res`) remain disabled by default.
6. **UI & Selection (`app/ImagesInventoryModel.*`, `app/ImagesPanel.*`, `app/ImageInventoryController.*`, `app/PageView.*`, `app/MainWindow.*`)**:
   - `dockImages` (`panels.images`, `Ctrl+Shift+5`), included in the `Inspect` workspace preset.
   - `PlacementLocator` binds selections to `(generation, DocumentVersion, previewRevision, pageIndex, paintOrdinal, objectId)`.
   - `PageView::ImageHighlight` renders 4-corner parallelograms (`approximate = false`) or dashed axis-aligned fallbacks (`approximate = true`), with `ensureImageRectVisible` and `zoomToImageRect` (`1%–6400%`).
   - `ImageInventoryController` routes scans to `engine_` (`Original`) or `previewEngine_` (`Preview`) with a bounded 8-entry / 32 MiB cache and `cancelAndWait()` guards before engine reload/close.

## Known Limitations & Release Constraints

* Real desktop QA (live window font rendering, mouse drag-docking, multi-DPI monitors, Narrator/NVDA screen reader) is pending manual verification.
* Public release remains blocked on unresolved ICC test-fixture redistribution rights, Qt LGPL and MuPDF AGPL corresponding-source obligations, and pending manual QA.
