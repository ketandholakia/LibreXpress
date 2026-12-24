# QR-5: TIFF Polarity and Sample Semantics

**Implementation Commit:** `e6adf28`

## 1. Coverage-to-Sample Contract

- **Input coverage (`cov`):** `0` = no ink (paper), `255` = solid ink (100%).
  - For MuPDF `Plates` pixmaps: sample `cov` is directly `0..255`.
  - For MuPDF `Gray` pixmaps (`whiteBackground = 1`): sample `255` = white paper, `0` = black ink, so `cov = 255 - graySample`.
- **Polarity (`outputCoverageFor(cov, polarity)`):**
  - `Polarity::Positive`: `cov` unchanged (`0` = no ink, `255` = solid).
  - `Polarity::Negative`: `255 - cov` (`0` physical ink becomes `255` solid on film; `255` physical ink becomes `0` clear).
- **1-bit Threshold (`outputCoverageIsInk(outCov, thresholdPercent)`):**
  - `outCov * 100 >= thresholdPercent * 255` -> `true` (printed ink bit on plate).
- **Photometric (`storedBitForInk(ink, photo)`):**
  - `Photometric::MinIsWhite` (`0`): `ink ? 1 : 0` (bit `1` = ink, bit `0` = paper).
  - `Photometric::MinIsBlack` (`1`): `ink ? 0 : 1` (bit `0` = ink, bit `1` = paper).

## 2. H12 Blank-Plate Fix (`TiffExportBackend::writeBlankPage`)

- Blank plates (`MissingInkPolicy::WriteBlankPlates`, coverage `0`) now use:
  ```cpp
  const bool ink = outputCoverageIsInk(outputCoverageFor(0, polarity), threshold);
  const std::uint8_t byte = storedBitForInk(ink, photo) ? 0xFF : 0x00;
  ```
- When `byte != 0` and `(W & 7u) != 0` (odd-width 1-bit rows), unused trailing padding bits in the last byte of each row are masked (`0xFFu << (8u - (W & 7u))`), matching the rendered 1-bit path and `libtiff` read-back verification.
