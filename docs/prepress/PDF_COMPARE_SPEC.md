# Compare two PDFs plate by plate: specification

Date: 2026-12-24
Status: **stage 1 is approved and implemented. Stages 2 and 3 are not approved.** Section 12 lists the decisions.

**Compare shows what would print differently between the open PDF and a reference PDF, ink by ink.** Examples: check a
customer's revision against the approved file, or check a saved ink merge against the original.

It only reads the two PDFs. It never writes to either of them.

## 1. Sources

This specification is based on ISO 32000-2, the MuPDF 1.28.7 public headers, the existing LibreXpress code and the
measurements in section 6. Comparing two versions of a job is a common prepress operation, and other products offer it.
This document contains no code, internal names or screen designs from any other product, and none may be used to
implement it.

## 2. Terms

| Term | Meaning |
|---|---|
| Current | The PDF open in the window, as saved on disk. |
| Reference | The PDF it is compared with. |
| Plate | One ink of one page, 8 bits per pixel: 0 is no ink, 255 is solid (`InkPlane`). |
| Level | One step of a plate, 1/255 or about 0.4% ink. |
| Area | A rectangle around neighbouring pixels that differ. |

## 3. What exists today

| Part | Use for Compare |
|---|---|
| `PdfSeparationEngine::extractRegion` | Renders every ink of part of a page. Usable, with the limits in 5.2. |
| `measurePageProcessTac` | Already measures a page in tiles on one pixel grid. Same tiling approach. |
| `comparePlates` | **Not usable as it is.** It refuses pages with different inks, matches plates by position, and returns one percentage without a position. Do not change it: text to outlines and spot mapping rely on it. |
| `compareMergedPlates` | Only for checking an ink merge. Not usable. |
| `PageView::setOverlays` | Draws labelled rectangles on the page. |
| `knownBackup` | Finds the `_original.pdf` that belongs to a file saved in place. |

## 4. Scope

| Feature | Stage 1 | Stage 2 | Stage 3 |
|---|---|---|---|
| Compare the current page or all pages | Yes | Yes | Yes |
| List added, removed and changed inks for each page | Yes | Yes | Yes |
| Mark the areas on the page and step through them | Yes | Yes | Yes |
| Switch the page between current and reference | Yes | Yes | Yes |
| Pages whose artwork or page box has moved | Not compared, or reported as different | Align by TrimBox or by a measured shift | Yes |
| Page 1 of one file against page 3 of the other | No | Yes | Yes |
| Compare the unsaved **After** view | No | Yes | Yes |
| Save the result as an HTML or CSV report | No | No | Yes |

Out of scope:

- finding edits that print the same, such as other fonts with the same shapes, metadata or a different object order;
- comparing text as text, or reading barcodes;
- comparing with an image, a TIFF or a scan;
- changing either PDF, for example copying artwork from one to the other.

## 5. Rules

### 5.1 Pages

1. Compare page 1 with page 1, page 2 with page 2, and so on.
2. If the page counts differ, compare the pages both files have and list the others as added or removed. Say that an
   inserted page makes every later page look different.
3. Page size is the visible page after `Rotate` and `UserUnit`. If width or height differs by more than 0.1 pt, do not
   compare that page. Report both sizes. **Never scale one page to fit the other.**
4. Different Trim, Bleed or Art boxes do not stop the comparison. List them as a note.

### 5.2 Rendering

1. Render both pages with `RenderUsage::Print`, at the same resolution and on the same pixel grid.
2. Default resolution: 300 ppi.
3. Work in tiles of at most 2048 x 2048 pixels. `extractRegion` limits each side to 4096 pixels **by changing the scale
   without an error**, and also enlarges anything below 64 pixels. A tile must therefore start and end on whole pixels
   and never be smaller than 64 pixels. Check the returned size, and stop with an error if it is not the requested one.
4. Read one extra pixel around each tile, so that 5.4 gives the same answer at a tile edge as anywhere else.
5. At most 400 million pixels per page, as in `kTacMaxPagePixels`. Above that, lower the resolution and say so in the
   result.
6. Pass `cacheForSampling = false`, so that the ink values under the cursor keep working.
7. Raise the resolution of a page that would be smaller than 64 pixels.
8. When the sizes differ by less than the 0.1 pt in 5.1, use the smaller page for both. Keep the scale off values that put
   a page edge on half a pixel: the two files could then be rounded to different sizes.

