# Phase 4 Part A spike — automatic bleed by mirroring edge artwork

Branch `phase4-bleed` from `main` at `8058f93`. WIP committed first as
`WIP spike (Part A incomplete)`. Part B/C were **not started**.

Spike implementation `spikes/phase4_bleed_spike.cpp`; fixture
`testdata/phase4_bleed_cases.pdf` from `testdata/generate_phase4_bleed.py`
(3 pages: spot background + inherited resources + edge text; overprint at the
edge; transparency-group Form at the edge). Core helpers (Qt-free):
`comparePlateRegions` (WIP commit) and the new `compareMirroredPlateRegions`
(strip vs mirrored inside strip of one render). Spike tools:
`phase4_dump_objects`, `phase4_regression_dump`, `phase4_pixel_probe`.
`comparePlates` was not edited.

Spike method: unchanged from the WIP commit — each page's content is wrapped in
a Form XObject with copied (including inherited) resources, eight clipped
mirrored copies are placed around the original (original drawn last),
MediaBox/CropBox enclose the 3 mm bleed, BleedBox = TrimBox ± 8.503937 pt,
raw TrimBox untouched. Outputs (new files, Save-As style):
`C:\Users\Ketan\AppData\Local\Temp\opencode\phase4_bleed_spike\cases-mirrored.pdf`
and `...\rotated-mirrored.pdf`, both reopened successfully.

## Step 1 — root cause of the stuck bleed-missing finding

`spikes/evidence/phase4/dump_mirrored_page1_old_rule.txt` (object scan of
`cases-mirrored.pdf` page 1, before the rule change):

- The mirrored copies **are** scanned objects: ids 0–8, one per band, and the
  scan clips their bounds to the active clip (e.g. left strip id=1
  `[-0.000, 8.504, 8.504, 208.504]`, bottom strip id=5
  `[8.504, 0.000, 208.504, 8.504]`, corners 8.504 × 8.504). The clipped mirror
  of the edge text appears as id=2 `[−0.000, 20.684, 1.704, 37.964]`.
- The original edge object is id=9 `[8.504, 8.504, 208.504, 208.504]`
  (crop-relative) — it still stops exactly at the trim on all four sides.
- With the per-object rule, `bleed-missing` still lists exactly `ids=[9]`
  ("1 object reaches the trim edge but does not extend 3.0 mm into the bleed")
  even though ids 0–8 paint the bleed around it. Root cause confirmed: the rule
  requires the object itself to extend into the bleed; it cannot see that other
  objects cover the gap.

## Step 2 — coverage-aware bleed-missing (core/Preflight.cpp)

An edge object is now covered on a short edge when OTHER painting objects
(same paint test as the rule, excluding itself) each reach at least the required
depth beyond that edge (same 0.5 pt eps) and their extents along that edge
cover the short object's extent (interval union, 0.5 pt tolerance). Message
format unchanged. A page with no covering objects behaves exactly as before.

Unit tests (`core/tests/core_test.cpp`, `testBleedCoverage`): full-width cover
(no finding), cover split into two strips (no finding), partial coverage with a
gap (finding), cover not reaching the depth (finding, cover itself also listed),
edge object with no other objects (finding), depth exactly at the 9.5 pt
tolerance boundary covers / 0.1 pt short does not, spans abutting within 0.5 pt
merge / 0.6 pt gap stays a finding, white cover does not count, stroke-only
cover counts, an object does not cover itself, a far-side cover does not count,
coverage missing one end (finding), image/shading covers count, two short
objects with one covered (only the uncovered one listed). The existing
`testGeometryChecks` expectation was updated: its edge object is covered by its
full-bleed background, so it no longer reports a finding.

Regression gate (`phase4_regression_dump` over every PDF in `testdata/`,
Label flexo report, every page):

- `regression_before.txt` (rule change not built) vs `regression_after.txt`
  (final build): **diff empty (exit 0)** — `regression_diff.txt`. All 45 PDFs,
  including all Phase 1 fixtures, byte-identical findings; `bleed_short.pdf`
  still warns `bleed-missing ids=[0]` (no covering objects), `bleed_ok.pdf`
  still reports none. The unmirrored `phase4_bleed_cases.pdf` also keeps its
  findings (no covering objects there).
- The rule change is proven on the mirrored output: `dump_mirrored_page1_old_rule.txt`
  shows `bleed-missing ids=[9]`; `dump_mirrored_page1_new_rule.txt` shows no
  bleed findings at all.

## Step 3 — Part A checks (cases-mirrored.pdf, 3 mm bleed, scale 2)

