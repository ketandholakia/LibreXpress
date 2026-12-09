# Phase 7.1 — Image-inspection foundation and regression protection (NOTES)

Branch `phase7-image-inspection` (worktree `D:\ketan\github\pdffix_phase7`), on top of the approved 7.0
work (`a70430f` plan amendment, `99b09ee` spikes). Stable `main` = `39ed588` is unchanged.
Toolchain: MuPDF 1.28.7, Qt 6.8.3, MSVC 2022, Release, Ninja `-j 2`.

Scope (approved): deterministic fixtures, Qt-free data model, stable geometry, `image_inspection_test`,
cancellation foundation, PPI-control defect fix, processor-adapter **design**. Explicitly **not** in 7.1: the
production scanner adapter, the document-wide inventory, the Images dock. Production scanner, preflight
rule calculations, rendering, ICC, spot processing, separations, ink coverage, fix-ups and barcode code are
untouched.

## 1. Commits

| # | Commit | Content |
|---|---|---|
| 1 | `768ed81` | Fixture infrastructure |
| 2 | `24731fc` | Image model, stable geometry, `image_inspection_test` |
| 3 | `6a69d6c` | Cancellation foundation |
| 4 | `fc3c425` | PPI-control defect correction |
| 5 | (this commit) | Plan update (§0B), these notes, adapter design, evidence |

## 2. Fixtures (`testdata/`)

| File | Committed | Generator | Notes |
|---|---|---|---|
| `phase7_images.pdf` | yes (≈273 KB) | `generate_phase7_images.py` | 20 pages, 82 expectation rows |
| `phase7_images_expected.csv` | yes | same | analytic (60-digit `decimal`) expectations, never read from the app |
| `phase7_ppi_reference.csv` | yes (≈580 KB) | `generate_phase7_ppi_reference.py` | 4,110 cases, 120-digit reference |
| `phase7_fixtures.sha256` | yes | by hand after a reviewed regeneration | pins the three files above; checked by `image_inspection_test` |
| `phase7_perf_images.pdf` | **no** (git-ignored) | `generate_phase7_images.py` | 100 pages × 51 placements, timing only |

Both generators are stdlib-only, deterministic, and take `--out DIR`. Regenerating twice into a scratch directory gave
byte-identical output and the same SHA-256 as the committed files (also for the git-ignored performance file).
`.gitattributes` forces LF on the pinned text files so fresh checkouts with `core.autocrlf=true` still match.

Coverage (page `case` in the PDF): upright, uniform and non-uniform scale, rotation 30/90, reflection (x, y,
rotate+mirror), shear, combined (`markers_ctm`, `basic`); singular and near-singular (`singular`); non-finite and
invalid numerics (numerical corpus — a PDF cannot carry NaN — plus a float-overflowing `1e39` matrix on `broken`);
non-zero CropBox origin (`cropbox_origin`); page `/Rotate 90` (`rotate90`); `/UserUnit 2` (`userunit`); image
XObjects; inline images on the page and inside a reusable form (`inline`); repeated resources on one page and
across pages (`basic`, `reuse_a`, `reuse_b`); distinct XObjects with identical pixels (`identical_pixels`);
locally scoped names (`scoped_names`); nested forms (`nested_forms`); stencil, explicit, colour-key and soft masks
(`masks_cs`, `clip_softmask`); annotation appearances (`annotations`); tiling patterns (`pattern`); optional content
(`ocg`); fully and partially clipped placements (`clip_softmask`, `cropbox_origin`); malformed dictionaries and
broken streams (`broken`: corrupt Flate, missing XObject, negative width, missing height, bpc 7, unknown colour
space, short stream, truncated inline image — the last stays last because MuPDF stops parsing the stream there).

Observed MuPDF behaviour on the malformed page (spike identity run, `spikes/evidence/phase7_1/fixture_identity_run.md`):
negative width, missing height and unknown colour space are rejected by MuPDF (no device paint); bpc 7 and a short
stream are painted (MuPDF pads); the overflowing matrix is painted and then dropped by the scanner as clipped-away.
No crash, no wrapper error; production vs experimental scanner equivalence still 0 differences on all 63 fixtures.

## 3. Core data model (`core/ImageInspection.h`)

* `Meta<T>`: Known / ConfirmedAbsent / Unavailable / Unsupported / Malformed + `MetaReason` + detail. The default is
  `Unavailable(NotReadYet)`. A value exists exactly when Known.
