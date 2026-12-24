# QR-5: Export Cancellation Report (M3)

**Implementation Commit:** `e6adf28`

## 1. Cooperative Cancellation Architecture

`ExportRasterizer.cpp` adds `CancelCheckDevice` via MuPDF 1.28.7 `fz_new_derived_passthrough_device()`, wrapping:
- `fz_new_list_device` in `h_loadPage()` (display-list interpretation)
- `fz_new_draw_device` in `h_renderBand()` (FullPage and VerifiedBanded rasterization)

On every leaf paint operation (`fill_path`, `stroke_path`, `fill_text`, `stroke_text`, `fill_shade`, `fill_image`, `fill_image_mask`), `ccAborted()` polls `CancellationToken::isCancellationRequested()` on the worker thread and sets `fz_cookie::abort = 1`. MuPDF's `fz_run_display_list()` (`list-device.c:1762`) exits cleanly at the next node boundary without cross-thread mutation of `fz_cookie` or unsafe thread termination.

`TiffExportBackend::exportComposite()` and `exportPlates()` also poll `token.isCancellationRequested()` inside row-processing and blank-page loops.

## 2. Uninterruptible Boundaries

- A single in-flight `fz_paint_image` (e.g., large JPX decode) or giant single-path rasterization inside `draw-device` completes before the next `CancelCheckDevice` / `fz_cookie` check.
- Cancellation requested after `ExportOutputTransaction::commit()` returns `Completed` with `cancelTooLate = true` (QR-2 contract preserved).

## 3. Measured Results (`quality_qr5_core_test.cpp` Section 4)

- **Fixture:** 4,000-path vector PDF (`600 x 800 pt`) rendered with `RenderStrategy::FullPage` at `1200 DPI` (`CompositeCmyk`).
- **Observed cancel latency:** `~51–131 ms` (within 200 ms; `51.2 ms`–`131.4 ms` across runs).
- **Terminal state & safety:** `ExportState::Cancelled`, `published` empty, `cleanupComplete == true`, no partial TIFF published, pre-existing destination file bytes unchanged.
