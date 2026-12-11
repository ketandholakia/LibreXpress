# Phase 8.2A Rendering Fidelity & Resource Estimation Report

Date: 2026-12-11
Branch: `phase8-print-export` (worktree `D:\ketan\github\pdffix_export`)
Starting baseline: `2a64657` (29/29 CTest passed)

## 1. Executive Summary & GO / NO-GO Recommendation

Phase 8.2A resolves the rendering fidelity, resource estimation, and unsafe-publication blockers identified in Phase 8.2:

1. **Adaptive Rasterization (`RenderStrategy`)**: Implemented `Automatic` (default), `FullPage`, and `VerifiedBanded` in `ExportTypes.h`, `ExportPlanner.cpp`, `ExportRasterizer.cpp`, and `TiffExportBackend.cpp`. Unrestricted diagnostic banding (`allowDiagnosticBanding`) is isolated to test/probe options and is never used in production.
2. **Strict Fidelity Acceptance**: Relaxed production acceptance bounds (`17/255` hairlines, `< 10%` changed pixels for images) were removed from `tiff_composite_export_test.cpp`. Under production `Automatic`, all 13 content classes (including hairlines, rotated images, sheared images, and axis-aligned interpolated images) select `FullPage` when memory permits and achieve **0/255** difference against single-band references. Under constrained memory (`FullPage` > budget), `Automatic` selects `VerifiedBanded` (16-row overlap) **only** for pages within the demonstrated safe operating envelope (0/255 for flat process, solid spot, and flat overprint; ≤ 2/255 with no seam concentration for text, transparency, patterns, gradients, and softmask groups) and **refuses** pages containing stroked paths/hairlines, Type 3 glyphs, or raster images (`backend.render.banding_unsupported_content`) before publication. Underlying hairline and image band discrepancies remain unresolved in MuPDF and are confined to development-only diagnostic banding (`allowDiagnosticBanding`).
3. **Resource Estimation & `adjustedPdfBytes`**: Bounded MuPDF's store cache to `ExportLimits::mupdfStoreBytes` (64 MiB default, replacing `FZ_STORE_DEFAULT` = 256 MiB) and replaced the opaque `bandBytes * 4.0` formula with `MemoryEstimate` separating raw raster, MuPDF intermediate/color-conversion allocations, MuPDF store cache, encoder buffers, verification buffers, and process baseline. Corrected `ExportFileStats::adjustedPdfBytes` to report the actual temporary adjusted PDF size.
4. **Preventing Unsafe Output Publication**: Separated MuPDF `fz_set_error_callback` and content-affecting stream/decode warnings from benign warnings in `ExportRasterizer.cpp`. Damaged PDF streams (such as corrupt `/FlateDecode` images) now fail deterministically with `backend.render.content_errors` rather than publishing padded output with a warning. Verified multi-page transactional failure leaves unrelated destination files untouched.

**Recommendation for Phase 8.3: GO (conditional on owner review).** All 29/29 Release CTest targets (including 6,539 checks in `tiff_composite_export_test`), 23/23 golden rendering cases (`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`), independent Python TIFF validation (`executed=21 pass=21 fail=0`), and fresh-checkout verification pass.

---

## 2. Supported Rendering Strategies & Safe Operating Envelope

| Strategy | Behavior | Safe Operating Envelope | Refusal Condition |
|---|---|---|---|
| `Automatic` (default) | Selects `FullPage` when `fullPageMemory.totalWorkingSetBytes <= maxMemoryBytes`; otherwise selects `VerifiedBanded` if `bandedMemory <= maxMemoryBytes` | All PDF content when `FullPage` fits; `VerifiedBanded` envelope when `FullPage` exceeds budget | Refuses with `plan.memory` if neither fits, or `backend.render.banding_unsupported_content` if `FullPage` does not fit and a page contains strokes/hairlines or raster images |
| `FullPage` | Renders each page once (`bandRows = heightPx`, `overlapRows = 0`) and encodes through `TiffWriter` strips (256 KiB target) | All supported PDF content (0/255 banding error, 0 seams) | Refuses with `plan.memory` if `fullPageMemory.totalWorkingSetBytes > maxMemoryBytes` |
| `VerifiedBanded` | Renders in bounded bands (`maxBandBytes`, `overlapRows >= 16`) | Flat fills, solid/tinted spots, flat overprint, filled text (non-Type 3), transparency, tiling patterns (without strokes/images), axial/radial shadings, softmask groups | Refuses with `backend.render.banding_unsupported_content` if any page has `stroke_path`, `clip_stroke_path`, `stroke_text`, `clip_stroke_text`, Type 3 glyphs (`fz_font_t3_procs`), `fill_image`, `fill_image_mask`, `clip_image_mask`, interrupted/errored classification (`cookie.errors || cookie.incomplete`), or `overlapRows < 16` |

