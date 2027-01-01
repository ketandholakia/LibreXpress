# LibreXpress (Qt 6, Windows)

Desktop port of the pdffix separation viewer. The C++ engine from the Android app
(`PdfSeparationEngine`, `ColorManagement`) is reused unchanged in `core/`, without JNI.

![LibreXpress showing preflight findings for a test page](docs/images/preflight.png)

The interface is fully themeable (Light / Dark / System), with independent tool panels, workspace
presets and a full keyboard-shortcut reference — see the [user guide](docs/USER_GUIDE.md) and the
[UI modernization summary](docs/ui-modernization/UI_MODERNIZATION_SUMMARY.md). Light and Dark
release-candidate screenshots live under `testdata/ui_baseline/phase6-light/` and
`phase6-dark/`.

```
core/                         Qt-free library
  PdfSeparationEngine.*       MuPDF rasteriser, one plane per ink (from the Android app)
  ColorManagement.*           Lab -> sRGB for spot swatches (from the Android app)
  PlateCompositor.*           plate visibility/solo + TAC highlight -> RGBA (multi-threaded)
  ObjectModel.*               object list types, hit testing, select-same-color, color table (no MuPDF)
  ObjectScanner.cpp           custom MuPDF device that records every painted object
  ColorReplace.*              replace rules + MuPDF color-filter rewrite, saves a new PDF
  InkMerge.*                  merges one spot ink into another, checks the result, saves a new PDF
  PdfCompare.*                compares two PDFs plate by plate (read-only)
  StepRepeat.*                places one label many times in a new PDF and checks every copy
  LayoutMarks.*               plans and draws the marks in the margins of such a layout
  tests/core_test.cpp         Tests that run without MuPDF or Qt
app/                          Qt Widgets application
  MainWindow.*                menus, channel panel, TAC panel, hover read-out
  PageView.*                  pan / zoom canvas
```

## What it does now

- Open one or more PDFs (Ctrl+O, drag and drop, or `LibreXpress.exe a.pdf b.pdf`), page spinner.
- Each PDF opens in its own window with its own panels. The **Window** menu lists the open PDFs, and
  Ctrl+W closes one window. A new window starts with the current preflight profile and settings.
- Separations panel: every process ink and every spot/Pantone plate, each with a
  visible checkbox, a Solo checkbox, and mean coverage.
- Print pages at their real size with File > Print (Ctrl+P); pages larger than the paper can be shrunk to fit.
- Save into the open PDF with File > Save (Ctrl+S): pending colour replacements and ticked fix-ups are written
  together, as the After view shows them. The first save keeps the original next to the file as
  `<name>_original.pdf`. The new PDF is checked before it takes the original's place, and the save stops
  without touching the file if it is read-only, open in another program, or changed since you opened it.
- Hover read-out in the status bar: position in mm, C/M/Y/K %, TAC, and any spot ink
  present under the cursor.
- TAC highlight: paints pixels whose C+M+Y+K total reaches the limit (default 300 %).
- Mouse wheel zooms at the cursor, drag pans, Ctrl+0 fits, Ctrl+1 is 1:1.

Object inspection (version 0.2):

- **Hover** any object: the "Under cursor" panel shows its kind and its colors exactly as the PDF
  declares them, e.g. `Path  Fill: Spot "PANTONE 485 C" 100%  (~CMYK 0/91/76/0)  Stroke: CMYK 0/0/0/100 (0.50 pt)`,
  plus image color space / pixel size / ppi and an overprint flag.
- A small **hover card** follows the cursor after a short pause and shows the same description in
  place (kind, fill and stroke as declared, image info, overprint flag) plus the position in mm and
  the C/M/Y/K/TAC values under the cursor. It hides when you leave the page, drag, zoom, or are over
  no object. Turn it off or on with **View > Hover inspector** (default on, remembered between runs).
- **Click** selects the topmost object, Ctrl+click adds/removes. Select > Same fill color
  (Ctrl+Shift+F) and Same stroke color (Ctrl+Shift+S) select every object matching the reference
  object's color, within the tolerance set in the Preflight panel (default 0.5 %).
- **Colors on page** lists every distinct fill/stroke color with usage counts; double-click one to
  select everything using it.
- Spot swatches now use the spot's device-RGB alternate (works with ICC disabled), so Pantone
  plates show their real tint instead of gray.

Known limits of the object pass: objects painted through *tiling patterns* may not be listed or selectable
(preflight still checks the colors they use); soft-mask
artwork is skipped; clipping is tracked by bounding box only; text is hit-tested by bounds.

