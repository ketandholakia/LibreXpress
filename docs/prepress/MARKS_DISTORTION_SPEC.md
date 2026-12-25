# Marks and distortion for step and repeat: specification

Date: 2026-12-25
Status: **stage 1 is approved and implemented. Stage 2 is not approved.** Section 12 lists the decisions.

**Marks** are register marks, ink names and ink patches in the side margins of a layout. **Distortion** makes a layout
shorter in the direction in which the web runs, so that it prints at the right length from a flexo plate.

Both are extra settings in **File > Step and repeat**. They are off by default, and a layout without them stays exactly as
it is today. This document adds to `STEP_REPEAT_SPEC.md`, whose rules stay valid, and replaces its stage 3.

## 1. Sources

This specification is based on ISO 32000-2, the MuPDF 1.28.7 source and headers, the existing LibreXpress code and the
measurements in section 6. Marks and distortion are common prepress work, and other products offer them. This document
contains no code, internal names or screen designs from any other product, and none may be used to implement it.

ISO 32000-2 clauses used: 8.3.4 (transformation matrices), 8.6.6.4 (Separation colour spaces), 8.6.7 (overprint),
11.3.4 (blending colour space), 14.5 (page-piece dictionaries) and 14.11.2 (page boundaries).

The distortion formula in 5.5 is common trade knowledge. Public press and workflow help pages give the same one, with
different examples. Plate makers also give K for each plate, and that value comes before the calculation.

## 2. Terms

| Term | Meaning |
|---|---|
| Printed size | The size on the finished print. All settings are in printed sizes. |
| Plate size | The size in the PDF after distortion. |
| Repeat (R) | The printed length of one turn of the cylinder, as in step and repeat. |
| K | The length that a plate gains when it is bent around the cylinder. It depends on the plate, not on the repeat. |
| Factor | Plate size divided by printed size, for example 0.9799. |
| Job ink | An ink that prints in the label area or its bleed. |

## 3. What exists today

| Part | Use here |
|---|---|
| `planStepRepeat` | Calculates the layout. Add the marks and the factor, so that the preview and the file cannot disagree. |
| `writeStepRepeat` | Writes and checks the file. Extend it; do not write a second program part that does the same. |
| `extractRegionKeepingPage` | Draws parts of a page. It needs a second scale for the height (section 8). |
| `isDielineSpot` | Tells which inks the preflight profile lists as technical. Use it for the suggestion in 5.2. |

Step and repeat now refuses anything that prints outside the labels. That check must stay, with the planned marks as the
only exception.

## 4. Scope

| Feature | Stage 1 | Stage 2 |
|---|---|---|
| Distortion from a percentage, from K, or from the plate thickness | Yes | Yes |
| Register marks in the side margins | Yes | Yes |
| Ink names, each printed in its own ink | Yes | Yes |
| Ink patches: solid and tints | Yes | Yes |
| One line of text, for example a job number | Yes | Yes |
| Eye mark for the sensor of a slitter or label applicator | No | Yes |
| Saved sets of marks, and a list of cylinders and plates | No | Yes |
| The user's own mark from a PDF | No | Yes |
| Marks between the labels | No | No |
| Correction of dot gain, or of the distortion of a shrink sleeve | No | No |

## 5. Rules

### 5.1 Where marks go

1. Marks go only in the side margins, never between labels.
2. A mark keeps 1 mm distance from the bleed of the labels, from the page edge and from other marks.
3. If the margin is too narrow, refuse and say how wide it must be. Do not make the margin wider or a mark smaller without
   asking.
4. No mark crosses the start or the end of the repeat. A roll has no edge there.
5. Marks are drawn after the labels and outside the label form. They are never turned with the labels.

### 5.2 Which inks marks use

**Marks are drawn in the job inks only. Do not use the special colour space `/Separation /All`.** It also prints on plates
that the job does not use: a label in black and two spot inks would get marks in cyan, magenta and yellow, and the RIP
would make three more plates.

1. Find the job inks from the plates of the label area with its bleed. An ink that prints only outside the label, for
   example in the text of a job sheet, gets no marks.
2. The user can switch each ink off. Suggest technical inks (cut line, varnish guide) as off.
3. Draw a mark that belongs to several inks once for each ink, with overprint on. Draw the process inks first in one
   `DeviceCMYK` step, and then each spot ink with the colour space object that the label itself uses. If the label has the
   ink only as a part of a `DeviceN` space, write a new `Separation` space with the ink's name.
4. **Refuse marks if the page has a transparency group with a blending colour space other than CMYK.** The process inks of
   the marks are then lost in MuPDF (section 6). Distortion is still allowed.

### 5.3 The marks

| Mark | Drawn as | Setting | Suggested |
|---|---|---|---|
| Register mark | A circle and a cross, in all chosen inks | Size, line width, 1 or 2 on each side | 5 mm, 0.1 mm, 1 |
| Ink name | The ink's name in its own ink | Height of the letters | 2 mm |
| Ink patch | Squares in one ink: 100% and chosen tints | Size, tints | 4 mm, 100 and 50% |
| Text line | One line in one chosen ink | Text, ink | Empty; darkest process ink |

