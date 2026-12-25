# White plate: specification

Date: 2026-12-25
Status: **stage 1 is approved and implemented (2026-12-25). Stage 2 is not approved.** Section 12 lists the decisions.

A label on clear or metallic material needs white ink under the artwork, or the colours look weak. **The white plate adds
one new spot ink that covers the artwork and is a little smaller than it**, so that no white shows at the edges when the
press is slightly out of register. The result is a new PDF. The artwork itself is not changed.

## 1. Sources

This specification is based on ISO 32000-2, the MuPDF 1.28.7 source and headers, the existing LibreXpress code and the
measurements in section 6. White underprint is common prepress work, and other products offer it. This document contains no
code, internal names or screen designs from any other product, and none may be used to implement it.

ISO 32000-2 clauses used: 8.5.3 (path painting), 8.6.6.4 (Separation colour spaces), 8.6.7 (overprint), 11.3.4 (blending
colour space) and 14.5 (page-piece dictionaries).

## 2. Terms

| Term | Meaning |
|---|---|
| White | The new spot ink. It prints at 100% or not at all. |
| Shrink | The distance by which the white stays inside the edge of the artwork. |
| Label area | The part of the page that gets white, as in step and repeat. |
| White object | Artwork painted in white, for example white text on red. It leaves nothing on the plates. |
| Technical ink | An ink that does not print on the label, such as a cut line. |

## 3. What exists today

| Part | Use here |
|---|---|
| `extractRegionKeepingPage` | Draws the plates in parts. The shape of the white comes from them. |
| `publishVerifiedPdf` | Writes a new PDF, checks it, and only then gives it its name. |
| `PlateComparer` | Checks that no existing plate has changed. |
| `isDielineSpot` | Tells which inks the preflight profile lists as technical. |
| Label area in step and repeat | The same three ways to choose the area. Share the code. |
| `findBarcodes` | Finds the barcodes that need a white box. |

Nothing in LibreXpress makes a shape smaller or turns pixels into a path yet.

## 4. Scope

| Feature | Stage 1 | Stage 2 |
|---|---|---|
| White under the artwork, with shrink | Yes | Yes |
| White over the whole label area, with shrink at its edge | Yes | Yes |
| White for white objects | Yes | Yes |
| No white for chosen inks | Yes | Yes |
| Solid white boxes, for example behind barcodes | Yes | Yes |
| List of small parts that get no white | Yes | Yes |
| No white for chosen objects, for example a metallic logo | No | Yes |
| White larger than the artwork (spread) | No | Yes |
| Tints of white, and a second white | No | No |
| Trapping between the colours | No | No |

## 5. Rules

### 5.1 Where white goes

1. The user chooses **Under the artwork** or **Whole label area**.
2. Under the artwork means: every place where a chosen ink prints at 5% or more. White is solid there, also under tints,
   gradients and images. A half-strength white would need a decision for each job.
3. Every ink of the page has a check box. Technical inks are off at first. If only inks that are off print in a place, it
   gets no white. This is also the way to keep a metallic effect that has its own ink.
4. Artwork outside the label area gets no white. Job sheets often have text and colour patches there.
5. The user must choose the label area. Use the rules in `STEP_REPEAT_SPEC.md` 5.1, plus the bleed.

### 5.2 White objects

**White text on clear film becomes transparent, unless the white plate prints it.** The plates cannot show this: a place
painted in white looks the same as an empty one.

1. Draw the page a second time to see where anything was painted. A place that was painted but has no ink on any plate is
   a white object. Look at whole connected parts: drop a part only if it has no 2 × 2 block of pixels anywhere and touches
   a place where nothing was painted and there is no ink (an anti-aliasing sliver). Never delete single pixels from a part
   that stays, and keep parts smaller than 6 pixels inside artwork so they do not turn into holes.
2. White objects get white. Do not shrink an edge between a white object and coloured artwork: both need white there. Also
   include each anti-aliased edge pixel with 2 or more ink levels (even below 5%) that touches a kept white object in any
   of the 8 directions, so small white text and thin white lines leave no fringe holes.
3. A white part that touches the edge of the label area is probably a background, not artwork. It is off at first. Show it
   and let the user switch it on.
4. Tell the user how many white parts were found (6 pixels or larger), and show them on the page.

### 5.3 Shrink

1. Shrink is from 0 to 1 mm. Suggest 0.1 mm. The right value depends on the press, so the window says so.
2. The distance is the same in every direction.
3. Do not shrink at the edge of the bleed. The label is cut inside it, and a gap would show there.
4. **Small parts can lose their white completely.** On a real label, 0.1 mm removed it from 241 of 778 separate parts, and
   0.2 mm from 567. Most were small letters and dots. Never do this silently: show the number, and mark the parts.
5. The user chooses what happens to them: **no white** (suggested) or **white without shrink**. The second one can show
   white edges.

