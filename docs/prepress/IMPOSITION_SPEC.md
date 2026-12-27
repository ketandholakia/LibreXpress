# Imposition: specification

Date: 2026-12-26
Status: **stages 1 and 2 are approved and implemented. Stage 3 is not approved.** Section 9 lists what changed in stage 1
against the approved draft.

**Imposition places several pages on each sheet, in rows and columns, and writes the sheets as a new PDF.** Every page is
stored once and can be placed many times. Its artwork is not redrawn, flattened or converted.

The open PDF is never changed.

## 1. Sources

This specification is based on ISO 32000-2, the MuPDF 1.28.7 public headers, the existing LibreXpress code,
`STEP_REPEAT_SPEC.md`, `MARKS_DISTORTION_SPEC.md` and general prepress terms. Imposition is a common prepress operation,
and other products offer it. This document contains no code, internal names or screen designs from any other product, and
none may be used to implement it.

ISO 32000-2 clauses used: 7.8.3 (resource dictionaries), 8.10 (form XObjects), 8.11 (optional content), 11.4.7 (page
group) and 14.11.2 (page boundaries).

## 2. Terms

| Term | Meaning |
|---|---|
| Sheet | One page of the new PDF. |
| Cell | The place for one page on a sheet. All cells have the same size. |
| Gutter | The space between two neighbouring cells. |
| Margin | Space on all four sides of the sheet that stays free, except for bleed and crop marks. |
| Gripper | A strip at the bottom edge of the sheet in which nothing prints. It is added to the margin. |
| Leaf | One piece of paper after cutting, with a front and a back. In a booklet: half of a folded sheet. |
| Fold, spread | In a booklet two pages stand next to each other at a fold. Together they are a spread. |

## 3. What is reused

| Part | Use for imposition |
|---|---|
| `publishVerifiedPdf` | Writes to a temporary place, checks, and only then gives the file its name. |
| `core/LayoutPdf.h` | Internal helpers that step and repeat and imposition share: opening pages, resources of nested forms, what cannot be placed, resources and check of marks. They were moved out of `StepRepeat.cpp`. |
| `layoutMarksDrawing` | Draws the crop marks, like the marks of a step and repeat layout. |
| `PlateComparer` | Compares every placed page with the original. |

## 4. Scope

| Feature | Stage 1 | Stage 2 | Stage 3 |
|---|---|---|---|
| Different pages in rows and columns, on as many sheets as needed | Yes | Yes | Yes |
| Any order of pages; a page more than once | Yes | Yes | Yes |
| Gutters, margin, gripper, any sheet size | Yes | Yes | Yes |
| All pages turned by 0, 90, 180 or 270 degrees; every second row or column by another 180 | Yes | Yes | Yes |
| Pages scaled to their cell | Yes | Yes | Yes |
| Crop marks | Yes | Yes | Yes |
| Page order for saddle-stitched booklets, front and back | No | Yes | Yes |
| Work-and-turn and work-and-tumble | No | Yes | Yes |
| Register marks, colour bars and fold marks | No | No | Yes |
| Perfect binding, creep, press templates | No | No | No |

## 5. Rules of stage 1

### 5.1 Input

1. The pages come from the open PDF: all of them, or a list such as `1,3-5`. `5-1` counts down. The order of the list is
   the order on the sheets.
2. A page is placed at its TrimBox, or as the whole visible page if it has no usable TrimBox.
3. The cell is as wide as the widest page and as high as the highest one, or the user types its size. It is the size
   before rotation: at 90 and 270 degrees width and height change places.
4. Show every sheet before anything is written, from the same plan that writes the file.
5. Limits: 2,000 placed pages, 14,400 pt for each side of the sheet, and 20 pt for the shorter side of a placed page.

### 5.2 Layout

1. Pages go from left to right and from top to bottom. When a sheet is full, the next one begins. Cells that are left
   over on the last sheet stay empty.
