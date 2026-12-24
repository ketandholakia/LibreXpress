# Step and repeat: specification

Date: 2026-12-24
Status: **draft for the owner. Nothing is approved or implemented.** See section 12 for the decisions.

**Step and repeat places one finished label many times on a sheet or on one repeat of a roll, and writes the layout as a
new PDF.** The label is stored once and placed many times. Its artwork is not redrawn, flattened or converted.

The open PDF is never changed.

## 1. Sources

This specification is based on ISO 32000-2, the MuPDF 1.28.7 public headers, the existing LibreXpress code and the
measurements in section 6. Step and repeat is a common prepress operation, and other products offer it. This document
contains no code, internal names or screen designs from any other product, and none may be used to implement it.

ISO 32000-2 clauses used: 7.8.3 (resource dictionaries), 8.7.3 (tiling patterns), 8.10 (form XObjects), 8.11 (optional
content), 11.4.7 (page group) and 14.11.2 (page boundaries).

## 2. Terms

| Term | Meaning |
|---|---|
| Label area | The rectangle of the open page that is repeated, at its cut size and without bleed. |
| Copy | One placed label. |
| Across | The direction over the width of the web or sheet. Copies across are columns. |
| Around | The direction in which the web runs. Copies around are rows. |
| Gap | The distance between the label areas of two neighbouring copies. |
| Step | Label size plus gap, in one direction. |
| Repeat | Rows x step around. On a roll this is the length printed by one turn of the cylinder. |

## 3. What exists today

| Part | Use for step and repeat |
|---|---|
| `publishVerifiedPdf` | Writes a new PDF to a temporary place, checks it, and only then gives it its name. Use it as it is. |
| `PlateComparer` | Compares plates pixel by pixel. Use it to check every copy, with the reference in 5.6. |
| `PageGeometry` | Reads the page boxes, `Rotate` and `UserUnit`. |
| Object list and selection | Gives the position of a selected object. Use it for the label area. |
| `writePageBoxes` | Changes page boxes only. Not needed: the label area does not have to be saved in the PDF. |

Nothing in LibreXpress places a page on another page yet.

## 4. Scope

| Feature | Stage 1 | Stage 2 | Stage 3 |
|---|---|---|---|
| One label from one page, in rows and columns | Yes | Yes | Yes |
| Gaps, side margins, and a fixed repeat length | Yes | Yes | Yes |
| All copies turned by 0, 90, 180 or 270 degrees | Yes | Yes | Yes |
| Bleed up to the middle of the gap | Yes | Yes | Yes |
| Every second row or column moved by part of a step | No | Yes | Yes |
| Several different labels in one layout | No | Yes | Yes |
| Saved layouts and a list of the user's cylinders | No | Yes | Yes |
| Register marks, colour bars and text outside the labels | No | No | Yes |
| Distortion for flexo plates | No | No | Yes |
| Interlocking (nested) shapes | No | No | No |

## 5. Rules

### 5.1 The label area

**The TrimBox cannot be trusted to be the label.** On the real label job in section 6 the TrimBox is the whole page,
including the job sheet around the label. Repeating it would repeat the job sheet.

1. The user sets the label area in one of three ways:
   - from the **selected object**, for example the cut line. Use the path itself, without its line width;
   - from the **TrimBox**;
   - by typing its position and size in mm.
2. Suggest the TrimBox only if it is smaller than the visible page. Otherwise suggest nothing, and say why.
3. Always show the area on the page, with its size in mm, before anything is written.
4. The area is in page-view coordinates, after `Rotate` and `UserUnit`. It must lie inside the visible page.
5. Do not guess the label from ink names. On the same job the cut line is drawn in process magenta.

### 5.2 The layout

1. Input: columns, rows, gap across, gap around, side margin, bleed and rotation.
2. The page around is exactly rows x step, with half a gap at the start and at the end. Two layouts one after the other
   then have the same gap everywhere, which a roll needs.