### 5.4 White boxes and barcodes

**A barcode on clear film needs white between the bars too.** White under the bars only does not help a scanner.

1. The user can draw rectangles that get solid white. They are not shrunk.
2. Suggest one for each barcode that is found: the code plus the quiet zones it needs. The user confirms each one.
3. A barcode in the label area without a box is a warning, but only with *Under the artwork*.
4. A barcode that could not be read gets no suggestion. Say this in the window, because the check can miss one.

### 5.5 The PDF

1. The white is one path, filled with a `Separation` colour space. Its name is `White` at first, and the user can change it.
2. **Draw it as the last thing on the page, with overprint on** (`/OP true /op true /OPM 1`). The other ways failed in the
   measurements. The order in which the inks print is set on the press, not in the PDF.
3. Put the page's own content between `q` and `Q`, so that it cannot change the white.
4. The colour space needs a colour for screens. Use a pale one that can be seen on white paper. **A viewer that does not
   show overprint will show the white on top of the artwork.** Say so in the window and in the guide.
5. Get the shape at 1200 ppi. Follow the pixel edges and simplify them by at most 0.71 pixels (0.015 mm).
6. Write a mark of LibreXpress in the page's `PieceInfo`, with the settings.
7. Suggested file name: `<name>_white.pdf`.

### 5.6 When to refuse

Write nothing, and give the reason, if:

- the page already has the mark, or an ink with the same name. Two whites under one label are a mistake;
- another ink has *white*, *weiss* or *blanc* in its name, unless the user confirms that it is something else;
- **the page itself has a transparency group that does not blend in CMYK.** The white then changed the other plates
  (section 6). RGB groups inside the artwork (not on the page itself) changed no other plate in MuPDF or Ghostscript and
  are allowed; the whole-page plate comparison still runs;
- the shape would be empty;
- a printing annotation or form field touches the label area;
- print visibility of the layers cannot be determined, the page cannot be drawn without errors, or it needs a password;
- the PDF has unsaved changes in the window;
- the label area with its bleed is larger than 400 x 400 mm.

Make the white plate first and the step and repeat layout after it. A layout made by LibreXpress is refused.

### 5.7 The check

Check the finished file before it gets its name. Nothing is written if a check fails.

1. Every existing plate must be the same as before, over the whole page, at 300 ppi with `PlateComparer`.
2. The only new ink is the white one.
3. Compare the white plate with the planned shape. No pixel may differ by more than 90 of 255 levels, except at the edge of
   the page.
4. No white may be outside the label area with its bleed.
5. Measure the distance from the white to the edge of the artwork again in the finished file over the whole label area
   (full width) at 1200 ppi in overlapping strips (overlap at least `shrink + 0.1 mm`). Build the artwork mask from the
   original with the same rules as the plan (chosen inks, white objects, and edge pixels touching kept white objects).
   Shrink it by `shrink + 0.03 mm` (all resulting pixels must be white in the finished file). When `shrink` is at least
   0.03 mm, shrink it by `shrink - 0.03 mm` (no pixel outside may be white). When `shrink` is smaller than 0.03 mm,
   white may extend up to `0.03 mm - shrink` outside the mask in all directions (using the same `KeepEdges` as the
   plan). Only solid white boxes and small parts kept without shrink are left out.

## 6. What was measured

Measured on 2026-12-25 with a prototype, which is not part of the repository.

**How to place the white.** A real label with five inks, shrink 0.1 mm:

| Way | Changed pixels on other plates (MuPDF, 300 ppi) | White plate |
|---|---|---|
| First, below the artwork, with overprint | 0 | **95% of it missing**: the artwork wipes it out |
| Last, without overprint | **744,845** | Complete |
| Last, with overprint and `Multiply` | **563,563** | Complete |
| **Last, with overprint** | **0** | **Complete** |

Ghostscript 8.64 at 150 ppi agrees for the first, second and fourth way: with the fourth, all five plates have no differing
pixel. The third way was not tested there.

**Test files.** The chosen way was used on page 1 of 66 test files at 600 ppi. In 65 of them no other plate changed. In the
last one, `bleed_skip_pagegroup.pdf`, 2.8 million pixels changed. Its page does not blend in CMYK, so rule 5.6 refuses it.

**Resolution.** The real label with 0.1 mm shrink. *Wrong* means more than 90 levels away from the planned shape:

| Resolution | Wrong pixels | Points | File, from 329 KB | Time |
|---|---|---|---|---|
| 600 ppi | 34 | 19,117 | 399 KB | 0.7 s |
| **1200 ppi** | **0** | 41,163 | 468 KB | 3.9 s |
| 2400 ppi | 0 | 63,270 | 551 KB | 12 s |

**White objects.** Five made pages. White text, a white box in CMYK and in RGB, and a white page background were all found.
A white object that overprints red was not reported, which is right: the red prints there.

