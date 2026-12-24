# Changelog

Notable changes to LibreXpress. Versions follow the project version in `CMakeLists.txt`; the
"version 0.2" to "version 0.10" labels in the README are earlier development milestones, not releases.

## Unreleased

- Several PDFs can be open at once, each in its own window. Opening a file no longer replaces the one
  you are looking at; the first file uses the empty window. You can choose or drop several files together.
- The new **Window** menu lists the open PDFs. **File > Close window** (Ctrl+W) closes one of them, and
  **Quit** closes them all.
- Opening a PDF that is already open brings its window to the front, and reads the file again if it has
  changed on disk.
- A new window starts with the current preflight profile, including unsaved edits. The CMYK display
  profile is always the same in every window.
- **Help > About LibreXpress** shows the version number.

## 0.1.1 (pre-release) - 2026-12-24

- **Check all pages** now finds heavy-ink overlaps from 1 pt wide on pages up to about 3 x 2 m. It used to
  sample every page at 600 px width, so small overlaps on large pages were missed.
- The current-page findings now use the same ink measurement. It runs in the background after the page
  appears; until it finishes, the panel says so and a copied or exported report is marked incomplete.
- Total ink findings say where on the page the highest value is.
- Larger pages are sampled less finely, and the report says how small a detail can be missed.
- Checking large pages takes longer: about 1 second for a simple 2 x 1 m page, more for complex artwork.

## 0.1.0 (pre-release) - 2026-12-24

First tagged version, with a Windows installer and a portable ZIP.

### Viewing and inspection

- Process and spot separations with per-plate visibility and solo, total ink highlighting, and ink
  values under the cursor.
- Object, colour, image and page-box inspection, including a hover card, an Images panel with effective
  resolution, and a Properties panel with ink components.
- Separate View and Print rendering. Print work stops with an error when the PDF's print visibility
  cannot be determined.
- Light, dark and system themes, dockable panels and workspace presets.

### Preflight

- Label flexo, Offset and Digital profiles, editable limits and severities, and custom JSON profiles.
- Checks for the current page or all pages, with HTML and CSV reports.
- Colours in gradients and inside tiling patterns are checked for RGB, Lab, spot and registration
  colour, and patterns for heavy ink.
- Every spot in a DeviceN colour is listed, not only the first.
- New findings: black text in a gray colour space (`black-text-gray`), page boxes outside the MediaBox
  (`box-outside-media`) and no usable MediaBox (`media-box-invalid`).
- A page whose boxes, fonts or ink coverage cannot be read is reported as `incomplete-scan` instead of
  looking clean.

### Editing and export

Every operation writes a new, verified PDF or TIFF; the original PDF is never changed.

- Replace colours, change CMYK overprint, change the tint of supported spot objects, and convert spots
  to CMYK, with a Before/After preview.
- Document fix-ups for hairlines, black text overprint, die lines, spot names and bleed.
- Page-box editing and text-to-outlines conversion.
- Composite and per-plate TIFF export, including 1-bit CCITT Group 4, with saved and built-in presets.

### Responsiveness and reliability

- Ink values under the cursor stay available, without freezing the window, while images are scanned.
- Previewing and saving fix-ups, and saving page boxes, run in the background.
- A failed open keeps the current document and selection.
- Changing page during a render clears the Properties panel at once instead of showing the old object.
- A cancelled all-pages check is labelled as partial and cannot be exported as a complete report.
- An all-pages report is no longer applied to a different document.
- Damaged or very complex PDFs hit defined limits instead of exhausting memory or crashing in the cases
  covered by the regression tests.

### Known limits

- **Check all pages** samples ink coverage at 600 px page width, so very small heavy-ink overlaps on
  large pages can be missed.
- Artwork inside tiling patterns is checked but cannot be selected. Soft-mask artwork is not listed.
- There are no PDF/X or output-intent preflight checks, and password-protected PDFs cannot be opened.
- The installer is not code-signed.
- Testing on a second PC, TIFF import into CorelDRAW and RIPs, and TIFF files above 4 GiB are still open.
  See `docs/deployment/CLEAN_PC_QA_REPORT.md`.