3. The page across is the labels and the gaps between them, plus the side margin on both sides.
4. Instead of the gap around, the user can type the **repeat**. The gap is then repeat / rows - label size. Refuse a
   negative gap and say which repeat is the smallest possible.
5. Rotation turns every label clockwise about its centre. At 90 and 270 degrees, width and height change places in the
   step.
6. A gap of 0 is allowed.
7. Each side of the page may be at most 14,400 pt (5.08 m). Refuse a larger one. Refuse more than 2,000 copies.

### 5.3 Bleed

1. Each copy is cut off at the label area plus the bleed, but never beyond the middle of the gap. Copies never overlap.
2. If the gap is smaller than twice the bleed, say how much bleed is left. This is a note, not an error.
3. At the outer edges the bleed ends at the edge of the page.
4. Step and repeat does not create bleed. If the label has none, that is a job for the bleed fix-up.

### 5.4 The PDF

1. Copy the page's content streams, joined with a line break, into **one** form XObject. Its `BBox` is the label area plus
   the bleed.
2. The new page has one `q ... cm /Label Do Q` for each copy. Nothing else is drawn.
3. **Put the page's transparency group on the new page, not on the form.** The label then blends and overprints as it did
   on its own page.
4. **Give a nested form without `Resources` the resources of the page.** Such forms borrow them from the page they are
   on, and that page is now another one. MuPDF finds them anyway, but Ghostscript stops with an error (section 6).
   Refuse if such a form sits inside another form that has resources of its own.
5. Copy `OCProperties` and `OutputIntents` with the same graft map, so that layers and colour conversion stay the same.
6. Do not copy bookmarks, links, form fields, tags, attachments, scripts or document information.
7. `MediaBox` and `TrimBox` are the whole layout. There is no `Rotate` or `UserUnit`.

### 5.5 When to refuse

Write nothing, and give the reason, if:

- the label area is missing, empty or outside the page;
- a printing annotation or form field touches the label area plus bleed: it is not part of the page's content;
- the label area contains a tiling pattern (see 5.6), or a Type 3 font without resources of its own;
- print visibility of the layers cannot be determined (`detectUnsupportedVisibility`);
- the page cannot be drawn without errors, or needs a password;
- the PDF has unsaved changes in the window. Ask the user to save first, because the layout is made from the saved file.

### 5.6 The check

Check the finished file before it gets its name. Nothing is written if a check fails.

1. Read the new page back. It must contain exactly the expected number of copies at the expected positions, all of the
   same form.
2. Compare the plates of **every** copy with the original label at 300 ppi, using `PlateComparer` with 2 levels. Leave out
   the 2 pixels at the edge, where the copy is cut off.
3. **The reference is the original page with only its `CropBox` and `Rotate` changed**, so that MuPDF draws it turned the
   same way. Turning the pixels of an upright render is wrong: letters are smoothed differently, and every correct copy
   is reported as different (section 6).
4. Every ink of the label must be in the layout, and no ink may print in the gaps beyond the bleed.
5. A tiling pattern can be reported as different although it is correct, because MuPDF fits the pattern to its pixel
   grid. That is why stage 1 refuses them. Do not weaken the check instead.

## 6. What was measured

Measured on 2026-12-24 with a prototype that follows 5.4, at 300 ppi. "Different" is the result of the rule in 5.6.

| Case | MuPDF | Ghostscript 8.64 |
|---|---|---|
| Real label job, label 180 x 63 mm, 2 x 3, turned by 0, 90, 180 and 270 degrees | No difference | No difference (90 degrees) |
| The same with the label area and gaps between two pixels | No difference | Not tested |
| Two spot inks, text, overprint, multiply and 50% opacity | No difference | No difference |
| Gradient, image, gradient as a pattern, Type 3 font | No difference | No difference |
| Soft mask | No difference | Cannot draw the original either |
| Layers: on, off, and not printing; page with a transparency group | No difference | No difference |
| Page with `Rotate` 90 | No difference | No difference |
| Nested form without resources, before rule 4 in 5.4 | No difference | **Stops with an error** |
| Nested form without resources, with that rule | No difference | No difference |
| Tiling pattern | **5 of 6 copies reported as different** | No difference |
| Turned copies against turned pixels | **All 6 copies reported as different** | - |

