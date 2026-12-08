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

---

# Phase 4 Part B - the bleed fix-up (core) and Part C - the UI

Commits: core `ab92b18` ("Add the automatic-bleed fix-up with mirror, extend
and scale modes"), UI + this evidence in the following commit. Part B extends
the Phase 3 fix-up machinery: `FixupSelection.bleed` + `BleedMode`, a "bleed"
entry in the preview report, `applyFixups` chaining, and a per-page
fix-or-skip plan with exact user-facing reasons. The rewrite is the Part A
spike method hardened (unique page-local /XObject resource name; shared forms
are referenced, never edited; the old borrowed-pointer drop of the page
contents - the intermittent dangling `/Contents` found during verification -
was fixed before the feature was committed).

## Fixtures and verdicts

Purpose-built fixtures from `testdata/generate_phase4_fixups.py`
(LibreOffice python -I); expected results documented in the module docstring.
Mode amounts are the Label flexo profile minimum (3 mm = 8.503937 pt).

| fixture | mode | verdict (CLI `apply-bleed`, `partb_cases.log` / `partb_skips.log`) |
|---|---|---|
| bleed_fix_mirror_spot.pdf | mirror | **fixed**: page 1 FIX, report "will fix 1 pages, fixed 1 ... Verified."; inside-trim SpotBlue 0.000000%; raw strips (no inset): bottomLeft/bottom/left 0.00-0.44%, right/top/corners 5.88-11.42% (the known raster-grid artifact column, excluded by the verification's 1 px trim-side inset); re-plan skips ("BleedBox already extends about 3.0 mm ...") |
| bleed_fix_overprint_edge.pdf | mirror | **fixed**: inside-trim 0.000000%; mirrored overprint object keeps op=1 (unit-checked); strips as above |
| bleed_fix_transparency_edge.pdf | mirror | **fixed**: inside-trim 0.000000%; strips as above; ca 0.5 preserved |
| bleed_fix_rotated_edge.pdf | mirror | **fixed**: /Rotate 90 kept, raw TrimBox [35 47 375 284] unchanged; inside-trim 0.000000%; raw strips 0-0.62% (the rotated render's trim lines land differently, so no artifact column); re-plan skips |
| bleed_mixed_2page.pdf | mirror | **fixed + skipped**: page 1 FIX, page 2 SKIP "Page 2: no TrimBox; a trim cannot be inferred"; report shows both |
| bleed_fix_flat_edges.pdf | extend | **fixed**: strips filled with the detected flat color (0.1/0.8/0.2/0 -> plate values 26/204/51/0 +/-1, unit-checked uniform); inside-trim 0.000000% |
| bleed_fix_single_bg_rect.pdf | scale | **fixed**: the single background covers the bleed box after scaling (geometric verification); report says "trim content is scaled by design and was not plate-compared" |
| bleed_fix_single_bg_image.pdf | scale | **fixed**: same with a full-page image background |
| bleed_skip_spot_edge.pdf | extend | **skipped**: "extend-edges needs one flat process color along every edge (the artwork along the left edge is the spot color \"SpotBlue\"; ... bottom ... right ... top)" |
| bleed_skip_gradient_edge.pdf | extend | **skipped**: "... the artwork along the left edge is not one flat color; ..." (all four edges) |
| bleed_skip_bg_plus_fg.pdf | scale | **skipped**: "scale artwork needs exactly one painted background and nothing else on the page; this page has 2 painted objects" |
| bleed_skip_no_trim.pdf | all | **skipped**: "no TrimBox; a trim cannot be inferred" |
| bleed_skip_already.pdf | all | **skipped**: "the BleedBox already extends about 3.0 mm beyond the trim and no artwork is missing bleed" |
| bleed_skip_partial.pdf | all | **skipped**: "artwork already extends 1.0 pt past the right trim edge; adding bleed would double it" |
| bleed_skip_annots.pdf | all | **skipped**: "the page has annotations; they are not part of the page content and would be clipped or misplaced by the new boxes" |
| bleed_skip_pagegroup.pdf | all | **skipped**: "the page has a page-level transparency group; wrapping the content could change its compositing" |

All 16 fixtures load and scan cleanly (the generator had three reference
bugs - a missing `>>`, unbracketed box arrays reused in a content stream, and
self-referencing Separation arrays - each caught by the dump tool and fixed).

## Verification behavior (what applyBleed re-checks after writing)

Re-opened output, per fixed page: raw TrimBox byte-equal, raw BleedBox =
TrimBox +/- amount (+/-0.02 pt), CropBox = MediaBox, MediaBox enclosing the bleed
box, rotation unchanged, spot names equal, preflight bleed-missing and
bleed-box-small gone; mirror/extend additionally inside-trim plate compare
exactly 0% (worst plane reported on failure); mirror additionally the eight
mirrored strips vs the flipped inside strips (1 px trim-side inset on both
rects, per-pixel tolerance 2/255, <=2% differing pixels - the inset removes the
trim-line raster-grid artifact column of ~5.88%, the tolerance absorbs
sub-pixel antialiasing of exactly mirrored glyph edges, measured 0.38-0.66%);
extend additionally each filled strip uniform and within +/-1/255 of the
detected color; scale geometrically (exactly one painted object covering the
bleed box). Skipped pages must keep their boxes unchanged. Any failure:
nothing is published, the temporary is removed, and the error names the page
and reason. Re-planning a fixed output skips it ("already ... bleed").

## Part C - UI

Fix-ups tab gains the bleed section: "Add bleed (whole document)" (profile
key `bleed`), the mode combo (Mirror edges / Extend edge colors / Scale
artwork, persisted as the profile's `bleedMode`, JSON round-trip unit-tested),
an amount label from the profile (3.0 mm), the existing dry-run "Preview all
pages" (per-page counts and skip reasons), "Preview bleed result in a
viewer..." - writes the verified result to a temporary file, shows every page
with TrimBox (red) and BleedBox (blue dashed) overlays and per-page
fixed/skipped labels, deletes the temporary when the dialog closes - Save As
through the existing "Save fixed PDF as..." (new file only, re-opened and
re-checked, copyable report).

## GUI screenshots (`partb-gui/`)

- `partb-preview-mixed.png`: dry-run preview of the mixed document - "bleed:
  will fix 1 pages, fixed 0, skipped 1" with the Page 2 no-TrimBox reason.
- `partb-viewer-mixed-b7s.png`: the viewer preview dialog - page combo
  ("Page 1 - bleed added"), temporary-file notice, verification note, the
  rendered result with the bleed border, red TrimBox, blue dashed BleedBox.
- `partb-saved-save.png`: the report after GUI Save As - "will fix 1 pages,
  fixed 1, skipped 1. Verified. Re-opened the output: boxes re-read, 0%
  inside-trim plates, every mirrored strip equals the flipped inside strip,
  preflight clean, spot names unchanged." Output kept as
  `partb-gui/save-output.pdf`.
- `partb-preview-annots.png`: a fully skipped document with the exact
  annotations reason.
- `partb-viewer-rotated-b7s.png`: the rotated fixture in the viewer dialog -
  mirrored artwork correct under /Rotate 90 with both box overlays.

Captured from the real Qt window via pywinauto + screen grabs (the dialog is
a real QWidget window; pywinauto's window enumeration does not list it, so
the evidence grabs are full-screen with the dialog in the foreground).

## Gate (exact)

- `cmd /c "D:\ketan\github\pdffix_desktop\build.bat"` -> exit 0; CTest
  `1/1 Test #1: core_test ... Passed`, `100% tests passed out of 1`
  (repeated 6x during the flakiness investigation, all green after the fix).
- `original PDFs checked=30 mismatches=0` (SHA-256 vs
  `phase2_hashes_before.csv`).
- Regression: Label flexo report of every PDF in `testdata/` built from a
  clean worktree at the pre-Part-B commit (`bde02aa`) vs the Part B build -
  1349 report lines before and after; `partb_regression_diff.txt` has no
  content differences (its +/- pairs are identical text; the only hunks are
  file-path separators from the worktree directory name).
- Unit tests: `testBleedFixups` (all modes end to end, 8 skip reasons, guard
  rails, re-plan skip, temporary cleanup, profile round-trip) plus the
  existing 16 coverage scenarios from Part A's rule.

## NOT verified / not done

- The verification numbers are MuPDF-render based; no external renderer or
  PDF/X validator checked the outputs.
- Strip tolerances (2/255 per pixel, <=2% differing pixels) are calibrated on
  the fixtures' text antialiasing, not on a statistical sample of real jobs.
- Extend mode fills the four bleed strips but not the corners (per spec);
  corner handling for die shapes is not implemented.
- Scale mode assumes a uniform scale is acceptable (aspect preserved); the
  trim content change is by design and only geometrically verified.
- Annotations, page-level transparency groups, truncated scans and oversized
  amounts are skipped, not handled - each with its explicit reason.
- The GUI viewer preview renders at 900 px width; hairline-level details of
  the bleed area are not examined there.
- No GUI automation of the profile editor dialog (bleedMode round-trip is
  covered by unit tests; the combo state is visible in the screenshots).
- Multi-page documents where verification fails mid-document: verified page
  by page during the same run, but no per-page partial publish is attempted -
  any failing page aborts the whole Save As by design.
