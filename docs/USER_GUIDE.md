# LibreXpress user guide (UI modernization)

This guide covers the modernized LibreXpress interface. Everything described here is also
reachable from the in-app Help → Keyboard shortcuts reference (`F1`).

## Getting started

- Launch `LibreXpress.exe`. The workspace shows a welcome card: click **Open PDF...** (`Ctrl+O`),
  drag a PDF onto the window, or double-click the workspace.
- Recent documents (up to five) appear on the welcome card and are never opened automatically;
  missing files are removed from the list safely. `Clear` empties the list.
- The page renders with the separations composited; hover shows ink percentages and TAC in the
  status bar.

## Settings

**Edit → Settings...** (`Ctrl+,`) collects the options that also sit in the menus (theme, canvas
background, toolbar, hover inspector, CMYK display, replacing spot colours with CMYK, live preview)
and adds one of its own: whether to show the splash screen at startup. Changes apply on **OK**;
**Cancel** changes nothing, except a CMYK display profile chosen from the window, which applies at once.

## Themes and canvas

- **View → Theme**: Light, Dark, or System (follows Windows). The choice persists.
- **View → Canvas background**: Neutral gray (default), Dark gray, Light gray, White, Custom
  color..., or Follow application theme. The canvas only affects the area *around* the page —
  rendering, soft proofing and overlays never change.
- Overlay indicator colors (page boxes, safe margin, die-line, wireframe) are fixed semantic
  colors and identical in both themes.

## Toolbar display modes

**View → Toolbar**: *Icons only*, *Icons and text* (default), or *Compact*. Also available from
the toolbar context menu. Important controls (Before/After, Live, Page, Raster, Profile) keep
visible labels in every mode.

## Separations panel

- Each ink row shows the profile-derived swatch, the ink name (spot inks carry a `Spot` badge),
  an eye toggle, a distinct `S` Solo button and the exact coverage value with a compact bar.
- Click the eye or press `Space` on a row to toggle visibility; click `S` or press `S` to solo.
  `All` / `None` show or hide every ink.