- The label job was 329 KB and the layout is 331 KB, with 6 copies and with 100.
- Ghostscript is a separate renderer, but this is an old version. It ignores some layer settings, in the original and in
  the layout alike.
- **Not tested yet:** `UserUnit`, bleed that is cut off in the middle of the gap, and opening the layout in Acrobat or a
  RIP.

## 7. Speed and memory

| Work | Time |
|---|---|
| Write the layout, 6 or 100 copies | 0.1 s |
| Check 6 copies of the label job | about 2 s |
| Draw one tile of 2048 x 2048 pixels of the layout with 100 copies, reading the page each time | 3 to 4 s |
| The same tile from a display list | 0.09 s, after 2 s to make the list |

- **Use one display list for the whole check.** Reading the page again for each copy or tile draws every copy each time,
  so the time grows with the square of the number of copies.
- `extractRegion` reads the page each time. Add a way to draw regions from a list instead of changing what it does now.
- Target: a layout of 100 copies written and checked in under 20 seconds on the owner's PC.
- All work runs in the background with progress and **Cancel**. A cancelled run leaves no file.

## 8. Program structure

- New files `core/StepRepeat.h` and `core/StepRepeat.cpp`, Qt-free.
- The arithmetic of 5.2 and 5.3 is a separate function without a PDF. The window uses the same function for its preview, so
  the preview and the file cannot disagree.

```cpp
struct StepRepeatOptions {
    int pageIndex = 0;
    float labelPt[4] = {};               // page view: x0, y0, x1, y1
    int columns = 1, rows = 1;
    float gapAcrossPt = 0, gapAroundPt = 0;
    float sideMarginPt = 0;
    float bleedPt = 0;
    int rotation = 0;                    // 0, 90, 180, 270 clockwise
};
struct StepRepeatPlan {
    float pageWidthPt = 0, pageHeightPt = 0;   // height = the repeat
    float bleedAcrossPt = 0, bleedAroundPt = 0;  // what is left after 5.3
    struct Copy { float centreXPt = 0, centreYPt = 0; };
    std::vector<Copy> copies;            // row by row, from the top left
    std::vector<std::string> notes;
};
bool planStepRepeat(const StepRepeatOptions&, StepRepeatPlan*, std::string* error);
bool writeStepRepeat(const std::string& input, const std::string& output, const StepRepeatOptions&,
                     const pexport::FileStat* expectedSource, const CancellationToken&,
                     const std::function<void(double)>& progress, PdfPublishResult*, std::string* error);
```

## 9. User interface

- **File > Step and repeat…** opens a window with the settings on one side and a preview on the other.
- **Label area:** a choice of *Selected object*, *TrimBox* and *Typed size*, and the size in mm. *Selected object* is
  available if exactly one object is selected.
- **Layout:** columns, rows, gap across, gap around or repeat, side margin, bleed and rotation.
- The preview shows the page, every label area, the bleed, and the first label's artwork, so that the direction can be
  seen. An arrow shows the web direction.
- Below the preview: the number of copies, the page size, and the repeat in mm and inches.
- Notes and errors are shown in text next to the setting they belong to. **Create PDF** is available only without errors.
- Suggest the name `<name>_<columns>x<rows>.pdf` next to the open file. An existing file is never replaced.
- After the check, open the layout in a new window, as other new PDFs are opened.
- The settings are kept for the next layout, except the label area.
- All controls work from the keyboard and have accessible names.
- Say in the result: *"Artwork outside the label area is hidden, not removed."* The job sheet of the label job above, for
  example, is still inside the new file, and inks used only there are still listed, as empty plates.

## 10. Errors