### `ClassifyDevice` Audit & Edge-Case Coverage
`ClassifyDevice` in `ExportRasterizer.cpp` sets `clsBeginTile` to return `0` (not cached, so MuPDF traverses tiling pattern bodies) and inspects `fz_text_span::font` via `fz_font_t3_procs`. Targeted regression tests in `tiff_composite_export_test.cpp` verify:
- Nested Form XObjects (safe flat form allowed; rotated image inside inner form refused by `VerifiedBanded`, rendered by `FullPage`).
- Images inside tiling patterns (refused by `VerifiedBanded`, rendered by `FullPage`).
- Type 3 glyph content (refused by `VerifiedBanded`, rendered by `FullPage`).
- Annotation appearance streams containing strokes (refused by `VerifiedBanded`, rendered by `FullPage`).
- Image masks and stroked text/clipping (refused by `VerifiedBanded`, rendered by `FullPage`).
- Optional content (OCG visibility respected; `FullPage` succeeds).

### Key Finding on Axis-Aligned Images
During strict 600 dpi `Automatic` -> `VerifiedBanded` testing in CTest, `image_axis_interp` (`/Interpolate true`, axis-aligned) exhibited `maxDiff=4` (`changedPx=292698`), exceeding the `2/255` limit despite passing `1/255` at 150 dpi. Consequently, `ClassifyDevice` in `ExportRasterizer.cpp` excludes **all** raster image operations (`fill_image`, `fill_image_mask`, `clip_image_mask`) from `VerifiedBanded`, routing them exclusively to `FullPage` (or refusing if `FullPage` exceeds memory).

---

## 3. Strict Fidelity Matrix Results

Measured via `tiff_composite_export_test` (`spikes/evidence/phase8_2a/band_tolerance_measurements.txt`, `ctest_release.log`):

- **Production `Automatic` (`FullPage`, 150 dpi, 13 classes)**: `flat`, `spot`, `overprint`, `text`, `hairline`, `gradient`, `transparency`, `softmask_group`, `images`, `image_axis_interp`, `image_rotated`, `image_sheared`, `pattern` — all 13/13 completed with `usedStrategy=FullPage`, `bands=1`, `changedPx=0`, `maxDiff=0`, and no `render.band_fidelity_unverified` warning.
- **Production `Automatic` (`VerifiedBanded` fallback, 600 dpi, `maxMemoryBytes = 90 MiB`)**:
  - Exact classes (`flat`, `spot`, `overprint`): `changedPx=0`, `maxDiff=0`.
  - Safe complex classes (`text`, `gradient`, `transparency`, `softmask_group`, `pattern`): `maxDiff <= 2`, no seam concentration (`nearBoundaryShare` within `1.6 * (4/bh) + 0.02`).
  - Unsafe classes (`hairline`, `images`, `image_axis_interp`, `image_rotated`, `image_sheared`): refused pre-publication with `backend.render.banding_unsupported_content`, `0` files published, `cleanupComplete=1`.

---

## 4. Resource Estimation Investigation (Grayscale 342.2 MiB vs 130 MiB)

### Root Cause
In Phase 8.2, `ExportPlanner` estimated `bandBytes * 4.0` (~132.8 MiB for 600 dpi A4 Gray, where raw pixmap is 33.2 MiB), while the process peaked at 342.2 MiB:
1. `MupdfRasterizer::open` passed `FZ_STORE_DEFAULT` (256 MiB) instead of a bounded cache budget.
2. When rendering CMYK/Spot/Shading PDFs to Gray (1 comp) or RGB (3 comps), MuPDF allocates intermediate 4-component/RGBA color-conversion and group buffers proportional to `renderedRows * width * 4` (~132.8 MiB per buffer at 600 dpi A4) regardless of the 1-component output pixmap size.
3. Process baseline, display list, libtiff strip encoder, and `readTiffBack` verification buffers were unmodeled.

### Resolution & Measured Comparison
`ExportRasterizer` now bounds MuPDF's store to `limits.mupdfStoreBytes` (64 MiB default), and `ExportPlanner` computes `MemoryEstimate` (`rawRasterBytes`, `intermediateAllocBytes`, `mupdfCacheBytes`, `encoderBufferBytes`, `verificationBufferBytes`, `baselineProcessBytes`). Measured via `phase8_2_export_probe` (`spikes/evidence/phase8_2a/performance_phase8_2a.log`):