1. One register mark on each side is in the middle of the repeat. With two, they are at a quarter and at three quarters.
2. Patches and names form one column in the right margin, in the order of the plates. Text runs along the web.
3. If a column is longer than the repeat, continue it in the left margin. If that is also full, refuse and give the
   length that is missing. The name and the patches of an ink stay together when there is room for that.
4. Text is drawn as outlines, so that the file needs no font. Refuse a letter that the font does not have, and name it. An
   ink name with such a letter gets a number from its place in the list, and the window says so.
5. The text line is empty at first. LibreXpress does not put a file name, a customer or a date there by itself.

### 5.4 Distortion: the layout

1. Distortion changes the direction around the cylinder only. In the PDF that is the height of the page.
2. It applies to the whole page, with labels, gaps and marks. The plate stretches everywhere, so a register mark that is
   round on the print is flat in the PDF.
3. The page content becomes `q 1 0 0 f 0 0 cm ... Q`, where `f` is the factor. The heights of `MediaBox` and `TrimBox`
   are multiplied by the same factor. Nothing inside the labels is changed.
4. All settings and messages use printed sizes. The window shows both: *Printed repeat 300.00 mm, in the PDF 293.97 mm*.
5. Add the factor to the suggested file name: `<name>_2x3_d97.99.pdf`.

### 5.5 Distortion: the factor

The user chooses one of three ways:

| Way | Input | Factor |
|---|---|---|
| Percentage | p | 1 - p / 100 |
| K | K in mm | 1 - K / R |
| Plate | Plate thickness t and thickness b of its base film, in mm | 1 - 2 x pi x (t - b) / R |

1. Example: a plate of 1.14 mm on a base of 0.18 mm gives K = 6.03 mm. With a repeat of 300 mm the layout becomes 2.01%
   shorter, and the factor is 0.9799.
2. Show the calculated K, percentage and factor whichever way is chosen, so that they can be compared with the print
   shop's own table.
3. **Suggest no value.** A wrong factor spoils a set of plates. The field is empty until the user types one, and
   **Create PDF** is not available while it is empty.
4. The factor must be from 0.85 up to, but not including, 1. Keep all its digits in the PDF, and show 4 decimals.
5. The mounting tape is not part of the formula: it does not stretch the plate's surface.

### 5.6 No distortion twice

Distorting a layout twice gives useless plates, and it is easy to do.

1. Write the factor into the page's `PieceInfo` under a name of LibreXpress.
2. If the open page already has such an entry, refuse distortion, and warn before step and repeat without distortion.
3. Show in the window: *Do not also switch on distortion in the RIP.*
4. A PDF that another program has distorted cannot be recognised. Say so in the guide.

### 5.7 The check

Check the finished file before it gets its name. Nothing is written if a check fails.

1. Every copy is compared with the original label at 300 ppi, as today. **Draw the distorted page with its height scale
   divided by the factor.** The stretch then cancels out, and the picture must be the same as without distortion. The rule
   and the limit of 2 levels do not change.
2. Read the page back. The factor, the page boxes, every label and every mark must be exactly as planned.
3. Every mark must print in each of its inks, at the planned strength, and in no other ink.
4. Nothing else may print outside the labels and their bleed.
5. An ink that is not a job ink must stay empty in the marks.

## 6. What was measured

Measured on 2026-12-25 with a prototype. The inputs were 36 finished step and repeat layouts from the tests and from one
real label: all rotations, spot inks, overprint, blend modes, gradients, images, layers and Type 3 fonts. The factors were
0.9, 0.97123 and 0.985.

| Case | MuPDF, 300 ppi | Ghostscript 8.64, 150 ppi |
|---|---|---|
| 36 distorted layouts, drawn with the height scale divided by the factor | No difference with the app's rule | No difference |
| The same without dividing the scale | 45,781 samples differ in one layout | - |
| Factor wrong by 0.0005 | 93,416 samples differ in one part | - |

In 10 layouts single samples at edges differ by up to 25 levels, which the app's rule for neighbouring pixels allows. The
MuPDF comparison covered up to 2200 x 2200 pixels of each layout.

| Marks in black and two spot inks | MuPDF | Ghostscript |
|---|---|---|
| `/Separation /All` | Every plate, also C, M and Y | Every plate, also C, M and Y |
| Each ink with overprint (5.2) | Only the three inks | Only the three inks |
| Both ways on a page that blends in `DeviceRGB` | **Process inks missing**, and with overprint also a spot ink | All inks |

**With the finished stage 1:**

- 16 layouts of `layout_marks_test`, with and without marks, have no differing sample in Ghostscript 8.64 at 150 ppi after
  the app's rule. Marks, also those with text outlines, are only on the plates of the chosen inks.