Color replace and spot to CMYK (version 0.3):

- Right-click a color in **Colors on page** > *Replace Matching Colour…* (CMYK values, or the tint of a spot), or
  *Convert this spot to CMYK (its alternate)* (every tint), or *Convert all spot colors to CMYK*.
  Edit > Replace Matching Colour… (Ctrl+R) does the first for the selected object.
- Pending rules are listed in the **Fix-ups** panel under **Legacy colour-replacement rules** (first matching rule
  wins). *Save as...* there (or Edit > Save with replacements as..., Ctrl+Shift+A) writes a NEW PDF and leaves the
  original unchanged. You are offered to open the result. File > Save writes them into the open PDF instead.
- Replacement is by color value on all pages, covering fills and strokes: it is not per object. Gradients, images
  and annotations are not changed. What else is reached depends on the change:
  - CMYK colors: only colors set directly on the page, not inside Form XObjects or tiling patterns. Artwork there
    that takes its color from the page can still change with it.
  - The tint of a spot: only in simple PDFs without Form XObjects, images, gradients or patterns. The window gives
    the reason when it is unavailable.
  - Spot to CMYK, by its alternate or your own values: also inside Form XObjects and tiling patterns.
- CMYK or tint changes and spot to CMYK changes cannot be pending together: save or remove one kind first.
- **Edit > Allow replacing spot colours with CMYK** (off by default): Replace Matching Colour can then give a spot
  your own CMYK values instead of the alternate's. The values are for 100%; lighter tints are scaled. Every page
  object is compared with the original afterwards, and nothing is written if other artwork would change.
- Spot to CMYK accuracy equals the quality of the spot's alternate in the PDF; there is no Pantone
  library built in (the swatch data is licensed).

Merge one spot ink into another:

- Right-click a spot ink in **Separations** > *Merge into another ink…* moves everything it prints onto another
  spot ink, on all pages, and removes the first ink. Tints are kept; where one color mixes both inks, the tints are
  combined (50% and 30% become 65%).
- The merge waits with the other pending changes, for **After** and Save. The plates and objects are compared with
  the original before anything is saved.
- A merge is refused, with the reason, if it would change the print (for example where a tint overprints the other
  ink), or if the ink to remove is used in a gradient, image, tiling pattern, Type 3 font, soft mask or annotation.
  There are no partial merges, and process inks cannot be merged.