### 5.3 Inks

1. Match process inks by kind and spot inks by exact, case-sensitive name. Never match by position.
2. An ink that one file does not have counts as an empty plate.
3. Report an ink as **removed** or **added** when it has ink in one file and none in the other.
4. An ink that is defined in only one of the files and prints nothing is a note, not a difference.
5. An ink with the same plate but another preview colour is a note, not a difference.
6. Ink names are cut to 95 bytes by the engine. If two inks on a page then have the same name, do not compare the page.

### 5.4 When a pixel is different

Anti-aliased edges change slightly when artwork is written again, so a plain subtraction reports noise. For one plate,
with `c` the current and `r` the reference value at a pixel, and `L` the allowed difference in levels:

```
different =  |c − r| > L
             and not ( c is within L of the range of r in the 3 x 3 pixels around it
                       and r is within L of the range of c in the 3 x 3 pixels around it )
```

Both directions are needed. With only one of them, a thin line that was added or removed can be missed.

Default `L` = 2 levels. The user can choose a higher value; see decision 2.

### 5.5 Areas

1. Divide the page into cells of 16 x 16 pixels. A cell is marked when any plate has a different pixel in it.
2. Join marked cells that touch, including at the corners. The area is the rectangle around the pixels, not the cells.
3. For each area keep the inks that differ and the largest difference for each ink.
4. Keep at most 1,000 areas per page. Above that, report the page as different with "more areas not listed".

### 5.6 Result

Every page has one of three results:

| Result | Meaning |
|---|---|
| Different | At least one area, or an added or removed ink. |
| No differences found | Every tile and every ink was compared. Always shown with the resolution and allowed difference. |
| Not compared | With the reason: size, render error, hidden-layer problem, too many inks, cancelled. |

- **Never call two files "identical".** The comparison cannot prove that; see 6.
- One page that was not compared makes the whole result incomplete. Never show it as "No differences found".
- Call `detectUnsupportedVisibility` for both files. If print visibility cannot be determined, the page is not compared.
- Any MuPDF error during a render makes the page "Not compared". Do not compare a partly drawn page. MuPDF repairs some
  damaged data with only a warning; that is not noticed.

## 6. What it can and cannot find

Measured on 2026-12-24 with a prototype of 5.4 on small test pages, using the shipped engine and `L` = 2.

| Change | 150 ppi | 300 ppi | 600 ppi |
|---|---|---|---|
| Inks in another order, or an unused ink added | No false difference | No false difference | No false difference |
| One digit changed in 4 pt text | Found | Found | Found |
| One letter changed in 6 pt text | Found | Found | Found |
| 0.1 pt hairline removed | Found | Found | Found |
| 0.1 pt hairline changed to 0.15 pt | Found | Found | Found |
| Black square of 0.3 x 0.3 pt (0.1 mm) added | Found | Found | Found |
| Tint 50% to 51% | Found | Found | Found |
| Object moved 0.1 pt (0.035 mm) | Not found | Not found | Not found |
| Object moved 0.25 pt (0.09 mm) | Not found | Found | Found |
| Whole page moved 0.1 pt | Some false areas | Some false areas | Some false areas |
| Whole page moved 0.25 pt | Some false areas | Many areas | Many areas |
| Whole page moved 0.5 pt | Many areas | Many areas | Many areas |

What follows from this:

- **300 ppi is the default** because 150 ppi misses a movement of 0.25 pt.
- **A 1% tint change is borderline.** It is 2.55 levels, so rounding makes it 2 or 3, and only 3 is above `L`. A change
  of 1.5% or more is always 3 levels or more in a flat area.
- With `L` = 8, the changes from 50% to 51% and 52% were not found. The change to 55% was.
- **A moved page is not useful to compare in stage 1.** The areas are real differences, but they hide the change the
  user is looking for. That is why alignment is stage 2.
- Detail that is one pixel wide everywhere, such as a fine pattern or a noisy image, has a wide 3 x 3 range. Small
  changes inside it can be missed.

On a real label job (one page, 201 x 140 mm) with one spot ink merged into another, it reported one ink removed, one ink
changed, two areas, and no difference on the four process plates.