- Layouts of the real label without marks and distortion are byte for byte the same as before, in all four rotations.
- The real label passes in five layouts with marks, four of them distorted. 100 labels with 3 inks take 7 seconds.
- Seven planted mistakes in the code, among them unchecked marks, a wrong ink and a mark at the join of two repeats, are
  each noticed by a test.

**Not tested yet:** opening a file in Acrobat or a RIP, and a printed plate.

## 7. Speed and memory

- Distortion adds one line to the page and no extra comparison.
- The marks add a few small regions to the check.
- The target of 20 seconds for 100 dense copies stays.

## 8. Program structure

- `StepRepeatOptions` gets `double heightFactor = 1` and a list of mark settings. `StepRepeatPlan` gets the finished marks:
  kind, rectangle, inks and tint.
- A small function calculates the factor from K or from the plate, without a PDF, so that it can be tested alone.
- The marks go into a new file `core/LayoutMarks.cpp`, which knows nothing about labels.
- `extractRegionKeepingPage` gets a scale for the height. `extractRegion` and all other callers stay as they are.

## 9. User interface

- Two new groups in the window, **Marks** and **Distortion**, each with a check box that is off at first.
- The preview shows the marks in their inks and always shows the **printed** proportions.
- In the **Distortion** group: factor, percentage, K, printed size and size in the PDF. Problems with marks or distortion
  are shown in their own group.
- Settings are remembered as today, except the text line. **Distortion is always off when the window opens.** The last
  way and value are filled in when it is switched on, and the user sees them before creating the file.
- All fields can be reached with the keyboard and have a name for screen readers.

## 10. Errors

| Case | Message |
|---|---|
| Margin too narrow | The marks need a side margin of at least 8.5 mm. |
| Factor missing or not allowed | Type the distortion. It must be more than 0% and at most 15%. |
| Page is already distorted | This layout is already distorted (97.99%). Start from the original label. |
| Page blends in RGB or gray | Marks cannot be added: the page does not blend its colours in CMYK, so they could be lost on some plates. |
| Letter missing | The text contains a letter that cannot be drawn: "...". |

## 11. Acceptance tests

| ID | Case | Expected |
|---|---|---|
| MD-01 | No marks, no distortion | The same file content as before |
| MD-02 | Factor from percentage, K and plate, with the example in 5.5 | The same factor three times |
| MD-03 | Factor 1, below 0.85, empty or not a number | Refused |
| MD-04 | Distorted layout, all four rotations | Every copy like the label; height is repeat x factor |
| MD-05 | Distorted layout with overprint, blending, images, gradients, Type 3 and layers | Every copy like the label |
| MD-06 | Factor in the file changed by 0.0005 | The check refuses it |
| MD-07 | Distort a layout that is already distorted | Refused |
| MD-08 | Marks for a job in black and two spot inks | On these three plates; cyan, magenta and yellow empty |
| MD-09 | An ink that prints only outside the label | No name, patch or register mark |
| MD-10 | Technical ink | Suggested as off; no mark when off |
| MD-11 | Margin exactly wide enough, and 0.1 mm less | Allowed; refused with the width that is needed |
| MD-12 | Patches of 12 inks on a short repeat | Continue in the left margin; refused if that is full |
| MD-13 | Register mark with distortion | Round when the height is divided by the factor |
| MD-14 | Two layouts one after the other | No mark is cut at the join |
| MD-15 | Page that blends in RGB | Marks refused; distortion allowed |
| MD-16 | Ink name with a letter that is missing | Numbered, with a message |
| MD-17 | Preview against the file | Marks at the same places |
| MD-18 | Open the window again after distortion | Distortion is off |

Mutation tests: a mark moved by 0.5 mm, a mark in the wrong ink, a missing ink, an extra object in the margin, and page
boxes that are not distorted. The check must refuse each one.

Compare the files of MD-04, MD-05 and MD-08 in Ghostscript too. Before the first use for real plates, measure one printed
repeat with a ruler or in the RIP.

## 12. Decisions for the owner

**Decided on 2026-12-25:** stage 1 with both marks and distortion, and the recommended answers to questions 3 to 6. A
layout has not been checked in the RIP yet, and question 2 is still open: distortion is off until it is switched on.

1. **Approve stage 1?** Recommended: yes, after one layout without marks has been checked in the RIP.
2. **Does your RIP or plate maker already add distortion?** If it does, leave distortion out and build only the marks. Two
   programs must never both do it.
3. **How do you get the distortion?** Recommended: offer all three ways in 5.5. If you always use one, only that one is
   needed.
4. **Which marks, and where?** Recommended: register marks on both sides, names and patches on the right. Tell me if your
   press or your mounting device needs a certain size or place.
5. **Do marks go only on the job's own plates?** Recommended: yes. Otherwise unused process plates are made.
6. **Is an eye mark needed in stage 1?** Recommended: no. Its size, ink and side depend on the machine, so it needs those
   figures first.
