# QR-5: TIFF Export Pipeline Audit & Finding Classification

**Branch:** `quality/core-print-remediation`  
**Baseline HEAD:** `a891038` (QR-4A)  
**Pinned Dependencies:** MuPDF 1.28.7, libtiff 4.7.2, Qt 6.8.3

---

## 1. End-to-End TIFF Export Pipeline

1. **Source & Snapshot (`core/export/ExportSource.*`, `app/ExportController.*`):**
   - Captures immutable `SourceIdentity` (path, `SourceKind::OriginalPdf` or `AcceptedAfterPreview`, `DocumentGeneration`, `previewRevision`, `expectedSha256`) and `RenderUsage::Print`.
2. **Inspection (`ExportRasterizer::inspectDocument`):**
   - Reads page boxes, rotation, `/UserUnit`.
   - In `Plates` mode: runs `h_scanPageInks` (patterns, Type 3, soft masks, `/Annots`) + `h_measurePage` (`RenderUsage::Print`, CMYK + all spots) for ink identity and Print-visible coverage.
   - **Audit gap (M4):** In composite modes (`CompositeCmyk`, `CompositeRgb`, `Gray`), `inspectDocument` previously only read `raw->sepNames` and did not run `h_scanPageInks` or measure technical-ink coverage.
3. **Validation & Planning (`ExportValidation.cpp`, `ExportPlanner.cpp`):**
   - Validates format, source, page scope, DPI/limits, TIFF colour mode / bit depth / compression / layout, ICC policy, destination.
   - Computes raster dimensions, `RenderStrategy` (`FullPage` vs `VerifiedBanded`), Classic vs BigTIFF container, output file list, and `compositeFolded` / `compositeOmitted`.
   - **Audit gap (M1):** `ExportValidation.cpp` and `ExportPlanner.cpp` accept `Gray + Bits1`, whereas `TiffExportBackend::exportComposite()` hardcodes `bitsPerSample = 8`.
4. **Job Lifecycle & Output Transaction (`ExportJob.cpp`, `ExportOutputTransaction.*`):**
   - Stages into a private temporary directory, verifies each staged TIFF via `verifyFile()`, rechecks source SHA-256 and cancellation before commit, publishes with no-replace semantics (`MoveFileExW`), and rolls back / cleans up on failure or cancellation.
5. **Rasterization (`ExportRasterizer.cpp`):**
   - `h_loadPage` builds display list with `RenderUsage::Print` and overprint simulation (`CompositeCmyk` / `Plates`).
   - Enforces QR-4A `PdfSeparationEngine::detectPrintVisibilityLimitations()` fail-closed check for `RenderUsage::Print`.
   - Renders band (`h_renderBand` -> `fz_run_display_list`) into `fz_pixmap`.
   - **Audit gap (M3):** `fz_cookie` passed to `h_renderBand` never sets `cookie.abort` from `CancellationToken`; cancellation is only polled between bands, so `FullPage` (1 band) cannot abort mid-page.
6. **Pixel Transform & Encoding (`TiffExportBackend.cpp`, `TiffWriter.cpp`):**
   - Composite (`exportComposite`): mirrors H/V, inverts 8-bit `Gray + MinIsWhite`, writes rows via `ITiffWriter`.
   - Plates (`exportPlates`): writes blank pages for absent inks (`WriteBlankPlates`), renders each band once, extracts per-ink channels, applies polarity (`outputCoverageFor`) + threshold (`outputCoverageIsInk`) + photometric (`storedBitForInk`) + MSB-first bit packing (`0x80 >> (x & 7)`).
   - **Audit gap (H12):** `writeBlankPage()` 1-bit branch uses `storedBitForInk(false, photo)` and ignores `polarity`.
   - **Audit gap (M2):** `TiffWriter::beginPage()` sets `TIFFTAG_FILLORDER = FILLORDER_LSB2MSB` (2) for `CcittG4`, causing `tif_write.c` to bit-reverse the canonical MSB-first T.6 stream written by `tif_fax3.c::_PutBits`.
7. **Read-Back Verification (`TiffExportBackend::verifyFile`):**
   - Re-opens staged TIFF with `libtiff`, verifies page count, container, dimensions, `BitsPerSample`, `SamplesPerPixel`, `Photometric`, `Compression`, `FillOrder`, `InkSet`, DPI, ICC SHA-256, `ImageDescription`, `PageNumber`, and `Sha256` of decoded sample bytes.

---

## 2. Finding Classification (H12, M1–M4)

| ID | Review Claim | Disposition | Evidence / Root Cause |
|---|---|---|---|
| **H12** | Blank 1-bit plates ignore Negative polarity | **Confirmed defect** | `TiffExportBackend.cpp:536` calls `storedBitForInk(false, photo)` directly instead of `storedBitForInk(outputCoverageIsInk(outputCoverageFor(0, polarity), threshold), photo)`. With `Polarity::Negative`, blank plates encode 0% physical ink as paper (0) instead of 100% physical ink (solid). |
| **M1** | Gray + 1-bit accepted by validation/planner, backend writes 8-bit | **Confirmed defect** | `ExportValidation.cpp:78`, `TiffExportBackend::supports():28`, `ExportPlanner.cpp:222` accept `Gray + Bits1`, but `TiffExportBackend::exportComposite():163` hardcodes `spec.bitsPerSample = 8` and `ExportForPrintDialog.cpp:852` hides `depthCombo_` for `Gray`. |
| **M2** | G4 strips tagged FillOrder 2 (LSB-first) instead of FillOrder 1 | **Confirmed defect (codec/spec mismatch)** | Inspection of pinned `libtiff 4.7.2` (`tif_fax3.c:731-745` `_PutBits` + `tif_write.c:346,995` `TIFFReverseBits`) proves libtiff's G4 encoder generates **MSB-first** T.6 natively, and only reverses the bytes because `TiffWriter.cpp:191` requests `FILLORDER_LSB2MSB` (2). Tagging `FILLORDER_MSB2LSB` (1) produces standard TIFF 6.0 baseline MSB-first T.6 strips. |
| **M3** | Cancel stalls during FullPage render (token only polled between bands) | **Confirmed defect** | `ExportRasterizer.cpp:1406` zeroes `fz_cookie` and never propagates `CancellationToken` into `cookie.abort` during `fz_run_display_list`. |
| **M4** | Technical-ink scan only runs for Plates; composite can fold without warning/acknowledgement | **Confirmed defect** | `ExportRasterizer.cpp:1200` skips `h_scanPageInks` / `h_measurePage` in composite modes, and `SpotFoldPolicy::FoldIntoComposite` folds technical inks with no warning or required acknowledgement. |
