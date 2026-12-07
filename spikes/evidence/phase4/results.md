# Phase 4 Part A spike — stopped at first failure

Branch `phase4-bleed` from `main` at `8058f93`. Part B/C were **not started**.
The spike implementation is `spikes/phase4_bleed_spike.cpp`, the generated
three-page fixture is `testdata/phase4_bleed_cases.pdf` from
`testdata/generate_phase4_bleed.py`. The region-only, Qt-free helper is
`core/PlateRegionCompare.{h,cpp}`; `comparePlates` was not edited.

Spike method: read each page's original content as a stream; create a fresh
Form XObject with copied (including inherited) page resources, and place
eight clipped mirrored copies around the original, with the original drawn
last. The source Form is page-local; shared source resource objects are
referenced, not rewritten. Set MediaBox and CropBox to enclose the requested
3 mm bleed, set BleedBox to TrimBox ± 8.504 pt, retain the raw TrimBox.
Output was written as a new PDF at
`C:\Users\Ketan\AppData\Local\Temp\opencode\phase4_bleed_spike\cases-mirrored.pdf`
and successfully reopened.

## Expected and observed

| Page / content | Expected | Observed |
|---|---|---|
| 1 — spot background to trim edge; black text near edge; inherited Font/ColorSpace/ExtGState | unchanged inside trim, mirrored spot bleed, `bleed-missing` and `bleed-box-small` gone | **does not work** as specified: inside-trim worstDiffPercent `0.000000` and spot plate `SpotBlue` remains; `bleed-box-small` 1→0, but `bleed-missing` **1→1** |
| 2 — overprint on a black edge object | unchanged inside trim, correct mirrored overprint and no bleed findings | **not established**: inside-trim worstDiffPercent `0.000000`, plate names unchanged, `bleed-box-small` 1→0, `bleed-missing` **1→1**. Did not proceed to strip/overprint comparison after page 1 failed |
| 3 — transparency-group Form XObject at edge | unchanged inside trim, correct group compositing across mirrored bleed | **not established**: inside-trim worstDiffPercent `0.000000`, plate names unchanged, `bleed-box-small` 1→0, `bleed-missing` **1→1**. Did not proceed to strip/group comparison |
| Existing `page_boxes_phase2.pdf` (rotated fixture) | raw TrimBox unchanged, corrected rotated boxes and mirrored artwork | **not tested** after first failure; no claim of rotated-page support |

For each of the three pages, region renders were `400×400` pixels inside
the TrimBox both before and after. `comparePlateRegions(..., level=0)`
reported `comparable=1`, `worstPlate=SpotBlue`,
`worstDiffPercent=0.000000`, `note=`. Plates before and after:
`Cyan Magenta Yellow Black SpotBlue`. The geometry reader reports
crop-relative TrimBox before `[0,0,200,200]` and after
`[8.504,8.504,208.504,208.504]`, because CropBox grew around the
same raw TrimBox. New crop-relative BleedBox is
`[0,0,217.008,217.008]`.

**Blocker:** `bleed-missing` is a per-object preflight finding
(`core/Preflight.cpp`, lines 510–537). The untouched original edge object
still stops at the trim edge, so adding separate mirrored Form invocations
outside the trim does not remove the original object's finding. The spike
therefore cannot yet meet Part A verification (d), despite preserving the
inside-trim plates. No preflight workaround or claim about overprint,
transparency, bleed-strip equality or rotated pages was made.

## Gate status

Full-path `cmd /c "D:\ketan\github\pdffix_desktop\build.bat"` succeeded;
its CTest run reported `1/1 Test #1: core_test ... Passed` and
`100% tests passed out of 1` (6.85 s). The 30 original PDFs matched the
existing SHA-256 baseline: `original PDFs checked=30 mismatches=0`.
**Acceptance gate not passed:** `bleed-missing` is still present, strip
mirroring was not verified, rotated fixture was not run, and no GUI
screenshots exist. Nothing has been committed for Phase 4.