Exact output in `cases.log` / `rotated.log`. Per page 1–3:

| Check | Result | Numbers |
|---|---|---|
| (a) inside TrimBox region compare | **works** | `inside-trim comparable=1 worstDiffPercent=0.000000` on pages 1, 2, 3 (400×400 px) |
| (b) 4 bleed strips + 4 corners equal mirrored inside strip | **works with limits** | pages 2 and 3: all 8 regions `0.000000` (16×16 … 16×400 px). Page 1: 7 of 8 regions `0.000000`; `left` strip `0.468750` worstDiffPercent — antialiasing of the mirrored "EDGE TEXT" glyph edges (sub-pixel sampling of exactly mirrored geometry), not a structural difference |
| (c) spot plate names unchanged | **works** | before and after: `Cyan Magenta Yellow Black SpotBlue` on all 3 pages |
| (d) preflight re-run clean | **works** | `bleed-missing before=1 after=0`, `bleed-box-small before=1 after=0` on every page |
| (e) page 2 overprint at the edge | **works** | mirrored overprint object scanned with `op=1` (id=2, bounds `[−0.000, 135.504, 8.504, 193.504]`), original id=10 `op=1`; strips `0.000000` including `left` |
| (f) page 3 transparency group at the edge | **works** | mirrored copies carry the group state (`alpha=0.50` from `/Half ca 0.5`, ids 0–8), black rect `alpha=1.00`; all 8 strip compares `0.000000`, inside-trim `0.000000` |
| (g) rotated fixture `page_boxes_phase2.pdf` (/Rotate 90) | **works** | raw TrimBox unchanged `[35, 47, 375, 284]`; raw BleedBox = trim ± 8.504 `[26.496, 38.496, 383.504, 292.504]`; CropBox enlarged to the media `[0, 0, 420, 320]`; `/Rotate 90` preserved; corrected boxes re-read consistently (crop-relative trim before `[17, 15, 254, 355]` → after `[47, 35, 284, 375]`, same 237×340 size); inside-trim `0.000000`; all 8 strips `0.000000`; plates `Cyan Magenta Yellow Black`. Limit: this fixture has no artwork reaching the trim, so it does not exercise bleed-missing (0→0) |

(b) limit, quantified: MuPDF renders the 217.008 pt crop as a 434 px bitmap
(effective scale 1.999926, not 2), so the trim line can fall up to ~0.02 pt
inside a pixel; the pixel column adjacent to the trim then catches a 240-vs-255
antialiasing sliver of the trim-edge geometry (`phase4_pixel_probe`:
`src(x=416)=240 flip=255 tgt(x=433)=255` for a whole column — exactly the
5.88 % = 1/17 of a 17 px strip seen before the inset). No raster scale places
all box edges on pixel boundaries (it would need scale 127 → 27560 px render).
The strip check therefore insets both rects by one pixel on the sides touching
the trim line (`phase4_bleed_spike.cpp`, `inset`); everything else is compared
at tolerance level 0. The page 1 `left` strip 0.468750 % is the same class of
sub-pixel effect on text glyph edges, inside the compared area.

MuPDF prints `argument error: cannot find color converter` nine times during
the spot-plate renders (also present in Phase 3 test runs); rendering output is
unaffected (0.000000 compares), but the message is reported here for
completeness.

## Gate status (final, exact)

- Full-path build: `cmd /c "D:\ketan\github\pdffix_desktop\build.bat"` → exit 0;
  CTest: `1/1 Test #1: core_test ... Passed`, `100% tests passed out of 1`.
- Originals: `original PDFs checked=30 mismatches=0` (SHA-256 vs
  `phase2_hashes_before.csv`).
- Regression diff: empty (see above).
- Commits: preflight rule change + tests first, then the spike completion
  (hashes in the final report). Not merged to main, not pushed.

## Verified / not verified

Verified: everything in the tables above, the regression identity over all 45
testdata PDFs, the 30-PDF SHA-256 baseline, unit tests for the coverage rule
(16 scenarios) and `compareMirroredPlateRegions` (8 scenarios).

NOT verified / not done: no GUI run (no viewer screenshots; Part A is core+spike
only); no verification against an external renderer (all rendering is MuPDF's);
page 1 mirrored text strip equality only within 0.47 % (sub-pixel AA); the
rotated fixture does not exercise bleed-missing or spot plates; "scale artwork"
and "extend edge colors" variants, bleed-amount profiles, fix-up UI, batch
behavior — Part B/C, not started. The spike's rewritten PDFs were not validated
by any PDF/X checker.