* `ImageOrigin { XObject, Inline, Unknown }`; `MaskKind` without a "None" enumerator — no mask is `ConfirmedAbsent`.
* `ImageResource` (keyed `x<xref>` / `i:<container>:<ordinal>`), `ImagePlacement` (paint kind + `PlacementGeometry`),
  `ImageObservation` (page, paint ordinal, `ObservationDisposition`, **optional** `objectId` and clipped bounds, optional
  key, origin, form path, placement), `ImageInventory` (generation, requested pages, `PageScanState` per page,
  `InventoryStatus`).
* `validateInventory()` enforces: objectId and clipped bounds present exactly for `Selectable`; one PageObject never backs
  two observations; Unknown origin never carries a key; keys parse and match origin/xref; inline filter chain never
  Known; Unavailable always has a reason; observations only on Scanned pages; status agrees with page states.
* `reuseCount()` returns on-page, selectable-on-page and document counts with `documentCountComplete` and `pageScanned`
  flags, so an incomplete scan is shown as "at least N".

## 4. Geometry (`core/ImageGeometry.h`)

The 7.0 method, promoted unchanged except one evidence-driven detail (determinant from the exact float inputs,
`/(w·h)` afterwards). Outputs: corners, edge lengths, area, ppiU/ppiV (image axes), ppiMin/ppiMax (worst/best
direction), rotation, skew, mirrored, axis ratio, principal distortion ratio, class. Rules:

* every reported value is finite; resolutions are > 0; a value that does not exist is absent (`std::optional`);
* `Invalid`: non-finite entry, w/h ≤ 0, a zero-length image axis, or overflow (e.g. `1e200` determinant, sub-normal axis);
  no resolution of any kind is reported, placement corners/edges/area still are when finite;
* `Collapsed` (σ2/σ1 < 1e-9): `ppiMin` only; `NearSingular` (< 1e-4): both directions;
* orthogonal placements (|U·V| ≤ 1e-15 |U||V|): `ppiMin == min(ppiU, ppiV)` exactly, i.e. today's per-axis value;
* the clipped bounding box and any embedded file DPI are never inputs.

## 5. Results (from `image_inspection_test`; logs in `spikes/evidence/phase7_1/`)

Full output: `spikes/evidence/phase7_1/image_inspection_test_output.txt` — **100,164 checks, 0 failures**.

| Section | What it proves |
|---|---|
| meta | the five `Meta` states and their invariants; default is Unavailable(NotReadYet) |
| keys | key construction/parsing round-trip; malformed keys rejected |
| model | `validateInventory` accepts valid inventories and rejects each invariant violation |
| reuse | scoped counts; incomplete scans flagged |
| analytic | hand-derived cases: upright, scale, rotation, reflection, shear, singular, Invalid inputs, overflow |
| corpus | 4,110 cases vs 120-digit reference: worst relative error **4.36e-16**, class 4110/4110 (2 zero-axis cases reclassified Invalid by rule) |
| fixture | 75 fixture placements vs analytic CSV (12-digit print): worst 2.08e-12 |
| manifest | committed fixture SHA-256 match |
| mupdf | unchanged production scanner: 65 image objects / 20 pages, identical over 3 open/scan/close rounds |
| cancel | see §6 |

Per-category corpus error: combined 2.0e-16, near-singular 2.8e-16, non-uniform 2.1e-16, random 4.3e-16,
random-near-singular 4.4e-16, rotation 1.6e-16, shear 2.6e-16, singular-exact 2.1e-16, uniform 1.6e-16,
invalid/magnitude/reflection exact.

Geometry edge cases covered: exact and near singular, zero axis, NaN/±Inf entries, w/h ≤ 0, 1e±200 magnitudes
(overflow → Invalid, no infinite value), pure reflections, 90° rotation with sign flips, shear without
non-uniform scale (axis ratio 1, distortion > 1), cancellation in `ad − bc` (FMA).

## 6. Cancellation foundation (`core/Cancellation.h`)

`CancellationSource`/`CancellationToken` (shared atomic flag, acquire/release), `GenerationCounter` + `isCurrent()`
(stale-result rejection), `runPagedJob()` (checkpoint before every page; step may poll mid-page; per-page
`Scanned/Failed/Cancelled/NotScanned`; exceptions contained per page; cleanup exactly once on every path; never
throws) and `finalizeInventory()` (copies states/status/generation, drops every observation and orphaned resource of
a page that is not Scanned).

Verified (`image_inspection_test`, section `cancel`; repeated 8× with identical results):

* no cancel → Complete, cleanup once; cancel before start → no step runs, all NotScanned;
* page failure and thrown exception → that page Failed, job continues, `CompleteWithFailures`; a throwing cleanup is
  contained (`cleanupThrew`); empty job; missing step;
