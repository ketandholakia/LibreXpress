# Geometry and composite colour checks

The deterministic end-to-end fixtures in `core/tests/tiff_composite_export_test.cpp` are decoded by the independent test TIFF reader. The five page-box cases are based on a PDF with MediaBox `[100 200 500 700]`, CropBox `[120 220 480 680]`, TrimBox `[140 240 460 660]`, BleedBox `[110 210 490 690]` and ArtBox `[160 260 440 640]`.

| Box | Expected output at 72 dpi | Adjusted temporary PDF | Pixel proof |
|---|---:|---|---|
| Crop | 360 x 460 | No | Magenta marker inside CropBox |
| Trim | 320 x 420 | No | Black trim marker |
| Bleed | 380 x 480 | Yes | Yellow marker outside original CropBox survives |
| Media | 400 x 500 | Yes | Yellow marker outside original CropBox survives |
| Art | 280 x 380 | No | 10% cyan field |

Each case verifies dimensions, the correct colour-channel values, no temporary-file leftovers and an unchanged source PDF SHA-256. Missing TrimBox falls back to CropBox with `geometry.box_fallback`. Rotation 0, 90, 180, 270 and -90 is checked with four differently coloured corner markers; UserUnit and mixed page sizes are also covered. All tags and pixel arrays are decoded from the written TIFF, not just read from the plan.

Analytic DeviceCMYK patches check the C/M/Y/K order and no-ink paper. RGB and gray fixtures check endpoints, white background and the chosen photometric tag. Overprint and knockout patches check four-channel values. Spot folding and technical-ink omission use MuPDF's separation behaviour and are sampled after export; no RGB swatch reconstruction is used. ICCBased CMYK, Lab, DefaultCMYK and ICC-tagged RGB image samples are not yet backed by independent colourimetric reference values; the test currently checks conversion plausibility and profile influence. A one-colour DeviceN alternate has an analytic cyan expectation. These limits are part of the Phase 8.2 NO-GO decision, alongside the banding defect.
