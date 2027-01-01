# Changelog

Notable changes to LibreXpress. Versions follow the project version in `CMakeLists.txt`; the
"version 0.2" to "version 0.10" labels in the README are earlier development milestones, not releases.

## Unreleased

- New **File > Print...** (Ctrl+P) prints the shown version of the PDF (Before or After) at its real size, and asks
  before it shrinks pages that are larger than the paper.
- **Preflight > Check PDF/X-4...** (experimental) lists what in the saved PDF breaks PDF/X-4 rules, and can copy or
  export the list. The rules are not yet verified against the standard, and the result is not a certification.
- New **Edit > Settings** window (Ctrl+,) gathers appearance, colour and preview options in one place, and
  can turn off the startup splash screen.
- CMYK colours can now be replaced on pages whose DefaultCMYK is an ICC profile, common in prepress
  exports. The new values stay in the same profile.
- New startup splash screen with a progress bar that shows the startup step being run.
- You can change keyboard shortcuts in **Help > Keyboard shortcuts** (F1). Changes apply to every window,
  are remembered, and can all be reset to the defaults.
- **PDF thumbnails in File Explorer**: the first page as the file's picture, as a second installer
  option that is off by default.
- **PDF preview in File Explorer**: a preview pane (Alt+P) handler shows the first page. The installer
  offers it as an option that is off by default, because it replaces the current PDF previewer.
- Several PDFs can be open at once, each in its own window. Opening a file no longer replaces the one
  you are looking at; the first file uses the empty window. You can choose or drop several files together.
- The new **Window** menu lists the open PDFs. **File > Close window** (Ctrl+W) closes one of them, and
  **Quit** closes them all.
- Opening a PDF that is already open brings its window to the front, and reads the file again if it has
  changed on disk.
- A new window starts with the current preflight profile, including unsaved edits. The CMYK display
  profile is always the same in every window.
- **File > Save** (Ctrl+S) writes the pending colour replacements and the ticked fix-ups into the open PDF,
  so it matches the After view. The first save asks, and keeps the original in the same folder as
  `<name>_original.pdf`; later saves leave that backup alone.
- **Convert text to outlines** and **Edit page boxes** can update the open PDF as well as save a copy.
- The new PDF is written and checked before it takes the original's place. If the file is read-only, open in
  another program, or was changed since you opened it, the save stops and the file stays as it was.
- **Edit > Allow replacing spot colours with CMYK** (off by default) lets **Replace Matching Colour** give a spot
  ink your own CMYK values, on all pages and inside grouped artwork. Lighter tints get proportionally lighter
  values. Gradients, images, colours mixed with other inks and annotations keep the spot, and the window says so.
  Replacing a die-line ink asks first.
- **Convert this spot to CMYK** and **Convert all spot colors to CMYK** now compare every object with the original
  and write nothing if other artwork would change. Before, grouped artwork that takes its colour from the page
  around it could turn black without a warning.
- **Merge into another ink**: right-click a spot ink in Separations to move everything it prints onto another spot
  ink, on all pages, and remove the first ink. Tints are kept; where one colour uses both inks, the tints are
  combined. The merge waits with the other pending changes, for After and Save. Nothing is written if a merge would
  change the print (for example a tint overprinting the other ink) or if the ink is used in a gradient, image,
  pattern, Type 3 font, soft mask or annotation; the window names the page and the reason.
- **File > Imposition...** places the pages of a PDF in rows and columns on sheets, as a new PDF: any order of pages,
  gutters, margin, gripper, bleed, rotation, head-to-head rows, scaling to a cell, and crop marks in the inks of the
  pages. Every placed page is compared with the original, ink by ink, before the file is written.
- Imposition also makes **booklets** that are folded and stapled, and sheets for printing **on both sides**: turned, tumbled,
  work-and-turn and work-and-tumble. Every back is exactly behind its front.
- Fixed: imposition refused pages with bleed if the crop marks began exactly where the bleed ended, as they do by default.
- Fixed: imposition refused some pages with many small letters or thin lines, although they would print correctly. If a file
  is refused, a message now says so.
- **Help > About LibreXpress** shows the version number.
- **File > Gang labels...** places labels of different sizes and quantities on one roll repeat or sheet, for slit lanes,
  a guillotine or free cutting, says how many impressions to run, and writes a checked PDF.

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
