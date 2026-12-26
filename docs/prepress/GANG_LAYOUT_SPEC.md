# Gang labels: specification

Date: 2026-12-26
Status: **approved and implemented. Layouts have not yet been opened in a RIP or printed.**

**Gang labels puts labels of different sizes, each with an ordered quantity, on one roll repeat or sheet, says how often
to print it, and writes the layout as a new PDF.** Every label is stored once and placed many times. Its artwork is not
redrawn, flattened or converted.

The open PDF is never changed.

## 1. Sources

This specification is based on ISO 32000-2, the MuPDF 1.28.7 public headers, the existing LibreXpress code,
`STEP_REPEAT_SPEC.md`, and publicly described rectangle packing methods (shelf packing and maximal rectangles). It
contains no code, internal names or screen designs from any other product, and none may be used to implement it.

## 2. Terms

| Term | Meaning |
|---|---|
| Media | A roll (web width and repeat) or a sheet (width and height). |
| Layout | One page of the new PDF: one set of plates. |
| Impressions | How often the layout is printed: turns of the cylinder, or sheets. |
| Copy | One placed label. |
| Lane | On a roll: a strip along the web that holds one label over the whole repeat. |
| Shelf | On a sheet: a strip across it, between two cuts that run from edge to edge. |
| Overrun | Labels printed beyond the ordered quantity. |

## 3. Input

1. 1 to 24 labels. Each has a file, a page, a label area (as `STEP_REPEAT_SPEC.md` 5.1), a quantity of 1 to
   1,000,000,000, a rotation of 0, 90, 180 or 270 degrees, and whether it may be turned by another 90 degrees.
2. One or more allowed media sizes.
3. Least gaps across and around, side margin, bleed. For sheets also a margin at the top and bottom, and a gripper at
   the bottom edge.
4. How the labels are cut:

| Cutting | Media |
|---|---|
| Slit lanes | Roll |
| Guillotine | Sheet |
| Free positions (laser or plotter) | Roll or sheet |

## 4. Rules of the layout

1. Impressions = the largest of `ceil(quantity / copies)` over all labels. Material = impressions x media area.
2. **The least material wins.** Of equal material, the least overrun, then the fewest copies.
3. Every label is placed at least once. If that is impossible, refuse, and name the labels that do not fit even alone.
   A job is never split over several layouts.
4. Labels are never scaled. At most 2,000 copies, and 14,400 pt for each side.
5. Two copies are at least the gap apart, across or around.
6. **Roll:** the page height is the repeat. Half a gap stays free at its start and at its end, so that the join between
   two turns is like any other gap.
7. **Sheet:** nothing prints in the gripper.

## 5. Bleed

A copy is cut off at its label area plus the bleed, but never beyond the middle of the gap to a neighbour, never beyond
the side margin or the margin of the sheet, and never into the gripper. Cut areas never overlap. Say when a label has
less bleed than asked for.

## 6. Methods

The result is the same for the same input. Planning can be cancelled.

### 6.1 Slit lanes

- A lane has `floor(repeat / (label height + gap))` copies. The gap is stretched so that they fill the repeat.
- For a number of impressions, the lanes that each label needs follow. Width falls as impressions rise, so a binary
  search gives the smallest number. For a label that may turn, both directions are tried.
- **This is the optimum**, for material and for overrun.

### 6.2 Guillotine

- Shelves are cut edge to edge. Each shelf has columns, and a column holds one label, stacked.
- Several orders, directions and shelf heights are tried, from the fewest impressions that the area allows upwards.
  The first that fits is used.
- This is a good layout, **not a proven optimum**. Call it "best found".

### 6.3 Free positions

- Maximal rectangles, with several orders and rules.
- The result of 6.1 (roll) or 6.2 (sheet) is kept if nothing better is found, so free positions are never worse.
- This is "best found" as well.

Every plan is checked again by a separate function before it is used: inside the printable area, gaps kept, cut areas
apart, quantities met, and cuttable in the chosen way.

## 7. The PDF

- One form for each label (`/L1`, `/L2`, ...), as `STEP_REPEAT_SPEC.md` 5.4 and 13.1.
- The rules for several labels apply: layers only in the first file, blending in CMYK only, the output intent of the
  first file, warnings for ink names and alternate colours, no changed source file.
- Refuse tiling patterns, printing annotations, and labels that are already distorted.
- The page gets the step and repeat mark, so that trapping and white plate refuse it.
- Marks are in the side margins (`MARKS_DISTORTION_SPEC.md`). With guillotine cutting there are also crop marks for the
  cuts, where there is room.
- Distortion is for rolls only.

## 8. The check

Nothing is written if a check fails: the structure of the page, every copy against its own label at 300 ppi, the marks,
and nothing printed elsewhere (`STEP_REPEAT_SPEC.md` 5.6).

## 9. Window

**File > Gang labels...**: a table of labels and quantities, the media, the cutting and distances, a preview, and for
each label the copies, the printed number and the overrun. The impressions are shown again after writing.

## 10. Tests

| ID | Case | Expected |
|---|---|---|
| GL-01 | Lane jobs calculated by hand | The same lanes, rows and impressions |
| GL-02 | Small random lane jobs against trying every combination | The same impressions and copies |
| GL-03 | Several media sizes | The one with the least material |
| GL-04 | Roll: the join of two turns | Not less than the gap |
| GL-05 | A label too large; labels that fit only alone | Refused, with the labels named |
| GL-06 | Bleed with large and small gaps, margin and gripper | Never over the middle of a gap or into the gripper |
| GL-07 | Guillotine jobs | Every plan can be cut edge to edge |
| GL-08 | Free positions against lanes and guillotine | Never more material |
| GL-09 | Random jobs in all three ways | Every plan passes the separate check |
| GL-10 | The same input twice; cancel | The same plan; no plan |
| GL-11 | 24 labels | Planned in under 2 s |
| GL-12 | Damaged plans: a copy moved, left out, turned, or quantities not met | Refused by the separate check |


| ID | Case | Expected |
|---|---|---|
| GL-20 | Three labels with different sizes and inks, turned and not, in all three ways | Written, and every copy prints like its label |
| GL-21 | The same with marks | Written and checked |
| GL-22 | Guillotine crop marks on and off | Present or absent |
| GL-23 | Distortion on a roll | The page records the factor |
| GL-24 | A distorted layout used as a label | Refused |
| GL-25 | Layers in a later file, RGB blending, a tiling pattern, a changed file, output = a source, area off the page, cancel | Refused, and no file |

Damaged layouts (labels swapped, one left out or moved 0.5 pt, something added, an ink missing or changed) must be
refused by the check. The window has its own test (`gang_layout_ui_test`).

## 11. Not included

Nesting of shapes, several layouts for one job, moving labels by hand, saved layouts and cylinder lists, make-ready
waste, several artworks in one lane, and a separate cutter file.
