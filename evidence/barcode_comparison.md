# Barcode fixture comparison (integrated build)

Source: `phase5_barcode_spike --decode testdata/phase5_barcodes.pdf <dpi>` at the tested DPI set 300/384/600, compared against `testdata/phase5_barcodes_expected.txt`. The fixture has **20 pages** (`phase5_barcodes_placement.csv` is 21 lines: 1 header + 20 data rows). Regenerate the inputs and this report with the commands in the script docstring.

| Page | Fixture | Expected text | Decoded @300 | Decoded @384 | Decoded @600 | Result | Classification |
|---|---|---|---|---|---|---|---|
| 1 | ean13-vector | 5901234123457 | 5901234123457 | 5901234123457 | 5901234123457 | ok | decode-ok |
| 2 | ean13-raster | 5901234123457 | 5901234123457 | 5901234123457 | 5901234123457 | ok | decode-ok |
| 3 | code128-vector | PHASE5-128 | PHASE5-128 | PHASE5-128 | PHASE5-128 | ok | decode-ok |
| 4 | code128-raster | PHASE5-128 | PHASE5-128 | PHASE5-128 | PHASE5-128 | ok | decode-ok |
| 5 | qrcode-vector | PHASE5-QR | PHASE5-QR | PHASE5-QR | PHASE5-QR | ok | decode-ok |
| 6 | qrcode-raster | PHASE5-QR | PHASE5-QR | PHASE5-QR | PHASE5-QR | ok | decode-ok |
| 7 | datamatrix-vector | PHASE5-DM | PHASE5-DM | PHASE5-DM | PHASE5-DM | ok | decode-ok |
| 8 | datamatrix-raster | PHASE5-DM | PHASE5-DM | PHASE5-DM | PHASE5-DM | ok | decode-ok |
| 9 | rotated-bars | PHASE5-128 | - | - | - | no-decode | decode-limit finding |
| 10 | rotated-page | 5901234123457 | 5901234123457 | 5901234123457 | 5901234123457 | ok | decode-ok |
| 11 | spot | 5901234123457 | 5901234123457 | 5901234123457 | 5901234123457 | ok | decode-ok |
| 12 | rich-black | 5901234123457 | 5901234123457 | 5901234123457 | 5901234123457 | ok | decode-ok |
| 13 | short-quiet-zone | 5901234123457 | 5901234123457 | 5901234123457 | 5901234123457 | ok | decode-ok |
| 14 | asymmetric-image | PHASE5-128 | - | - | - | no-decode | decode-limit finding |
| 15 | tiny | 5901234123457 | - | - | 5901234123457 | ok | decode-ok (dpi-limited) |
| 16 | low-contrast | PHASE5-128 | PHASE5-128 | PHASE5-128 | PHASE5-128 | ok | decode-ok |
| 17 | striped-artwork | (must not decode) | - | - | - | pass | negative-control (pass) |
| 18 | no-barcode | (must not decode) | - | - | - | pass | negative-control (pass) |
| 19 | low-ppi-image | 5901234123457 | 5901234123457 | 5901234123457 | 5901234123457 | ok | decode-ok |
| 20 | 600-ppi-image | PHASE5-QR | PHASE5-QR | PHASE5-QR | PHASE5-QR | ok | decode-ok |

## Decode thresholds (lowest successful tested DPI)

- page 1 `ean13-vector`: 300 dpi (lowest successful tested dpi)
- page 2 `ean13-raster`: 300 dpi (lowest successful tested dpi)
- page 3 `code128-vector`: 300 dpi (lowest successful tested dpi)
- page 4 `code128-raster`: 300 dpi (lowest successful tested dpi)
- page 5 `qrcode-vector`: 300 dpi (lowest successful tested dpi)
- page 6 `qrcode-raster`: 300 dpi (lowest successful tested dpi)
- page 7 `datamatrix-vector`: 300 dpi (lowest successful tested dpi)
- page 8 `datamatrix-raster`: 300 dpi (lowest successful tested dpi)
- page 9 `rotated-bars`: not decoded at tested DPIs
- page 10 `rotated-page`: 300 dpi (lowest successful tested dpi)
- page 11 `spot`: 300 dpi (lowest successful tested dpi)
- page 12 `rich-black`: 300 dpi (lowest successful tested dpi)
- page 13 `short-quiet-zone`: 300 dpi (lowest successful tested dpi)
- page 14 `asymmetric-image`: not decoded at tested DPIs
- page 15 `tiny`: 600 dpi (lowest successful tested dpi)
- page 16 `low-contrast`: 300 dpi (lowest successful tested dpi)
- page 19 `low-ppi-image`: 300 dpi (lowest successful tested dpi)
- page 20 `600-ppi-image`: 300 dpi (lowest successful tested dpi)

OVERALL: no mismatches; negative controls pass; 2 decode-limit finding(s) (pages 9, 14)
