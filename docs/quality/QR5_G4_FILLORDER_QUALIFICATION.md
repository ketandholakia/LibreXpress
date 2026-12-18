# QR-5: CCITT Group 4 FillOrder Qualification (M2)

**Implementation Commit:** `e6adf28`

## 1. Root Cause Analysis (Pinned `libtiff 4.7.2`)

Inspection of the pinned `libtiff 4.7.2` source (`tif_fax3.c` & `tif_write.c`) established:
1. `tif_fax3.c::_PutBits` (lines 731–745) shifts variable-length T.6 codes into `data` from `bit = 8` down to `0`, generating **MSB-first** (`FILLORDER_MSB2LSB`) T.6 bytes natively.
2. `tif_open.c` initializes `tif->tif_flags` to `FILLORDER_MSB2LSB` (1).
3. `tif_write.c` (`TIFFFlushData1` / `TIFFWriteEncodedStrip`, lines 346, 547, 995) checks `if (!isFillOrder(tif, td->td_fillorder)) TIFFReverseBits(...)`.
4. Previously, `TiffWriter.cpp` set `TIFFTAG_FILLORDER = FILLORDER_LSB2MSB` (2) for `CcittG4`, which caused `tif_write.c` to bit-reverse the encoded strip bytes and tag the file `FillOrder = 2`.

## 2. QR-5 Resolution & Independent Decoder Matrix

`TiffWriter.cpp` now sets `TIFFTAG_FILLORDER = FILLORDER_MSB2LSB` (1) for all 1-bit codecs including `CcittG4`, and `TiffExportBackend::verifyFile()` requires `p.fillOrder == 1`.

Verified in `quality_qr5_core_test.cpp` (Section 3) and `tiff_separation_export_suite.cpp` with asymmetric 61×24 patterns (single-pixel edges, checkerboard, solid runs, odd widths, multi-strip):
- **TIFF Tag 266 (`FillOrder`):** `1` (`FILLORDER_MSB2LSB`).
- **`libtiff` read-back (`readTiffBack`):** `fillOrder == 1`, SHA-256 sample match.
- **MuPDF `fz_open_faxd` (`reverseStrip = false`):** Decodes raw strip bytes directly as canonical MSB-first T.6 with 1:1 packed row match.
- **Negative control (`reverseStrip = true`):** Spurious bit reversal fails or mismatches packed input.
- **Python Pillow 13.0.0 (`export_app_integration_test`):** Decodes `Composite 1-bit grayscale with Group 4` and `1-bit threshold with Group 4` plates cleanly.

*Note:* External commercial RIP / CTP hardware validation remains outside automated offscreen testing.
