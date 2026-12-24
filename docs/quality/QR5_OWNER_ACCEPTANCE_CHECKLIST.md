# QR-5 / QR-5A / QR-5B Owner Acceptance Checklist

Launch the qualified Release executable:

`D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe`

For each test below: open **File → Export for Print...**, choose the named **Built-in QA Preset** from the **Preset** dropdown, choose an empty output folder, verify the description label matches, and inspect the exported TIFF(s).

## Composite TIFF Presets

| ID | Preset Name | Recommended Fixture | What to Verify |
|---|---|---|---|
| **QA-01** | CMYK 8-bit LZW | `testdata/cmyk_spot_test.pdf` | Single-file CMYK 8-bit LZW TIFF at 300 DPI. |
| **QA-02** | RGB 8-bit LZW | `testdata/cmyk_spot_test.pdf` | Single-file RGB 8-bit LZW TIFF at 300 DPI. |
| **QA-03** | Gray 8-bit LZW | `testdata/cmyk_spot_test.pdf` | Single-file Gray 8-bit LZW TIFF at 300 DPI. |
| **QA-04** | Gray 1-bit Group 4 | `testdata/cmyk_spot_test.pdf` | Single-file Gray 1-bit CCITT Group 4 TIFF at 300 DPI (`Bits8` restores when switching back to `QA-01`). |

## Separation TIFF Presets

| ID | Preset Name | Recommended Fixture | What to Verify |
|---|---|---|---|
| **QA-05** | Process and Spot Plates | `testdata/phase8/p8_cmyk_steps.pdf` | File-per-ink 8-bit LZW positive plates at 300 DPI. |
| **QA-06** | Separation G4 Positive | `testdata/phase8/p8_cmyk_steps.pdf` | File-per-ink 1-bit CCITT Group 4 positive plates (`FillOrder=1`) at 300 DPI. |
| **QA-07** | Separation 8-bit Negative | `testdata/phase8/p8_cmyk_steps.pdf` | File-per-ink 8-bit LZW negative plates at 300 DPI. |
| **QA-08** | Separation G4 Negative | `testdata/phase8/p8_cmyk_steps.pdf` | File-per-ink 1-bit CCITT Group 4 negative plates (`FillOrder=1`, inverted polarity). |

## Geometry and Mirror Presets

| ID | Preset Name | Recommended Fixture | What to Verify |
|---|---|---|---|
| **QA-09** | Horizontal Mirror | `testdata/phase8/p8_text.pdf` | CMYK 8-bit LZW 300 DPI flipped horizontally (text reads right-to-left). |
| **QA-10** | Vertical Mirror | `testdata/phase8/p8_text.pdf` | CMYK 8-bit LZW 300 DPI flipped vertically (upside down). |
| **QA-11** | Both Mirrors | `testdata/phase8/p8_text.pdf` | CMYK 8-bit LZW 300 DPI flipped horizontally and vertically (180° rotated). |
| **QA-12** | TrimBox Reference | `testdata/page_boxes_phase2.pdf` | CMYK 8-bit LZW 300 DPI cropped to TrimBox (or explicit fallback notice if missing). |
| **QA-13** | BleedBox Reference | `testdata/page_boxes_phase2.pdf` | CMYK 8-bit LZW 300 DPI cropped to BleedBox. |
| **QA-14** | High Resolution Reference | `testdata/page_boxes_phase2.pdf` | CMYK 8-bit LZW 600 DPI cropped to TrimBox (2× pixel dimensions vs `QA-12`). |

## Technical Ink Presets

| ID | Preset Name | Recommended Fixture | What to Verify |
|---|---|---|---|
| **QA-15** | Technical Ink Omission | `testdata/phase8/p8_spot.pdf` | Composite CMYK 300 DPI omitting technical inks (DieCut/Varnish excluded). |
| **QA-16** | Technical Ink Folding | `testdata/phase8/p8_spot.pdf` | Warning lists affected technical inks; **Acknowledge** checkbox starts **unchecked** and **Export** stays disabled until checked; changing page scope invalidates acknowledgement. |
| **QA-17** | Technical Spot Plates | `testdata/phase8/p8_spot.pdf` | Separation 8-bit LZW 300 DPI; manually select technical inks in the ink table and confirm dedicated plates. |

## Lifecycle and Safety Presets

| ID | Preset Name | Recommended Fixture | What to Verify |
|---|---|---|---|
| **QA-18** | Cancellation Stress Test | `testdata/cmyk_spot_test.pdf` | CMYK 1200 DPI 8-bit LZW; click **Cancel** mid-export and confirm `Cancelled` status with no partial TIFF published. |
| **QA-19** | Missing Plate Negative | `testdata/qr5b/qr5b_missing_plate_2page.pdf` | Separation 300 DPI 1-bit G4 negative across all pages with blank-plate policy; `DieCut` Page 1 shows artwork, Page 2 is uniform inverted blank (zero printed ink). |
| **QA-20** | Destination Collision Test | `testdata/cmyk_spot_test.pdf` | Export once, then re-open with same destination and confirm existing file collision refusal leaves the original bytes untouched. |

## UI & Read-Only Guard Checks
- Confirm **Delete** is disabled when any `QA-01`..`QA-20` preset is selected.
- Confirm changing any control (e.g. DPI) updates the description label to `Modified (from QA-xx — ...)`.
- Confirm **Save** / **Import** refuses overwriting a built-in QA preset name.
- Confirm Light, Dark, and System themes render the preset selector and description label legibly.