* `preflight_big.pdf` (150 pages, production `scanObjects`): cancel requested in page 9 → exactly pages 0–9 Scanned,
  rest NotScanned, status Cancelled, finalized inventory valid and not complete;
* `phase7_images.pdf`: cancel observed **mid-page** on page 1 → page 1 Cancelled, none of its staged observations
  survive; page 0's 5 observations do and remain usable after `closeDocument()` (plain data, no MuPDF pointers);
* cross-thread: worker job, controller cancels after 5 pages → Cancelled with a clean scanned prefix; invariant "at most
  one page step begins after `requestCancel()` returns" held (observed 0); **latency not measured**;
* completed-but-stale result rejected after `GenerationCounter::bump()`;
* page 0 renders (plane SHA-256 at 300 dpi) and scans identically before and after all cancelled jobs — no document
  mutation, no rendering-state change.

The workflow used is a bounded **experimental** test harness (production `scanObjects` + model), not the 7.4 job.

### Phase 7.4 integration requirements

1. The inventory job runs `runPagedJob` on a worker thread; the UI keeps the `CancellationSource`.
2. Each page step takes the engine mutex for that page only (rendering interleaves) and stages observations locally;
   nothing is published until the page completes.
3. Mid-page checkpoints: between operators is not possible without `fz_cookie`; 7.4 must decide whether to pass an
   `fz_cookie` with `abort` mirrored from the token, and **measure** worst-case latency on `preflight_big.pdf` and the
   image-dense fixture. Until then cancellation is page-granular.
4. The job is stamped with `DocumentGeneration`; `MainWindow` bumps it on open/close/reload/replace/preview swap and
   discards any result with `!isCurrent()`. Close/replace must request cancellation and wait for the worker before the
   engine drops the document.
5. Results hold no MuPDF pointer (enforced by the model: plain values only); the adapter (7.2) must clear borrowed
   `fz_image*` before a page step returns.
6. A cancelled or failed inventory is shown as incomplete ("at least N"), never as a document total.

## 7. PPI-control defect

Defect: the Preflight panel's `limitsChanged` handler wrote one spinner value into `minColorImagePpi`,
`minGrayImagePpi` and `minImagePpi` on **every** panel edit (TAC, line width, bleed, RGB included), flattening profiles
with independent thresholds. Fix (`fc3c425`): `core/PreflightLimitEdit` (`applyLimitEdit` changes exactly one field),
three panel controls (Color / Gray / 1-bit, accessible names, same range as the Limits dialog), a `limitEdited(field)`
signal, and a `MainWindow` handler that applies only the edited field. Profile JSON format unchanged; no rule semantics
changed. Regression tests with thresholds 300/200/1200 in `core_test` and `panels_test`.
Evidence: `spikes/evidence/phase7_1/ppi_control_fix.md`.

## 8. Final verification

* CTest **15/15** after every stage (`ctest_stage1..4.log`, final run `ctest_final.log`); new target
  `image_inspection_test` is Qt-free (links `pdffix_core` + MuPDF only).
* Golden hashes: `testdata/golden/render_hashes.txt` has 23 entries, SHA-256 identical to `main` `39ed588`
  (`d4eeab9f…3854`), LF; never regenerated (`golden_verification.md`).
* Untouched: raster rendering, ICC, spot processing, separation composition, ink coverage, fix-ups, barcode code,
  object-selection semantics, existing low-res rule calculations (`core/Preflight.cpp` unchanged).

## 9. Limitations and risks

* Inline-image filter chains are Unavailable (MuPDF discards the dictionary); JPX, CCITT, JBIG2 untested (accepted, R4).
* Cancellation is page-granular; mid-operator interruption needs `fz_cookie` (7.4 decision) and latency is unmeasured.
* The processor adapter is designed only; the self-test and Option C fallback are unproven until 7.2.
* MuPDF rejects some malformed image dictionaries without any device callback; such images are invisible to any
  device-based scan (documented, observed in `fixture_identity_run.md`).
* Geometry tolerance constants (1e-9 / 1e-4 / 1e-15) are evidence-based but not yet validated on customer files.
* The panel gained two rows; narrow-dock layout is covered by `verifyResponsiveWidths` but not visually reviewed in
  Light/Dark.

## 10. Next stage

GO for **7.2 (production processor adapter)** on approval; prerequisites are in place (fixtures, model, geometry,
cancellation primitives, design document). Nothing past 7.1 has been implemented.