| Situation | Behaviour |
|---|---|
| Something in 5.5 | Refuse before writing, with the reason and the page. |
| The repeat is too short for the rows | Show the smallest possible repeat. |
| The check finds a difference | Write nothing. Give the row, column and inks of the first copy that differs. |
| The open file changed on disk | Write nothing, and ask the user to open it again. |
| The new name is taken, the disk is full, or the folder is read-only | As `publishVerifiedPdf` reports it. |
| Cancelled | No file is left behind. |

## 11. Acceptance tests

| ID | Stage | Case | Expected |
|---|---|---|---|
| SR-01 | 1 | 1 x 1, gap 0 | Same plates as the label |
| SR-02 | 1 | 3 x 4 with different gaps across and around | 12 copies at the calculated positions |
| SR-03 | 1 | Rotation 0, 90, 180 and 270 with artwork that has no symmetry | Each turned clockwise by that angle |
| SR-04 | 1 | Repeat typed instead of the gap; repeat too short | Page height is the repeat; refused with the smallest one |
| SR-05 | 1 | Two layouts one after the other | Same gap at the join |
| SR-06 | 1 | Bleed 3 mm with a gap of 10, 4 and 0 mm | 3, 2 and 0 mm of bleed; note for the last two |
| SR-07 | 1 | Artwork outside the label area and bleed | Prints nowhere |
| SR-08 | 1 | Label area from a cut line of 1 pt | Size without the line width |
| SR-09 | 1 | TrimBox equal to the visible page | Not suggested |
| SR-10 | 1 | Page with `Rotate`, `UserUnit`, and a CropBox not at 0,0 | Right area, size and direction |
| SR-11 | 1 | Spot inks, overprint, blend modes, opacity, page with a transparency group | Every copy like the label |
| SR-12 | 1 | Gradient, image, soft mask, Type 3 font | Every copy like the label |
| SR-13 | 1 | Nested form without resources; the same inside a form with resources | Resources added; refused |
| SR-14 | 1 | Layers that are on, off, and not printing | As in the label |
| SR-15 | 1 | Tiling pattern; printing annotation; annotation outside the label area | Refused; refused; allowed |
| SR-16 | 1 | Page of more than 14,400 pt; more than 2,000 copies | Refused |
| SR-17 | 1 | Open file changed, new name taken, cancel at each step | No file written; open file unchanged |
| SR-18 | 1 | 100 copies of a dense label | Within the time in section 7 |
| SR-19 | 1 | Preview against the file | Same positions |
| SR-20 | 1 | Unsaved changes in the window | Asks to save first |

Also add mutation tests. Each of these mistakes must make the check in 5.6 fail:

- one copy moved by 0.5 pt;
- one copy left out, or turned by another angle;
- the transparency group left out for a label that needs it;
- one spot ink missing from the layout;
- the cut-off left out, so that artwork outside the label prints.

Render at least the files of SR-03 and SR-11 to SR-14 in Ghostscript too: MuPDF did not notice the missing resources.
Before release, open a layout of a real job in the RIP or viewer that the print shop uses.

## 12. Decisions for the owner

1. **Approve stage 1 only?** Recommended: yes. Moved rows and several labels need the same base, and the wishes for them
   are clearer after some real layouts.
2. **How is the label area chosen?** Recommended: as in 5.1, with the selected cut line as the main way.
3. **How is the direction named?** Recommended: by angle, with a preview. Charts for the unwind direction are numbered
   differently from one company to another. If the print shop has one fixed chart, its numbers can be added.
4. **What happens when the gap is too small for the full bleed?** Recommended: cut both bleeds in the middle of the gap,
   with a note.
5. **May artwork outside the label stay hidden in the file?** Recommended: yes in stage 1, with the sentence in section 9.
   Removing it means rewriting the artwork, which is a separate and riskier job.
6. **Is the cut line repeated with the label?** Recommended: yes, as it is in the open PDF. It then also shows whether the
   layout fits the die.
