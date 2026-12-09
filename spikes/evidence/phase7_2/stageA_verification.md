# Phase 7.2 stage A — remaining Phase 7.1 verification

## 1. Colour / Gray / 1-bit PPI controls: visual and layout check

Method: `panels_test` (`testPreflightPanelUnit`) now checks the Limits section in **Light and Dark** at **260, 300, 340
and 400 px**: each visible spin box lies fully inside the panel and is at least its minimum size hint (value text not cut);
each form label shows its full text (width ≥ size hint), never overlaps its field; no two rows overlap; ≥ 7 rows visible.
Theme and width changes emit no limit signal and keep the independent thresholds (350 / 250 / 800 at that point of the
test). With `LX_PHASE7_GRAB_DIR` set the test saves the screenshots in `screens/`:

| Theme | 260 | 300 | 340 | 400 |
|---|---|---|---|---|
| Light | `preflight_limits_light_260.png` | `…_300.png` | `…_340.png` | `…_400.png` |
| Dark | `preflight_limits_dark_260.png` | `…_300.png` | `…_340.png` | `…_400.png` |

Result: all checks pass; reviewed visually at 260 (Light, Dark) and 400 (Light). Labels "Color images", "Gray images",
"1-bit images" are unclipped at 260 px; the spin boxes use the same size-to-content style as the existing TAC / line
width / bleed rows (fields are not stretched — pre-existing style, unchanged). **No layout defect found; no code change.**
Preflight rule semantics untouched.

## 2. Scanner-equivalence count reconciliation (16,438 vs 16,440)

| Report | Fixtures | Pages | Objects | Image objects |
|---|---:|---:|---:|---:|
| Phase 7.0 `spikes/evidence/phase7/equivalence.md` | 63 | 261 | 16,438 | 82 |
| Phase 7.1 `spikes/evidence/phase7_1/fixture_equivalence.md` | 63 | 261 | 16,440 | 84 |

A per-row diff of the two tables differs in exactly **one** row: `phase7_images.pdf` 64 → 66 objects (63 → 65 images).
Cause: commit `768ed81` (7.1) added malformed dictionaries to the fixture's `broken` page; MuPDF still paints two of
them (`invalid-bpc-7`, `short-stream`), so the scanner records two more image objects. Every other fixture is
identical. Both runs were internally consistent (each compared production and experimental scanners on the *same*
input set), and both reported 0 mismatches. The 7.2 equivalence gate uses the current fixture set (with the 7.1
additions) for every mode and records the input set's file list and SHA-256 (see `scanner_baseline.md`).

## 3. Superseded stage numbering

`PHASE7_IMAGE_INSPECTION_PLAN.md` §12 heading now reads "SUPERSEDED (historical numbering, do not use)" with a note
mapping old to new numbers; the §0A item about the PPI control is annotated as resolved in 7.1 (`fc3c425`). Other
Phase 7 documents already use the §0B numbering.