- Overlaps are checked only in layers that are switched on; the window warns about this.
- See the [user guide](docs/USER_GUIDE.md#merge-one-spot-ink-into-another) for the steps and
  `docs/prepress/INK_MERGE_SPEC.md` for the exact rules.

Compare two PDFs:

- **View > Compare with another PDF…** (Ctrl+Shift+C) compares the saved PDF with a reference, ink by ink, and lists
  the pages, inks and areas that would print differently. Neither PDF is changed.
- F3 and Shift+F3 step through the differences. Ctrl+Shift+B switches the page between the two PDFs.
- Compared at 300 ppi. Tint changes of 1.5% or more are always listed at the default sensitivity; movements under
  0.1 mm may not be found.
- Pages are compared by number. Pages of different sizes are not compared, and a page whose artwork has moved shows many
  differences.
- See the [user guide](docs/USER_GUIDE.md#comparing-two-pdfs) for the steps and
  `docs/prepress/PDF_COMPARE_SPEC.md` for the exact rules.

Step and repeat:

- **File > Step and repeat...** places one label in rows and columns in a new PDF, for a sheet or one repeat of a roll.
  The label area comes from the selected cut line, the TrimBox, or typed sizes.
- Set the gaps or a fixed repeat length, side margin, bleed, and a rotation of 0, 90, 180 or 270 degrees.
- Optional marks in the side margins: register marks, ink names, ink patches and a text line, only in the job's own inks.
- Optional distortion for flexo plates, from a percentage, the K of the plate, or its thickness.
- Every copy is compared with the original label, and every mark with the plan, ink by ink, before the file gets its
  name. The open PDF is never changed.
- Refused, with the reason: labels with tiling patterns, or with annotations that print.
- Artwork outside the label is hidden in the new PDF, not removed.
- See the [user guide](docs/USER_GUIDE.md#step-and-repeat) for the steps and `docs/prepress/STEP_REPEAT_SPEC.md` and
  `docs/prepress/MARKS_DISTORTION_SPEC.md` for the exact rules.

Imposition:

- **File > Imposition...** places several pages in rows and columns on each sheet in a new PDF, in any order.
- Set the sheet, margin, gripper, gutters, bleed and rotation, turn every second row or column upside down, and scale
  pages to their cell. The window shows every sheet before it is written.
- Optional crop marks, only in the inks of the pages.
- Every placed page is compared with the original, ink by ink, before the file gets its name.
- Booklets that are folded and stapled, and printing on both sides: turned, tumbled, work-and-turn or work-and-tumble.
- Refused, with the reason: pages with tiling patterns, or with annotations that print.
- See the [user guide](docs/USER_GUIDE.md#imposition) for the steps and `docs/prepress/IMPOSITION_SPEC.md` for the exact
  rules.

Gang labels:

- **File > Gang labels...** places labels of different sizes, each with an ordered quantity, on one roll repeat or sheet,
  works out the impressions, and writes the layout as a new PDF.
- Cut as slit lanes, with a guillotine, or in free positions. The size that needs the least material is chosen.
- Every copy is compared with its own label, ink by ink, before the file gets its name.
- See the [user guide](docs/USER_GUIDE.md#gang-labels) for the steps and `docs/prepress/GANG_LAYOUT_SPEC.md` for the
  exact rules.

Barcode check:

- The **Barcodes** panel (Ctrl+Shift+8) finds the EAN, UPC, Code 128, Code 39, ITF, QR and Data Matrix codes of a page, and
  lists what could stop a scanner: wrong check digit, bars that a red scanner does not see, low contrast, inverted bars.
- EAN and UPC codes are measured: size, bar width reduction, quiet zones and height.
- A code that is not found can be marked with the mouse. "No barcode found" is never shown as a success.
- It only reads, and checks one page at a time. It is not a verifier and gives no ISO grade; the contrast is an estimate.
- See the [user guide](docs/USER_GUIDE.md#checking-barcodes) for the steps and `docs/prepress/BARCODE_CHECK_SPEC.md` for the
  exact rules.

Preflight report (version 0.4):

- The Preflight panel lists problems for the current page, errors first: white objects set to
  overprint, total ink above the limit (300 %), RGB colors and RGB images, Lab colors, images below
  the minimum resolution (150 ppi), strokes thinner than the minimum width (0.25 pt, 0 pt hairlines
  always fail), rich black on small text, plus notes for spot colors (one line per plate) and overprint.
- All limits are editable and the list refreshes immediately. Double-click a finding to select
  its objects on the page. *Copy report* puts a plain-text report on the clipboard.
- **Check all pages...** runs the same checks on every page (progress dialog with Cancel) and opens a
  report grouped by page. Double-click a finding to jump to its page with the objects selected; *Copy report*
  gives a plain-text report. Limits come from the panel at the time you click; re-run after changing them.
  Total ink is sampled at 150 ppi or finer, so overlaps from 1 pt wide are found on pages up to about 3 x 2 m;
  larger pages get a note saying what can be missed. The finding gives the position of the highest value.
  The current-page list uses the same measurement, made in the background after the page appears; until then
  it shows "Still measuring ink coverage...". It follows the View/Print switch, while *Check all pages*
  always checks what prints, so the two can differ on files with non-printing layers.

Boxes and fonts (version 0.6): the same report also checks
- **Fonts**: fonts referenced by the page (including forms on it) that are not embedded (Error; Type 3 counts as embedded).
  Fonts listed in the page resources but never used are reported too.
- **Boxes**: a page without a TrimBox (Warning), a TrimBox without a BleedBox (Info), a BleedBox smaller than
  the minimum bleed (default 3 mm, "Min bleed" in the panel, 0 = off), and artwork that reaches a trim edge but
  does not extend the minimum bleed beyond it (selectable by double-click). White-only objects are ignored.
- Page boxes that extend outside the MediaBox, and a page without a usable MediaBox, are reported.
- Black text in a gray color space is reported separately from 100% K text: overprint mode does not protect
  the inks below it, and the black-text fix-up does not convert it.
- If boxes, fonts or rendered ink coverage cannot be read, the page gets an "incomplete-scan" finding instead of
  looking clean.
- Page-level findings (fonts, boxes) have no objects to select. Not checked: ArtBox, safety margins, font
  licensing/subsetting rules, fonts used only inside annotations.

Sharp zoom (version 0.7): when you zoom in past what the base raster can show, the visible region (plus a
margin) is re-rendered at screen resolution about 0.3 s after you stop zooming or panning, and drawn over the
base image. The status bar shows the zoom and the detail resolution ("250%  detail 1100 ppi"). Hover ink values
and object hit tests use the sharp raster and sub-pixel positions. Separations, solo, and TAC highlight apply to
the detail too. The detail raster is capped at about 3600 px per side, so at extreme zoom the resolution is limited
by that; it is dropped when you change page or raster width and is re-rendered automatically.

Text to outlines (version 0.8): Edit > Convert text to outlines... writes a NEW PDF, or updates the open one,
in which text is filled
shapes (MuPDF's vectoriser), so no fonts are needed. Per page, text MuPDF cannot reproduce faithfully is left as it
was and reported: invisible text (Tr 3), stroked or clipping text modes (Tr 1, 2, 4-7), vertical writing, and fonts
that are not embedded (unless you tick the option). After conversion every ink plate of each converted page (first
40 pages) is compared with the original; a page that differs is flagged. Not processed: annotations. Content streams of converted pages are deflated to keep files small.

PDF/X-4 check (experimental): **Check PDF/X-4...** in the Preflight panel lists, rule by rule, what in the saved PDF
breaks PDF/X-4. It only reads. The rules are not yet verified against ISO 15930-7, so it is not a certification; see
`docs/prepress/PDFX4_CHECK_SPEC.md`.

Preflight profiles and reports (version 0.9): choose **Label flexo**, **Offset**, or **Digital** in the Preflight
panel, edit thresholds and rule severities, and load/save custom JSON profiles. Text size/reverse text, black text
overprint, registration color, duplicate/technical spots, indexed/ICCBased images, split image resolution, trim
outside/safe-margin, and transparency checks add selectable findings. Transparency is reported with a note that
flattening is not available yet. **Export report...** writes self-contained HTML or CSV to a new file; when an
all-pages report is available, choose between that report and the current page. The last profile and window layout
are remembered.

Page boxes and outlines (version 0.10): the left dock now has **Separations**, **Objects**,
**Preflight**, and **Fix-ups** tabs; the preflight profile picker is in the toolbar. In Separations,
toggle each of the five page-box outlines, the profile's safe margin inside TrimBox, optional
technical-spot bounds, or a wireframe preview of paths/text/shadings (no image or fill pixels).
**Edit page boxes...** edits TrimBox, BleedBox, and ArtBox in millimetres from the rotated
CropBox's top-left; the BleedBox helper expands TrimBox on every side. Checked boxes are written
to a new PDF or, with **Update this PDF**, to the open one; the saved PDF is re-opened and its
boxes verified before it becomes available. Content streams are not edited.

Not in this version: replacing with a spot color (other than merging one spot ink into another), per-object
replace, the high-resolution region re-render.

Image inspection (Phase 7): the **Images** dock (`Ctrl+Shift+5`, shown in the **Inspect** workspace)
provides asynchronous current-page and all-pages image inventory with resource metadata (dimensions,
colour space, filter chains, masks, declared/estimated sizes), worst-direction effective PPI,
numeric sorting/filtering, bidirectional canvas selection with 4-corner parallelogram highlights,
resource reuse navigation (`<` / `>`), Reveal/Zoom, and Before/After/Live Preview routing. See
`docs/prepress/PHASE7_NOTES.md` and `docs/USER_GUIDE.md`.

Document-wide fix-ups (Phase 3): the **Fix-ups** tab offers opt-in hairline thickening,
100% K text overprint, technical die-line overprint, and exact spot-name mappings
(`source = destination`, one per line). **Preview all pages** counts candidate and skipped
objects without writing a file. **Save fixed PDF as...** accepts only a new filename,
reopens each intermediate PDF and checks every page before publishing the result; the
original is not modified. The result report is copyable, and fix-up choices and spot
mappings are saved in preflight profile JSON. Hairline thickening intentionally changes
appearance; overprint and spot-name mappings preserve the target ink plates.

Unsupported content is not guessed: Type 3 text overprint is skipped; a tiling-pattern
document is conservatively left unchanged with a reason. Hairlines in Type 3 documents
are likewise skipped. Shared Form XObjects with incompatible scaling are rejected
without writing an output PDF when a single Form-local width cannot safely fix all
uses. Images and shadings are not rewritten by these fix-ups. RGB-to-CMYK conversion
is not part of Phase 3.

## Install on Windows

Requires 64-bit Windows 10 (1809 or later) or Windows 11.

1. Open the [v0.1.1 release](https://github.com/ketandholakia/LibreXpress/releases/tag/v0.1.1) and
   download `LibreXpress-0.1.1-Setup-x64.exe` and its `.sha256` file. This is a **pre-release**: the
   release notes list the checks that are still open. See also the
   [changelog](CHANGELOG.md).
2. Optional: check the download in PowerShell. The hash must match the one in the `.sha256` file.

   ```powershell
   Get-FileHash .\LibreXpress-0.1.1-Setup-x64.exe -Algorithm SHA256
   ```

3. Run the installer. It is not code-signed, so Windows SmartScreen may warn about an unknown
   publisher; choose **More info > Run anyway** only if the hash matches.
4. Choose whether to install for yourself (no administrator rights needed) or for all users. If the
   Microsoft Visual C++ runtime is missing or too old, the installer also runs Microsoft's own
   runtime setup, which does ask for administrator rights.

Start LibreXpress from the Start menu. The installer does not change your default PDF viewer; to open
one or more files, use Ctrl+O or drag them onto the window.

To upgrade, close LibreXpress and run the newer installer over the old version. To remove it, use
**Settings > Apps > Installed apps** (**Apps & features** on Windows 10). Your settings are kept in
both cases.

### Portable version

To run LibreXpress without installing it, download `LibreXpress-0.1.1-win64-portable.zip` from the same
release, extract the whole folder and run `LibreXpress.exe` from it. The ZIP does not include the
Microsoft Visual C++ runtime: if Windows reports a missing `VCRUNTIME140.dll` or `MSVCP140.dll`, or the
app does not start, install the current
[x64 runtime from Microsoft](https://aka.ms/vs/17/release/vc_redist.x64.exe). Settings are stored in your
Windows user profile, not in the folder.

## Build on Windows

You need: Visual Studio 2022 (C++ workload), CMake 3.21+, Qt 6.5+ for MSVC 2022 64-bit.

### 1. Build MuPDF (1.25 or newer)

```
git clone --recursive https://github.com/ArtifexSoftware/mupdf.git C:\src\mupdf
cd C:\src\mupdf
git checkout 1.26.0        (or any tag >= 1.25)
git submodule update --init --recursive
```

Open `platform\win32\mupdf.sln` in Visual Studio, choose **Release | x64**, and build the
`libmupdf` and `libthirdparty` projects (building the whole solution also works). The
libraries land in `platform\win32\x64\Release\` (`libmupdf.lib`, `libthirdparty.lib`,
sometimes `libresources.lib`). Project layout varies between MuPDF versions, so if a name
differs, change `PDFFIX_MUPDF_LIB_NAMES` below.

MuPDF's solution defaults to the static runtime (/MT). Qt for MSVC uses the DLL runtime
(/MD). If the link step reports `LNK2038 RuntimeLibrary mismatch`, change the MuPDF
projects to **Multi-threaded DLL (/MD)** and rebuild them.

### 2. Configure and build LibreXpress

From a "x64 Native Tools Command Prompt for VS 2022":

```
cd pdffix_desktop
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_PREFIX_PATH=C:\Qt\6.8.0\msvc2022_64 ^
  -DPDFFIX_MUPDF_ROOT=C:\src\mupdf ^
  -DPDFFIX_MUPDF_LIB_DIR=C:\src\mupdf\platform\win32\x64\Release
cmake --build build
build\LibreXpress.exe
```

(Use `-G "Visual Studio 17 2022"` instead of Ninja if you prefer; then add
`--config Release` to the build command.) The post-build step runs `windeployqt`, so the
exe starts by double-click.

Run the complete suite (14 targets covering the engine, rendering goldens, themes, icons,
panels, workspaces, screen geometry and accessibility) with `ctest --test-dir build`.

### Optional: LittleCMS

`-DPDFFIX_USE_LCMS2=ON` makes spot-color swatches use lcms2 instead of the built-in
analytic Lab -> sRGB formula. It is off by default because MuPDF bundles its own
`lcms2mt`, and linking a second copy can cause duplicate-symbol errors. The analytic
path is accurate enough for swatches; separations and ink values do not use it.

## Licenses

LibreXpress is licensed under the **GNU AGPL v3 or later** (see [LICENSE](LICENSE) and
[NOTICE](NOTICE)), because it links MuPDF, which is AGPL-3.0-or-later. Using it inside your own
company is fine; if you give a build to others or run it as a network service, you must offer
the complete source under the AGPL, or buy Artifex's commercial MuPDF license and drop the AGPL
requirement for your own code. Qt is used under the LGPLv3 (link dynamically, which this CMake
does). What each component requires if you redistribute a build is in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