**Not tested yet:** opening a file in Acrobat or a RIP, and a printed label. (The shrink measurement in the finished file,
bleed edges, white-without-shrink, white objects, and barcode boxes are now covered by automated tests and Ghostscript 8.64
at 150 ppi.)

## 7. Speed and memory

- Target: 10 seconds for a label of 200 x 150 mm, including the check.
- Work in strips that overlap by the shrink. A page of 400 x 400 mm has 357 million pixels at 1200 ppi, so do not keep
  distances for the whole page. Keep one bit for each pixel.
- The work runs in the background and can be cancelled.

## 8. Program structure

- `core/PlateShape.h/.cpp`: makes a shape from pixels, shrinks it, finds separate parts and turns it into a path. It knows
  nothing about PDF, so it can be tested alone. Trapping could use it later.
- `core/WhitePlate.h/.cpp`: `planWhitePlate` reads the page and returns the shape, the white objects and the lost parts.
  `writeWhitePlate` writes and checks the file. The preview and the file use the same plan.
- The window never makes a shape itself.

## 9. User interface

- **File > White plate...** opens a window with a preview, like step and repeat.
- Settings: label area and bleed, *Under the artwork* or *Whole label area*, inks, white objects, shrink, small parts,
  boxes, and the name of the ink.
- The preview shows the label on a grey checked background, and the white alone when asked. Parts without white are marked.
- The window always shows: how much of the area gets white, the number of parts without white, and the number of white
  objects.
- Settings are remembered, except the label area and the boxes.
- All fields can be reached with the keyboard and have a name for screen readers.

## 10. Errors

| Case | Message |
|---|---|
| White plate exists | This page already has a white plate ("White"). Start from the original label. |
| Page does not blend in CMYK | The white plate cannot be added: the page does not blend its colours in CMYK, so other plates would change. |
| Nothing to cover | No artwork was found in the label area for the chosen inks. |
| Small parts | 241 small parts get no white. They will look weak on clear material. |
| Barcode without a box | A barcode has no white box. A scanner needs white between the bars. |
| Area too large | The label area is too large. Make the white plate before step and repeat. |

## 11. Acceptance tests

| ID | Case | Expected |
|---|---|---|
| WP-01 | Red box, shrink 0.1 mm | White box 0.1 mm smaller on each side |
| WP-02 | Shrink 0 | The white has the size of the artwork |
| WP-03 | Circle and slanted edge | The same distance in every direction |
| WP-04 | Artwork that knocks out and artwork that overprints | Other plates unchanged, white complete |
| WP-05 | Tint, gradient and image | Solid white from 5% ink |
| WP-06 | Cut line in a technical ink | No white under the line |
| WP-07 | Ink switched off, alone and on top of another ink | No white; white |
| WP-08 | White text on red | White under the text, and no gap at its edge |
| WP-09 | White page background | Found, off at first |
| WP-10 | Thin line, narrower than twice the shrink | Reported; no white, or white without shrink, as chosen |
| WP-11 | Barcode with and without a box | White between the bars; warning |
| WP-12 | Artwork up to the edge of the bleed | No shrink there |
| WP-13 | Text and patches outside the label area | No white |
| WP-14 | Page that blends in RGB or gray | Refused |
| WP-15 | Page that already has the white plate, or an ink named White | Refused |
| WP-16 | Rotated page, moved CropBox and `UserUnit` | White in the right place |
| WP-17 | Page content that does not restore its graphics state | White in the right place |
| WP-18 | Type 3 fonts, forms, layers and patterns | Other plates unchanged |
| WP-19 | Preview against the file | The same shape |
| WP-20 | White plate, then step and repeat | White in every copy |
| WP-21 | Cancel, and an area that is too large | No file |

Mutation tests: white drawn first, overprint off, shrink half as large, white moved by 0.2 mm, small parts not reported,
and white objects ignored. A test must notice each one.

Compare the files of WP-04, WP-08 and WP-18 in Ghostscript too. Before the first real job, look at one file in the RIP's
separation preview.

## 12. Decisions for the owner

Stage 1 was approved on 2026-12-25 with the recommended answers to all six questions: ink name `White` (editable),
suggested shrink 0.1 mm, small parts get no white with a clear warning (with *white without shrink* as the other choice),
white objects get white except parts touching the edge of the label area (off at first), and no stage 2 features.

1. **Approve stage 1?** Yes.
2. **What does your RIP or press call the white ink?** Recommended: `White`, and you can change it.
3. **How much shrink?** Recommended: suggest 0.1 mm. Tell me if your press needs another value.
4. **What should happen to small parts?** Recommended: no white, with a clear warning.
5. **Should white objects get white?** Recommended: yes, except a background that touches the edge of the label.
6. **Do you also need white that is larger than the artwork?** Recommended: not in stage 1.
