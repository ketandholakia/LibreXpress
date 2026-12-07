# Phase 2 verification (`phase2-page-boxes`)

Generated fixtures: `testdata/page_boxes_phase2.pdf` (non-symmetric boxes,
offset CropBox, 90° rotation) and `testdata/page_boxes_missing.pdf` (no optional
boxes). Recreate with `python testdata/generate_phase2_boxes.py`. The existing
`testdata/rotated.pdf` is also checked.

## Screenshots

- [Five boxes plus Label flexo safe margin, rotated fixture](five_boxes_safe_margin.png)
- [Numeric editor, millimetres in rotated crop-relative coordinates](box_editor.png)
- [Wireframe without filled pixels](wireframe.png)
- [Die-line spot highlight](dieline.png)
- [Existing rotated fixture](rotated_existing.png)

For boxes that extend outside the crop (notably MediaBox), select **Fit to
window** after enabling the overlay to see the full outline.

## Exact command output (salient commands)

`cmd /c build.bat` (Release, MuPDF-linked; Qt emits its existing CMP0156
deprecation warning):

```text
-- Configuring done (0.2s)
-- Generating done (0.1s)
-- Build files have been written to: D:/ketan/github/pdffix_desktop/build
ninja: no work to do.
Test project D:/ketan/github/pdffix_desktop/build
    Start 1: core_test
1/1 Test #1: core_test ........................   Passed    1.02 sec
100% tests passed, 0 tests failed out of 1
Total Test time (real) =   1.03 sec
```

`build\core_test.exe testdata\page_boxes_phase2.pdf geometry`:

```text
MediaBox: -30.000 -20.000 290.000 400.000
CropBox: 0.000 0.000 270.000 380.000
BleedBox: 4.000 2.000 268.000 374.000
TrimBox: 17.000 15.000 254.000 355.000
ArtBox: 37.000 35.000 233.000 342.000
```

These asymmetric, rotated coordinates are checked explicitly in the core
test. The GUI's **Save As**, using **BleedBox = TrimBox + 3 mm**, produced
`phase2_edited_boxes_final.pdf` outside the repo; re-reading through the
core scanner printed:

```text
MediaBox: -30.000 -20.000 290.000 400.000
CropBox: 0.000 0.000 270.000 380.000
BleedBox: 8.495 6.497 262.505 363.504
TrimBox: 16.999 15.001 254.001 355.000
ArtBox: 37.001 34.999 232.999 342.000
```

The original and GUI-written PDF each have exactly the same 27-byte page
content stream, SHA-256
`9ee3de5a0f208644c190af396eea066255521f0f4738ad41c9cdb8bcdc636cdb`.
The original document SHA-256 is
`8901d1246962a91091411adcad034755bc8d3f2869ce7feac4fff104c2ac1fa5`;
it was unchanged after GUI Save As. The core test also creates previously
absent boxes, verifies the exact re-read, rejects an existing output file,
and compares the content stream. UI checks showed the four tabs, toolbar
profile picker, five independent box toggles, safe margin, die-line highlight
and wireframe.

SHA-256 comparison against the before-run list:

```text
Original PDFs verified: 30
Changed: 0
```

Under Label flexo, the complete Copy report text matched the saved Phase 1
output on `preflight_test.pdf`, `cmyk_spot_test.pdf`, `bleed_short.pdf`,
`no_boxes.pdf`, `bleed_ok.pdf`, `rotated.pdf` and `text_embedded.pdf`.

**Not verified:** every rotation angle and inherited-box combination in
customer PDFs. Wireframe uses existing flattened path geometry; for text and
shadings the scanner supplies bounding rectangles, not glyph outlines.
The saved PDF is not committed: it is an output artifact, not a fixture.