2. The grid is in the middle of the sheet without its gripper.
3. The margin, or the crop marks if they need more, must fit around the grid. Otherwise refuse, and say how large the
   sheet must be.
4. A page stands in the middle of its cell. One that is larger is refused, or made smaller if the user chose that; say
   how small. Nothing is made larger unless the user chose to fit every page.
5. There is no default gripper. It has to come from the printer.

### 5.3 Bleed

A page is cut off at its trim plus the bleed, but never beyond the middle of the gutter or the edge of the free area. Pages
never overlap. Say how much bleed is left if there is not enough room. Imposition does not create bleed.

### 5.4 Crop marks

1. There is a mark for every cut line, at both ends, outside all pages. Where the gutter has at least 1 mm of room after
   the distance on both sides, there are marks in the gutter as well. If there is no room, say so; this is not an error.
2. The distance between cut line and mark is not less than the bleed. Refuse a smaller one.
3. With a gutter of 0 two pages share one cut line and one mark.
4. **Marks print in the inks of the pages on that sheet. Do not use `/Separation /All`** (`MARKS_DISTORTION_SPEC.md`): it
   also prints on plates that the job does not have.
5. A sheet on which nothing prints gets no marks.

### 5.5 The PDF

1. The content streams of each source page become one form XObject, as in `STEP_REPEAT_SPEC.md` 5.4. The new page has one
   `q ... re W n ... cm /P<page> Do Q` for each placed page, and then the crop marks.
2. The transparency group belongs on the sheet and not on the forms. If the pages of a sheet have different groups, all
   of them must blend in CMYK, and the first group is used. Many programs write a group only on pages with
   transparency, so this is common. The check in 5.7 finds a page that would print differently.
3. A nested form without resources gets those of its page. **If two pages lend the same form different resources, the
   second page is copied from a PDF of its own.** Otherwise it would print in the colours of the first one.
4. Prepare all pages before the first one is copied. A MuPDF graft map keeps the number of objects that the source had
   when the map was used first, and preparing can add objects.
5. Copy `OCProperties` and `OutputIntents`. Do not copy bookmarks, links, form fields, tags, attachments, scripts or
   document information.

### 5.6 When to refuse

Write nothing, and name the page, if a page

- is damaged, or the PDF needs a password;
- has an annotation or form field that prints in the placed area;
- contains a tiling pattern in the placed area, or a Type 3 font without resources of its own;
- has layers whose print visibility cannot be determined;
- has already been distorted for a flexo plate;
- blends in another colour space than CMYK, and crop marks are on or another page of the sheet has another group.

Also refuse if the PDF has unsaved changes in the window, or was changed on disk.

### 5.7 The check

Nothing is written if a check fails.

1. Read the new file back: number and size of the sheets, and every placed page at its place, size and rotation.
2. Compare the plates of every placed page and its bleed with the original at 300 ppi, with the reference and the second
   pixel grid of `STEP_REPEAT_SPEC.md` 5.6. For a scaled page the original is drawn at the same scale. **A difference counts
   if it is at the same place on seven pixel grids.** Rounding of small letters and thin lines is not: on a busy page two
   grids can have specks close to each other by chance.
3. Every crop mark prints in the planned inks and in no other. 0.1 mm at both ends is left out of the picture that is
   compared, because the bleed may touch the mark there. The drawn coordinates are compared for the whole mark.
4. Nothing else prints on the sheet (at 150 ppi).

## 6. Rules of stage 2

The rules of stage 1 also apply. Pages are placed in leaves: first it is decided which two pages share a leaf, then where
the leaf goes, and then where its back is.

### 6.1 Front and back

| Setting | How the paper is turned for its back | Pages of the new PDF |
|---|---|---|
| One side | It is not | One for each sheet |
| Turn | From left to right. The gripper stays at the same edge. | Front, back, front, back ... |
| Tumble | From top to bottom. The gripper changes to the other edge. | Front, back, front, back ... |
| Work-and-turn | As turn, but the same sheet prints on both sides | One for each sheet |
| Work-and-tumble | As tumble, but the same sheet prints on both sides | One for each sheet |