**Colour conversion.** RGB and Lab artwork is converted to CMYK through each PDF's own output intent. If the output
intents differ, that artwork can differ on the process plates although nobody edited it. Show this as a note above the
result.

## 7. Speed and memory

Prototype measurements for one page, both files rendered at the same time:

| Page | Resolution | Render | Compare |
|---|---|---|---|
| The label job above, 6 inks | 300 ppi | 0.10 s | 0.05 s |
| Dense A4 page | 300 ppi | 0.18 s | 0.12 s |
| 4096 x 4096 pixels of a large sheet | – | 0.34 s | 0.24 s |

- Target: the current page of an A4 job in under 1 second, and 100 dense A4 pages in under 1 minute, on the owner's PC.
- Measured with stage 1: 100 dense A4 pages in 43 s, and one sheet of 2900 x 2100 pt (about 1 x 0.7 m) at 300 ppi in 6 s.
  MuPDF reads the whole page again for each tile, but a display list per page was not needed.
- Hold one tile of each file in memory. With 12 inks, two tiles of 2048 x 2048 are about 100 MB.
- All work runs in the background with progress and **Cancel**. The window stays usable.

## 8. Program structure

- New files `core/PdfCompare.h` and `core/PdfCompare.cpp`, Qt-free.
- The pixel rule is a class of its own, `PlateComparer`, that takes `PageSeparation` values, so it can be tested without a
  PDF.
- The window side is in `app/MainWindowCompare.cpp`, the panel in `app/ui/panels/ComparePanel.*`, and the canvas that shows
  the reference in `app/CompareReferenceView.*`. That canvas lies over the window's own and follows its position and zoom,
  so the open PDF, its selection and its pending changes are not touched.
- Open both files in engines of their own. Do not use the window's engine, so that viewing never waits for a comparison.
- Take a `FileStat` of both files before the work and check it afterwards with `replacementSourceMatches`. If either
  file changed, discard the result and say so.

```cpp
struct PdfCompareOptions {
    double ppi = 300;
    int allowedLevels = 2;
    int pageIndex = -1;                  // -1 = all pages
};
struct PlateChange {
    std::string ink;
    int largestLevels = 0;
};
struct CompareArea {
    float x0Pt = 0, y0Pt = 0, x1Pt = 0, y1Pt = 0;   // from the top-left of the visible page
    std::vector<PlateChange> inks;
};
struct PageCompareResult {
    enum class State { NoDifferenceFound, Different, NotCompared };
    State state = State::NotCompared;
    int pageIndex = 0;
    double ppi = 0;                      // the resolution really used
    std::string reason;                  // NotCompared only
    bool onlyInCurrent = false, onlyInReference = false;   // the other file has no such page
    std::vector<std::string> addedInks, removedInks, notes;
    std::vector<PlateChange> changedInks;
    std::vector<CompareArea> areas;
    bool moreAreas = false;
};
struct PdfCompareReport {
    std::vector<PageCompareResult> pages;
    std::vector<std::string> notes;      // about the files
    int currentPageCount = 0, referencePageCount = 0, allowedLevels = 0;
    bool cancelled = false;
    pexport::FileStat currentStat, referenceStat;
};
bool comparePdfs(const std::string& current, const std::string& reference, const PdfCompareOptions&,
                 PdfCompareReport*, std::string* error, const CancellationToken& = {},
                 const std::function<void(double)>& progress = {});
```

## 9. User interface

- **View > Compare with another PDF…** asks for the reference. If the open file has a known `_original.pdf`, offer that
  first. Also offer the PDFs that are open in other windows.
- A **Compare** panel, docked like the others, shows:
  - the reference's name and folder;
  - a summary, for example *"2 of 8 pages differ. Brand Red was removed from page 1."* It names the pages because the
    others may still use the ink;
  - the pages, and for each page its added, removed and changed inks and its areas, with the position in mm from the left
    and top;
  - notes, and pages that were not compared, with the reason.
- Selecting an area shows it on the page. **Previous** and **Next** step through all areas.
- Areas are drawn as outlines in one fixed colour that is not used by another overlay. The panel also says it in text, so
  nothing depends on colour alone.
- **Show reference** switches the canvas to the reference at the same position and zoom. A label on the canvas says
  which file is shown. The shortcut is Ctrl+Shift+B.