- Right-click a spot ink to move its artwork to another spot ink; see
  [Merge one spot ink into another](#merge-one-spot-ink-into-another).
- **Page overlays**: MediaBox, CropBox, BleedBox, TrimBox, ArtBox, Safe margin, die-line
  highlight and Wireframe, each with its fixed color key. `Edit page boxes...` writes checked
  boxes to a new PDF.

## Objects panel

- **Under cursor** describes the object beneath the pointer.
- **Current selection** shows the count, bounds and reference object; the quick buttons run
  Same fill (`Ctrl+Shift+F`), Same stroke (`Ctrl+Shift+S`) and Clear (`Esc`).
- **Colors on page** lists every color with fill/stroke usage. Double-click selects all objects
  using it; right-click offers color replacement and spot-to-CMYK conversion.

## Preflight panel

- **Limits & TAC** (collapsible) edits the same limits as the active profile: TAC limit, color
  tolerance, minimum line width, image resolution, minimum bleed and the RGB flag.
- **Findings** lists errors, warnings and notes with live counts; the `All` / `Err` / `Warn` /
  `Info` chips filter the list. Double-click a finding to select its objects.
- `Copy report`, `Export...` and `Check all pages...` behave as before.

### Check PDF/X-4 (experimental)

**Check PDF/X-4...** at the bottom of the Preflight panel lists, rule by rule, what in the PDF breaks PDF/X-4. It reads
the saved file and never changes it; pending changes are not included.

Each rule shows as **Failed**, **Warning**, **Not checked** or **Passed**. Double-click a page under a rule to go to that
page. **Copy report** and **Export report...** (HTML or CSV) keep the list.

The rules are not yet verified against ISO 15930-7, and some parts of the standard are not checked at all. A list without
failures is not a certification: ask your printer which checker they accept.

## Fix-ups panel

Four collapsible sections: **Fix-ups** (hairlines, 100% K text, die-line overprint, spot name
mappings), **Bleed** (mode + Preview all pages / Save fixed PDF as... / Preview bleed in
viewer...), **Report** (with a pending-changes badge), and **Legacy colour-replacement rules**, which
lists the pending color replacements and ink merges. `Remove` drops the selected one and `Clear` drops
them all. Sections remember their expanded/collapsed state.

## Before/After and Live Preview

- `Before` and `After` are a segmented control; `After` enables when edits are pending.
- **Live preview** (`Live`) rebuilds the preview automatically; the status bar shows
  `PREVIEW - changes not saved (Ctrl+B: original)` while the temporary preview is displayed.
- `Ctrl+B` toggles between original and preview.

## Changing spot inks

Both changes below apply to the whole document and wait as pending changes. Check them in `After`, then
save in one of two ways:

- **File → Save** (`Ctrl+S`) updates the open PDF. The first save asks, and keeps your original in the
  same folder as `<name>_original.pdf`.
- **Edit → Save with replacements as...** (`Ctrl+Shift+A`) writes a copy.

### Replace a spot ink with your own CMYK values

1. Turn on **Edit → Allow replacing spot colours with CMYK**. It is off by default, and the app
   remembers your choice.
2. In `Before`, select an object that uses the spot and choose **Edit → Replace Matching Colour…**
   (`Ctrl+R`), or right-click the spot in **Colors on page** and choose **Replace Matching Colour…**.
3. If **Source sample** says *Choose a source paint*, pick the fill or stroke that uses the spot.
4. Set **Change to** to *CMYK values instead of the spot*.
5. Enter the C, M, Y and K values for 100% of the spot, then click **Apply rule**. The fields start with
   the CMYK equivalent stored in the PDF, if it has one.

- Lighter tints are scaled: with M 80% for the solid, a 50% tint gets M 40%.
- Gradients, images, annotations and colors that mix the spot with other inks keep the spot, so its
  plate stays. The window tells you when this applies.
- Nothing is written if other artwork would change.
- Replacing a die-line ink asks first, because the cutter can no longer find it afterwards.

To use the CMYK equivalent stored in the PDF without entering values, right-click the spot in **Colors on
page** and choose **Convert this spot to CMYK (its alternate)**.

### Merge one spot ink into another

Use this when a job has more spot plates than it should, for example the same ink under two names.

1. In **Separations**, right-click the ink you want to remove and choose **Merge into another ink…**. From
   the keyboard, select the ink and press the Menu key or `Shift+F10`.
2. In **Merge into**, choose the ink that receives the artwork. The app then checks every page.
3. Click **Merge**. It is available only if the check finds no problems.

- Tints are kept: a 40% tint of the removed ink becomes 40% of the other ink. The app does not adjust for
  one ink being darker than the other.
- Where one color mixes both inks, the tints are combined as if one were printed over the other: 50% and
  30% become 65%, not 80%.
- To merge several inks into the same ink, repeat the steps for each one.
- Cyan, Magenta, Yellow, Black and the special `All` and `None` inks cannot be merged.
- Merging a die-line ink asks first, because artwork and die-line then share one plate.

**When a merge is refused.** The window lists the reasons it found, usually with the page, and nothing
is changed. There are no partial merges. The most common reasons:

- The ink you want to remove is used in a gradient, image, tiling pattern, Type 3 font, soft mask or annotation.
- Separate objects in the two inks overlap, and the overlap would print differently on one plate. The
  message gives the position on the page.
- The PDF defines the same ink name in two different ways.

**Switched-off layers.** Their inks are merged too, but overlaps are checked only in layers that are on.
The window warns you about this. Check those layers yourself before you print.

After saving, check the plates in your RIP or another PDF viewer before the job goes to print.

## Comparing two PDFs

**View → Compare with another PDF…** (`Ctrl+Shift+C`) lists what would print differently between the open PDF
and a reference PDF, ink by ink. Use it to check a customer's revision against the approved file, or a saved
change against the original. It never changes either PDF.

1. Choose the reference. The app first offers the original of a PDF that you saved in place, and the PDFs in
   your other windows. **Choose another file…** opens any other PDF.
2. Read the result in the **Compare** panel: which pages differ, which inks were added, removed or changed,
   and where.
3. Select a difference, or press `F3` and `Shift+F3`, to see it on the page.
4. Press `Ctrl+Shift+B` (**Show reference**) to switch between the two PDFs at the same position and zoom. While the
   reference is shown, you cannot select, change or save anything.

- **Sensitivity** decides how small a tint difference is listed. *Fine* always finds a change of 1.5% ink, and
  often one of 1%. Use *Normal* or *Coarse* if small tint changes hide the ones you are looking for.
- The saved files are compared. **Unsaved changes are not included.** After a save the result is marked as out of
  date: click **Compare again**.
- *No differences found* means none at 300 ppi and the chosen sensitivity. It does not prove that the files are
  the same: a movement under 0.1 mm, for example, may not be found.
- If a page was not compared, the panel gives the reason and calls the result incomplete.

**Limits.** Page 1 is compared with page 1, page 2 with page 2, and so on. An inserted page therefore makes every
later page look different. Pages of different sizes are not compared, and artwork that has moved as a whole is
listed as many differences.

## Step and repeat

**File → Step and repeat…** places one label many times in a new PDF, for a sheet or for one repeat of a roll. The open
PDF is not changed.

1. Save or remove any pending changes. The layout is made from the saved file.
2. Click the cut line of the label on the page. If the page has a TrimBox of the size of the label, you can skip this.
3. Choose **File → Step and repeat…** and check the blue outline on the page. You can also type the position and size.
4. Set the columns (across the web), the rows (around the cylinder), the gaps, side margin, bleed and rotation.
   To start from a cylinder, change **Gap around** to **Repeat length** and type it: the gap is then calculated.
5. Click **Create PDF…** and choose a name. The layout opens in a new window when it is written and checked.

- **Every copy is compared with the original label, ink by ink, at 300 ppi.** If one would print differently, no file is
  written and the message names its row and column.
- The size of a selected cut line is measured on the line itself, without its width.
- Neighbouring labels never overlap. If the gap is too small for the bleed, the bleed ends in the middle of the gap and
  the window says how much is left.
- There is half a gap at the start and at the end of the repeat, so the gap is the same where the repeats meet.
- Step and repeat does not add bleed to a label that has none.
- **Artwork outside the label is hidden, not removed.** If the page is a job sheet, its text is still inside the new PDF,
  and inks used only there are listed with 0%. Keep that in mind before you send the file to someone else.

### Marks

Switch on **Marks in the side margins** to add register marks, the name of each ink, ink patches and one line of text.

- Marks print only in the inks of the label itself, so they never add a plate. Inks that print only outside the label, for
  example in the text of a job sheet, are not in the list.
- Switch off every ink that should get no marks. Spot inks with a technical name, such as *Die Cut*, *Varnish* or
  *White*, are off at first. A cut line in an ordinary ink, such as magenta, is not recognised: switch that ink off yourself
  if it has no plate.
- The marks need room: with the suggested sizes and 1.5 mm bleed, the side margin must be at least 8.5 mm. The window says
  how much is needed.
- Names and patches are in the right margin, and continue in the left one if the repeat is too short.
- The text line is not remembered for the next job.
- Marks are refused on a page that blends its colours in RGB, because they could be missing on some plates.

### Distortion for a flexo plate

A flexo plate gets longer when it is bent around the cylinder. **Distortion for a flexo plate** makes the whole layout
shorter in the direction in which the web runs, so that it prints at the right length.

1. Choose how you have the value: as a percentage, as the K of the plate, or as the thickness of the plate and its base film.
2. Type it. LibreXpress suggests no value: use the one from your plate maker.
3. Compare the factor, percentage and K in the window with your own table.

- **Distort only once.** If your RIP or plate maker already does it, leave this off.
- All sizes in the window are printed sizes. In the new PDF everything is shorter, so round marks look flat there.
- A layout that LibreXpress has distorted is recognised, and cannot be distorted again. One from another program cannot be
  recognised.
- Distortion is off again each time you open the window.
- Before you make real plates, measure the repeat in the RIP or on a proof.

### Limits of step and repeat

One label from one page. A label is refused if it contains a repeating (tiling) pattern, or if an annotation
or form field that prints touches it. A layout can have 2,000 labels and be 5,080 mm long. There are no eye
marks, staggered rows or different labels in one layout yet.

## Imposition

**File → Imposition…** places the pages of the open PDF in rows and columns on sheets, as a new PDF. The open PDF is not
changed. To place one label many times, use **Step and repeat** instead.

1. Save or remove any pending changes. The sheets are made from the saved file.
2. Choose **File → Imposition…**. Leave **Pages** empty for all pages, or type them, for example `1,3-5`. They are placed
   in the order in which you type them, from left to right and from top to bottom. A page can be there more than once.
3. Choose the sheet, and type the margin and the gripper. LibreXpress does not suggest a gripper: ask your printer.
4. Set the columns, rows, gutters and bleed, and look at every sheet in the preview.
5. Click **Create PDF…** and choose a name. The sheets open in a new window when they are written and checked.

- **Every placed page is compared with the original, ink by ink, at 300 ppi.** If one would print differently, no file is
  written and the message names the page and its place.
- A page is placed at its TrimBox. If it has none, the whole visible page is used.
- A cell is as large as the largest page, or as large as you set it. Pages stand in the middle of their cell. A page that
  is larger than its cell is refused unless you choose **Make larger pages smaller** or **Fit every page to its cell**.
- **Upside down** turns every second row or column by 180 degrees, for example to put pages head to head.
- Bleed ends in the middle of the gutter, so pages never overlap. Imposition does not add bleed to a page that has none.
- Crop marks print in the inks of the pages on that sheet, so they never add a plate. They stand outside the pages, and
  between them if the gutter has room.
- The sheet, grid and marks are remembered. The pages, rotation, scaling and cell size are not.
- **Artwork outside a page's TrimBox is hidden, not removed.** Keep that in mind before you send the file to someone else.

### Printing on both sides

Choose under **Print** how the paper is turned. Pages 1 and 2 are then the front and back of the first leaf, 3 and 4 of the
second. Every back is exactly behind its front and stands the same way up.

| Print | How to use it |
|---|---|
| **Both sides, turned left to right** | The new PDF has a front and a back for each sheet. The gripper stays at the same edge. |
| **Both sides, turned top to bottom** | The same, but the gripper changes to the other edge, so it is kept free at both. |
| **Work-and-turn** | One plate set for both sides. Print, turn the paper from left to right, print the same sheet again, and cut it down the middle. |
| **Work-and-tumble** | The same, turned from top to bottom and cut across the middle. |

For a duplex printer the window says which edge to flip on. Try one sheet first.

### Booklets

Choose **Order → Booklet, folded and stapled**. Use an even number of columns; two pages stand at each fold. For a small
booklet set 2 columns and 1 row. If the number of pages is not a multiple of 4, blank pages are added at the end, and the
window says how many. Print, fold every sheet, and put them into each other: sheet 1 is on the outside.

- The dashed line in the preview is the fold. It is not printed, and no crop mark stands there.
- Creep is not compensated. With many sheets the inner pages stick out after folding, so keep text away from the outer edge.
- The binding edge is on the left.

### Limits of imposition

One PDF, and at most 2,000 pages.
A page is refused if it contains a repeating (tiling) pattern, or if an annotation or form field that prints touches it.
Links, bookmarks and form fields are not copied. Pages that blend in RGB cannot have crop marks, and cannot be on one
sheet with pages that blend in CMYK.

## Gang labels

**File → Gang labels…** places labels of **different sizes**, each with an ordered quantity, on one roll repeat or sheet,
says how often to print it, and writes the layout as a new PDF. The labels are not changed. For one label, or several of
the same size in a fixed grid, use **Step and repeat**.

1. Open the first label and save or remove any pending changes. To use a cut line, select it before you open the window.
2. Choose **File → Gang labels…**. Click **Add labels…** for the other files, or **Add next page** for the next page of a
   file. Up to 24 labels.
3. For each label type the **quantity**, and choose its area (whole page, TrimBox, the selected object, or typed values).
   **Rotation** turns it; **May turn** lets LibreXpress turn it by another 90 degrees if that saves material.
4. Choose the **cutting**:

   | Cutting | For | Result |
   |---|---|---|
   | **Slit lanes** | A roll that is slit along the web | Each lane holds one label. This is the best layout there is for this way of cutting. |
   | **Guillotine** | Sheets | Every cut runs from edge to edge. A good layout, not a proven best one. |
   | **Free positions** | Laser or plotter, roll or sheets | Uses the material best. A good layout, not a proven best one, and never worse than the other two. |

5. Type the **sizes** you can use, one on each line, width x height in mm. On a roll the height is the repeat. The size
   that needs the least material is used.
6. Set the gaps, margins and bleed, and if wanted the marks. Look at the preview and the table: how often each label is
   on the layout, how many are made, and how many of those are extra.
7. Click **Create PDF…**. **Note the number of impressions**: the file does not hold it. **Copy and close** puts it, with
   the list of labels, on the clipboard.

- Every label is on the layout at least once. If they do not all fit on one layout, LibreXpress says so and writes
  nothing: make two jobs.
- Labels are never scaled.
- Every copy is compared with its own label, ink by ink, at 300 ppi, before the file gets its name.
- Guillotine layouts have crop marks where there is room. A note says when some cuts have none.
- **Print height** below 100 % shortens the layout for a flexo plate (rolls only).
- Refused, with the reason: tiling patterns, annotations that print, labels that are already distorted, pages that blend
  in RGB, and layers in any file but the first.
- Artwork outside a label area is hidden in the new PDF, not removed.

## White plate

**File → White plate…** adds one new spot ink (named `White` by default) behind a label for clear or metallic material,
and saves it as a new PDF (`<name>_white.pdf`). The open PDF is never changed.

1. Save or remove any pending changes. The white plate is made from the saved file.
2. Optionally select the label's cut line on the page. Otherwise choose **TrimBox** or **Typed size** in the window.
3. Choose **File → White plate…** and check the preview on the grey checkerboard background. Switch on **Show white plate
   alone** to inspect the white shape by itself.
4. Set **Mode** (*Under the artwork* or *Whole label area*), **Shrink** (suggested `0.1 mm`; the right value depends on
   the press), **Ink name**, **Small parts** (*No white* or *White without shrink*), **Inks that get white**, and
   whether to include white objects.
5. If the label has a barcode, click **Confirm barcode box** once for each barcode so the space between the bars and its
   quiet zones gets solid white. You can also click **Draw box** and drag a rectangle on the preview, type **X / Y** and
   **W / H** and click **Add box**, remove boxes one by one with **Remove selected**, or use **Clear all**. A barcode that
   could not be read gets no suggestion.
6. Click **Create PDF…** and choose a new file name. The file is checked before it is saved, and then opens in a new
   window.

- **Order of printing.** The white plate is drawn last with overprint on so it does not change any other plate. Your
  press sets the real ink order. **A viewer that does not show overprint will show the white on top of the artwork.**
- **Small parts.** Narrow lines and dots can lose their white when shrunk. The window counts them, marks them in red in
  the preview, and warns you.
- **White objects.** White text or shapes on clear film get white without a gap against neighbouring colours. White
  parts touching the edge of the label area (probably a background) are off at first.
- **Refusals.** Pages whose page transparency group blends colours in RGB or gray, pages that already have a white plate
  or an ink with the same name, reserved/process ink names (`All`, `None`, `Cyan`, `Magenta`, `Yellow`, `Black`),
  step-and-repeat layouts with two or more copies, and areas larger than 400 × 400 mm are refused. RGB groups inside
  the artwork (not on the page itself) are allowed and checked plate by plate.

## Trapping

**File → Trapping…** adds narrow overprint trap strips where two flat colours touch and saves the result as a new PDF
(`<name>_trapped.pdf`). The open PDF is never changed.

**Do not use this if your RIP or plate maker already traps.** Two sets of traps make wrong plates.

1. Save or remove any pending changes. Trapping is made from the saved file.
2. Choose **File → Trapping…**. The default trap width is `0.15 mm`.
3. Check the **Inks to trap** list. Die-line, white and varnish inks are switched off automatically and are never spread
   or received into.
4. Review the **Colour pairs** list. Lighter colours spread into darker ones automatically; pairs with equal density are
   listed as undecided and are not trapped until you pick a direction. You can reverse or switch off any pair.
5. Check the preview: planned traps appear in magenta, skipped thin/small-text edges in orange dashed boxes, and edges
   touching a gradient or image in blue dotted boxes.
6. Click **Create PDF…** and choose a new file name. Traps are written into an optional content layer named `Trap` with
   overprint (`/OPM 1`), checked at 1200 ppi plate by plate before the file is kept, and opened in a new window.

- **Refusals.** Pages that do not blend in CMYK, step-and-repeat layouts, pages already marked as trapped, damaged page
  content, unsaved changes, and existing output file names are refused.

## Checking barcodes

The **Barcodes** panel (`Ctrl+Shift+8`) reads the barcodes of the page on screen from its printing plates and lists what
could stop a scanner. It never changes the PDF.

1. Click **Check this page**.
2. **Count the codes.** The panel says how many it found. Compare that with the label.
3. If one is missing, click **Mark an area** and drag a frame around it. `Esc` stops marking.
4. Click a code in the list to see it on the page, with its errors, warnings and measured values.
5. Optional: type the **Expected number**, and set how the **web runs** through the press.

- **"No barcode was found" is not good news.** Codes with the worst faults are the ones that cannot be found. If you mark a
  barcode and it still cannot be read, a scanner will probably fail too.
- **Error**: the check digit is wrong, the number is not the expected one, a red scanner would probably not see the bars,
  the contrast is below 40%, the size is below 80% or above 200%, or a quiet zone is too narrow.
- **Warning**: for example a size below 100%, a contrast below 60%, low bars, bars that are too wide or reduced too much,
  bars across the web, or bars that print in more than one ink.
- **Expected number**: an EAN or UPC code with another number is an error. For Code 128, Code 39 and ITF the text must be
  exactly the same, and a difference is a warning, because a label can have a second code. For GS1-128 codes, brackets
  may be typed or left out; in all other codes brackets must match. QR Code and Data Matrix are not compared, and the
  panel says so.
- *Hard to read* means that the bars are dark enough in red light, but the code was read only from one plate, or only by
  treating every ink as dark. Uneven bar widths can cause that. Check the code with a scanner.
- Size, bar width reduction, quiet zones and height are measured for EAN and UPC only. If the bar widths are uneven (for
  example in a low-resolution image), those values are not measured and the panel tells you to check them yourself. The
  other codes are only read.
- The page is checked as you see it: with your unsaved changes under **After**, without them under **Before**. The result
  disappears when the page changes.

**Limits.** The contrast is an estimate from the ink colours in the PDF. It does not know the material, so on clear or
metallic labels it depends on the white ink. Codes that are turned by about 45 degrees are often not found; mark them.
**The panel checks the artwork. It does not replace a scan of the printed label**, and it cannot give an ISO grade.

## Printing

**File → Print...** (`Ctrl+P`) prints on any installed printer. Choose the printer, pages, copies and paper in the
print dialog.

- It prints the version on the canvas: the original in **Before**, the pending changes in **After**.
- Pages print at their real size, centred on the paper, and are turned if they only fit that way. If pages are larger
  than the paper, you can shrink them to fit or print them at actual size with the edges cut off.
- Most printers cannot reach the edge of the paper. A page as large as the paper loses that strip at actual size.
- All inks print, also those hidden in **Separations**. Layers and annotations follow the PDF's print settings. If
  these cannot be determined, nothing is printed and a message gives the reason.
- Colours are the ones on screen, sent as RGB images of up to about 600 ppi. **A print is not a colour proof**, and it
  has no separate plates; use Export for Print for those.

## Export for Print (TIFF)

Choose **File → Export → Export for Print…** to create verified TIFF output. The dialog inspects
the selected source in the background and previews the core export plan before writing anything.
It exports a private immutable copy of the **Original** PDF by default; **Accepted After preview**
appears only when a current, accepted preview exists and shows its revision. Viewer selection,
hover, page zoom, canvas, proof profile and plate visibility never change exported pixels.

- Select the current page, all pages, or a validated range (`1-3,5,8-`); choose Media, Crop, Trim,
  Bleed or Art box. Mixed page sizes are planned per page.
- TIFF outputs include composite CMYK, direct RGB, grayscale, or separated process/spot/technical
  plates. Plate names remain exact identities; classification is advisory. Ink selection defaults
  to all reported inks. **Copy visible viewer inks** only copies the current visibility as an
  initial selection.
- Choose DPI, layout, TIFF compression/container, rendering strategy, antialiasing, polarity,
  photometric interpretation and mirroring. The planner refuses unsupported/unsafe combinations;
  requested DPI is never silently reduced. Memory and temporary-disk values are estimates, not OS
  resource guarantees; the displayed temporary-disk total includes both immutable source snapshots,
  while the planner's output-staging limit covers staged outputs/adjusted copies only.
- 1-bit plates use a fixed threshold and are explicitly labelled **Threshold — Not Screened**.
  They are not halftone screening, calibrated film, minimum-dot control or RIP output. If a page
  requires full-page rendering, the selected strategy and memory limits are validated before export.
- Existing files are never overwritten. Files are staged, decoded/verified and transactionally
  published. Progress reports job state and file/band work; cancellation waits for a safe render
  checkpoint. A late cancellation does not remove already committed files.
- Named presets store TIFF options in user settings. Import/export use versioned JSON and omit source
  paths, output folders/names, and document-specific ink selections.

Pending qualification: ICC profile embedding and destination-profile CMYK conversion are not
available; RGB is not a CMYK soft proof. BigTIFF completed outputs above 4 GiB and compatibility
with third-party RIPs/CorelDRAW are not qualified. These limitations are repeated in the export
plan/result and the Phase 8.3/8.4 reports.

## Zoom controls

Status-bar zoom control: zoom out, a logarithmic slider (1%–6400%), zoom in, an editable
percentage with presets, Fit to window (`Ctrl+0`), Fit width, and Actual pixels (`Ctrl+1`).
Zoom changes display scale only — the rasterization width is separate. Mouse wheel and
`Ctrl+=` / `Ctrl+-` work as before; the sharp-zoom detail ppi appears next to the proof
indicator.

## Workspaces, docking and floating

- **View → Workspace**: *Default*, *Inspect*, *Fix-ups*, *Focus*, *Restore previous workspace*,
  *Save current layout*, *Restore saved layout*, *Reset layout*.
- **View → Workspace → Panels** (or `Ctrl+Shift+1…4`) shows and hides each panel.
- Every panel docks left or right, floats, tab-stacks and resizes; the layout persists across
  restarts. `Reset layout` returns to the Default arrangement; legacy stateV2 settings are
  preserved but superseded by stateV3.
- `F11` (Focus canvas) returns keyboard focus to the document.

## Keyboard shortcuts

Press `F1` (Help → Keyboard shortcuts) for the complete, always-current list of commands. To
change a shortcut, click it and press the new key combination; the clear button removes it. If
the keys are already in use, LibreXpress asks before moving them. Changes apply to every window
at once and are remembered. **Reset All to Defaults** restores the original keys.

The default keys are: `Ctrl+O` open, `Ctrl+P` print, `Ctrl+Q` quit, `Ctrl+0` fit, `Ctrl+1` actual pixels, `Ctrl+=` /
`Ctrl+-` zoom, `Ctrl+R` replace color, `Ctrl+Shift+A` save with replacements, `Ctrl+B` toggle
Before/After, `Esc` clear selection, `Ctrl+Shift+F/S` same fill/stroke, `Ctrl+Shift+C` compare, `F3` next difference, `Ctrl+Shift+8` barcodes.

## Images Inspection Panel (`Ctrl+Shift+5`)

- **Placements / Resources**: Switch between per-placement observations and deduplicated image resources.
- **Select & Navigate**: Double-click (or press `Enter`) on a row to select and reveal the image on the page, navigating across pages when needed. Use **Reveal** to pan to the image at your current zoom, or **Zoom** to fit it in the viewport.
- **Resource Reuse (`<` / `>`)**: Step through all verified placements of a reused resource across the current scope.
- **Before / After & Live Preview**: In Before mode, the Images panel inspects the original PDF; in After / Live Preview mode, it inspects the active preview revision.

## Mouse Hover Inspector & ICC Plate Rendering

- **Hover Inspector (`View > Hover inspector`)**: Resting the pointer over an object displays a theme-aware floating card with object kind, declared fill/stroke colours, overprint status, position (mm), and sampled C/M/Y/K/TAC values.
- **ICC Plate Rendering**: Plate separations render with ICC enabled into the document's CMYK output intent (or built-in CMYK fallback), keeping `DeviceCMYK` plates intact while colour-managing RGB/Lab/ICC content.

## Step and repeat: several labels (Stage 2a)

In **File > Step and repeat…**, use **Additional labels** to combine up to 24 different labels (from the open PDF or other PDF files) in one layout:

- All labels must share the same cut size (within 0.1 mm).
- Choose placement: **One per column**, **One per row**, or **Per position** (comma-separated label numbers, row by row). Every label must be placed at least once.
- Only the first file may contain layers; labels that blend in a colour space other than CMYK cannot be mixed.
- Combined inks from all labels are used for marks, with warnings for spot names that differ only in spaces or capital letters, differing alternate colour definitions, or differing output intents.
- Each copy is checked against its own original label before the new PDF is saved. Multi-label layouts are marked in `PieceInfo/LibreXpress/Private/StepRepeat` so White plate refuses them.

## Preview and thumbnails in File Explorer

LibreXpress can show the first page of a PDF in File Explorer's preview pane (**Alt+P**), without
opening the application.

To turn it on, tick **Use LibreXpress for the PDF preview pane in File Explorer** in the installer. It
is off by default because it replaces whatever previews PDFs now. Uninstalling, or running the
installer again with the option cleared, puts the earlier previewer back. The portable ZIP does not
turn it on.

**Thumbnails** (the first page as the file's picture) are a second installer option, **Show the first
page of PDFs as their thumbnail in File Explorer**, also off by default. A file that cannot be shown
keeps its ordinary icon. Explorer remembers old pictures; to refresh them, clear **Thumbnails** with
Windows Disk Clean-up.

Files marked as downloaded from the internet are not previewed by Windows until you tick **Unblock**
in the file's properties.

The preview is MuPDF's ordinary screen rendering, not a proof: overprint and spot colours can look
different from the application. Files over 100 MB and files that need a password are not previewed. If
another PDF program is your default, Windows may keep using its previewer.