1. Row by row, pages 1 and 2 of the list share the first leaf, 3 and 4 the second. Leaves go from left to right and from
   top to bottom on the front.
2. The back of a leaf is exactly behind its front. With turn, column `c` of `n` is behind column `n - 1 - c`. With tumble,
   row `r` of `n` is behind row `n - 1 - r`.
3. **The back stands like its front:** the top edges of both pages are at the same edge of the leaf. If the front is turned
   by `a` degrees, the back is turned by `360 - a` with turn and by `540 - a` with tumble (modulo 360).
4. With work-and-turn the fronts are in the left half of the sheet and their backs in the right half; the number of columns
   must be even. With work-and-tumble the fronts are in the upper half; the number of rows must be even.
5. With tumble and work-and-tumble the gripper is kept free at the top edge too.
6. If the last leaf has no back, its back is blank. A back without pages is still a page of the new PDF, without marks, so
   that fronts and backs alternate.
7. Tell the user which edge a duplex printer must flip on.

### 6.2 Booklets, folded and stapled

1. The list is filled up with blank pages at the end to a multiple of 4, `N`. Say how many. There are `N / 4` spreads,
   each with a front and a back.
2. Spread `k`, from 0 at the outside, with page numbers from 1:
   - front: left `N - 2k`, right `2k + 1`;
   - back: left `2k + 2`, right `N - 2k - 1`.
3. `N = 4`: front `4 | 1`, back `2 | 3`. `N = 8`: `8 | 1`, `2 | 7`, then `6 | 3`, `4 | 5`.
4. Two neighbouring columns are a spread, so the number of columns must be even, and a multiple of 4 with work-and-turn.
   Several spreads on one sheet follow each other from left to right and from top to bottom.
5. There is no gutter and no bleed at a fold, and **no crop mark: a fold must not be cut.** The preview shows the fold.
   Fold marks are part of stage 3.
6. Pages stand at the fold, and not in the middle of the cell, if they are smaller than it.
7. A booklet is printed on both sides. Its pages cannot be rotated, but every second row can be upside down. The spread is
   then turned as a whole.
8. The binding edge is on the left. Creep is not compensated: with many sheets the inner pages stick out after folding.

## 7. Tests

`imposition_test` has the parts `lists`, `planning`, `sides`, `artwork`, `backs`, `kinds`, `safety`, `damaged`, `speed`, `touching` and `busy`,
which can run at the same time. `sides` turns the paper by calculation and compares the corners of each front with its back,
and folds and reads booklets of 1 to 33 pages. Eleven builds with one deliberate mistake each pass only if the named test notices it. `imposition_ui_test`
covers the window.

32 pages of A5 with text on 8 sheets of SRA3 take about 11 s, nearly all of it for the check.

**Not tested yet:** opening the sheets in Acrobat or a RIP, and printing, turning and folding them.

## 8. Open decisions

1. Stage 3 needs approval.
2. Creep, and booklets that are bound on the right, if they are needed.
3. A default gripper and margin, if one press is used for most work.

## 9. Changes against the approved draft

| Draft | Stage 1 | Reason |
|---|---|---|
| Crop marks in the registration colour | In the inks of the pages | `MARKS_DISTORTION_SPEC.md` forbids `/Separation /All` |
| Refuse if crop marks do not fit in the gutter | Marks at the outside only, with a note | A gutter of 0 is usual |
| Refuse pages with different transparency groups | Accept them if all blend in CMYK | Otherwise most mixed documents would be refused |
| Leave out annotations and say so | Refuse annotations that print | They would be missing in print, as in step and repeat |
| Each cell turned by itself | One rotation, and every second row or column by 180 degrees | Covers head to head; single cells can follow if needed |