- While the reference is shown, selecting, replacing colours, merging and saving are off.
- The result always says: *"Unsaved changes are not included."*
- Close the comparison when another PDF is opened in the window. After a save, mark the result as out of date and offer
  **Compare again**. Before a file is replaced by a save, every window lets go of it.
- All controls work from the keyboard and have accessible names.

## 10. Errors

| Situation | Behaviour |
|---|---|
| The reference is the open file itself | Refuse. |
| The reference needs a password, is damaged or is not a PDF | Refuse, with the reason. |
| The reference had to be repaired to open | Compare, with a note. |
| No page has the same size in both files | Show both sizes; nothing is compared. |
| Not enough memory for a tile | The page is "Not compared". The app keeps running. |
| Cancelled | Keep the finished pages and label the result as partial. |

## 11. Acceptance tests

`core/tests/pdf_compare_test.cpp` builds the files itself. Each differs from a base page by one known change.
`app/tests/pdf_compare_ui_test.cpp` tests the window.

| ID | Stage | Case | Expected |
|---|---|---|---|
| PC-01 | 1 | A file against a byte-for-byte copy | No differences found |
| PC-02 | 1 | Same page, inks defined in another order | No differences found |
| PC-03 | 1 | Unused ink added | No differences found, with a note |
| PC-04 | 1 | Spot ink removed; spot ink added; names that differ only in case | Removed; added; both |
| PC-05 | 1 | Tint changed by 1.5%, in each of C, M, Y, K and a spot | Different, only that ink |
| PC-06 | 1 | 0.1 pt hairline added, and removed | Different both times |
| PC-07 | 1 | One digit changed in 4 pt text | Different, one area at the digit |
| PC-08 | 1 | 0.1 mm dot, in the middle and on a tile edge and corner | Different, same position within one pixel |
| PC-09 | 1 | Object moved 0.25 pt; 0.05 pt | Different; no differences found |
| PC-10 | 1 | White object that knocks out a tint | Different |
| PC-11 | 1 | Overprint turned off, so that the ink below changes | Different on the ink below |
| PC-12 | 1 | Layer that views but does not print changed | No differences found |
| PC-13 | 1 | Page sizes differ by 0.05 pt; by 1 pt | Compared; not compared, both sizes shown |
| PC-14 | 1 | 3 pages against 2 pages | Page 3 added; the others compared |
| PC-15 | 1 | Rotated page; page with `UserUnit`; CropBox not at 0,0 | Areas at the right place |
| PC-16 | 1 | Page wider than 4096 pixels at 300 ppi, with artwork moved 0.05 pt across tile edges | Full resolution used; no area at a tile edge |
| PC-17 | 1 | Damaged content on one page | That page not compared; result incomplete |
| PC-18 | 1 | Either file changed during the work | Result discarded |
| PC-19 | 1 | Cancel at each step | Partial result, labelled; both files unchanged |
| PC-20 | 1 | More than 1,000 areas | Limit reported; no slowdown of the panel |
| PC-21 | 1 | `phase3_spot_merge.pdf` against its ink merge | Source removed, target changed, nothing else |
| PC-22 | 1 | Output intents differ, artwork in RGB | Note shown |
| PC-23 | 2 | Page moved by 3 mm, one digit changed | Shift reported; only the digit differs |
| PC-24 | 3 | Report of an incomplete result | Says that it is incomplete |

There are also mutation tests. Each of these mistakes makes at least one test fail:

- check only one direction in 5.4 (PC-06);
- match plates by position (PC-04);
- skip the extra pixel around a tile (PC-16);
- report a page that failed to render as "No differences found" (PC-17).

Before release, compare at least one real job with a revision whose changes are known.

## 12. Decisions of the owner

On 2026-12-24 the owner asked for stage 1 as recommended here.

1. **Approve stage 1 only, or stages 1 and 2 together?** Stage 1 only. It covers saved merges and revisions
   with the same page size. Use it on real jobs before building alignment.
2. **How small a tint change should be reported by default?** `L` = 2, which always finds 1.5% and often
   1%. A choice in the panel (*Fine* 2, *Normal* 5, *Coarse* 13 levels) lets the user hide small changes.
3. **What should happen when the page sizes differ?** Do not compare in stage 1, and align by TrimBox in
   stage 2.
4. **Should a comparison report be saved, for a customer or a job file?** Later, as stage 3.