| Case | Strategy | Raw (MiB) | Inter (MiB) | Cache (MiB) | Enc+Ver+Base (MiB) | Est. Peak (MiB) | Actual Peak WS (MiB) | Wall (ms) |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| A4 300 dpi CMYK LZW | `FullPage` | 33.2 | 82.4 | 64.0 | 51.7 | 231.4 | 89.1 | 587 |
| A4 600 dpi CMYK LZW | `FullPage` | 132.8 | 281.6 | 64.0 | 51.7 | 530.1 | 329.7 | 2143 |
| A4 600 dpi RGB LZW | `FullPage` | 99.6 | 281.6 | 64.0 | 51.7 | 496.9 | 407.9 | 2218 |
| A4 600 dpi Gray LZW | `FullPage` | 33.2 | 281.6 | 64.0 | 51.7 | 430.5 | 341.4 | 939 |
| A4 1200 dpi CMYK LZW | `FullPage` | 531.1 | 1078.2 | 64.0 | 51.7 | 1725.1 | 1292.4 | 8444 |
| Mixed 3-page 300 dpi CMYK LZW | `FullPage` | 532.2 | 1080.4 | 64.0 | 51.8 | 1728.4 | 1295.4 | 9981 |

All measured cases remain conservatively bounded (`Est. Peak > Actual Peak WS`). Note that `maxMemoryBytes` is a planning-time estimate gate combined with checked raw-buffer allocations, not a guaranteed hard OS process-memory cap.

### Cancellation & High-Resolution Closure
- **Production cancellation** (without `allowDiagnosticBanding`): `VerifiedBanded` cancelled in `1.2 ms` (band 2) and `FullPage` cancelled in `0.8 ms` (write hook); both cleaned up all temp files with `0` published outputs. Checkpoint polling latency does not bound a single long active render/compression call.
- **High-resolution exports** (`Automatic` → `FullPage`, small physical pages, LZW): 2400 DPI (`480x480`, 9 ms), 2540 DPI (`508x508`, 10 ms), 4800 DPI (`480x480`, 9 ms), 9600 DPI (`480x480`, 9 ms) all completed and verified. Explicit `FullPage` on A4 @ 2400 DPI was refused in planning (`plan.memory`).

---

## 5. Verification Summary & Unperformed Tests

- **Release CTest Suite**: 29/29 passed (`ctest_release.log`, 147.46 s), including `tiff_composite_export_test` (6,539 checks, 0 failed), `export_planner_test`, `export_job_test`, `export_geometry_test`.
- **Golden Rendering**: 23/23 cases passed (`golden_verification.log`); `testdata/golden/render_hashes.txt` SHA-256 unchanged (`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`).
- **Independent Python TIFF Validation**: `spikes/phase8/validate_tiff_suite.py` (`spikes/evidence/phase8_2a/independent_tiff_validation.log`) executed **21/21 checks (`pass=21 fail=0`)**: empty-input rejection (`tiff_check.py` exit 2), CMYK across 6 lossless compressions + BigTIFF (all 7 matching sample SHA-256), CMYK channel order, RGB (`lzw`, `deflatep` matching SHA-256), Gray (`none`, `lzw` matching SHA-256), multi-page mixed-size directory ordering, and corrupted/truncated file rejection.
- **Fresh-Checkout Verification**: Clean clone of commit `c0f666828408b75531d0908fe3a7c254199ba1a4` (`spikes/evidence/phase8_2a/fresh_checkout_verification.log`) configured cleanly against provisioned static libtiff 4.7.2 (`PROVENANCE.txt` verified), built all 212 Release steps (`31m 21s`, exit 0), passed **29/29 CTest targets** (`77.91 s`, exit 0; note: an initial run immediately post-build saw a 15 s event-loop timeout flake in `phase7_7_integration_test` check #37–40 which passed in `2.09 s` on re-run), passed **23/23 golden cases** with unchanged hash `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`, and passed **21/21 independent Python TIFF validation checks**.
- **Unperformed / Deferred Tests**:
  - Real RIP / CorelDRAW interoperability testing, genuine disk-full testing (simulated via fault injection), >4 GiB completed BigTIFF output (tested via small BigTIFF + 64-bit arithmetic planning), and out-of-band libtiff signer key confirmation / public ICC redistribution licensing.
