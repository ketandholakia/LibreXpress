# Phase 7.5 — Professional image preflight rules: notes and completion report

Branch `phase7-image-inspection` (worktree `D:\ketan\github\pdffix_phase7`), from 7.4 `bee30ea` on
`main` `39ed588`. MuPDF 1.28.7, Qt 6.8.3, MSVC 14.44, Release x64. No merge, rebase, push, tag or
publish. `main`, the other worktrees and the uncommitted barcode work in `pdffix_desktop` were not
touched.

**Headline: decision D2 was APPROVED on 2026-12-10 by the project owner and is now the production
behaviour.** The activation review (this file's original text preserved below) verified the
committed finding-difference report matches the approved outcomes exactly: the existing sheared
page reports 137 ppi instead of 153 (same objects, stricter truthful value), the purpose-built
30-degree shear fixture reports 229 ppi instead of 313 (a new, correct finding), and NO other rule,
fixture or finding changed. `preflight_testing::setLegacyPerAxisPpi` remains as a REGRESSION-TEST
control reproducing the retired per-axis behaviour; no production path sets it. All production
preflight paths evaluate the approved semantics: current page (MainWindow render job now collects
Geometry observations and runPreflightChecks refreshes to the required detail level), all pages
(preflightDocument selects Geometry whenever an image resolution/shape rule is enabled), fix-up
verification (before/after scans carry observations), and preview paths (the active engine is
scanned, never a second evaluator). The production capture
(`spikes/evidence/phase7_5/baseline_after.csv`) differs from the pre-activation baseline in
EXACTLY the approved rows (`activation_diff.txt`); the retired-behaviour capture stays available
via `capture-legacy`. Worst-direction is no longer reachable only through a test toggle.

Original pre-activation record:
**Headline: the worst-direction evaluation (decision D2) is implemented but NOT activated.** It
lives behind `preflight_testing::setWorstDirectionPpi` (default OFF) pending the signed-off review
of `spikes/evidence/phase7_5/finding_difference_report.md`. Every default-profile finding is
byte-identical to the Phase 7.4 evaluator (verified over the whole corpus).

## 1. Commits

| Stage | Content |
|---|---|
| B | Preflight finding baseline + comparison tool (committed BEFORE any behaviour change) |
| C | Worst-direction seam + resolution-rule evaluation + shear fixture + image_preflight_test |
| D/E/F | Threshold round-trip tests, optional rules, mask rule, finding-difference evidence |
| G/H | This documentation, final verification (perf evidence in stage H below) |

Exact hashes in the completion report.

## 2. Rule catalogue (all identifiers, severities, defaults)

| Code | Severity | Default | Needs | Threshold semantics |
|---|---|---|---|---|
| `low-res-image` | Warning | enabled (established) | PageObjects (None mode) | effective PPI < `minColorImagePpi` |
| `low-res-image-gray` | Warning | enabled (established) | PageObjects | < `minGrayImagePpi` |
| `low-res-image-bitmap` | Warning | enabled (established) | PageObjects | < `minBitmapImagePpi` |
| `image-nonuniform-scale` | **Info** | **disabled (D3)** | Geometry observations | anisotropy > 1.02 **or** \|skew\| > 0.5° |
| `image-16bit` | **Info** | **disabled (D3)** | PageObjects only | bitsPerComponent == 16 |
| `image-mask-low-res` | **Warning** | **disabled (D4)** | Metadata mode | mask worst-direction PPI < the BASE image's threshold |

* No new profile *limit* fields were added; the optional rules carry their plan-approved fixed
  thresholds. Profiles gain three `rules` map entries seeded `{enabled: false}` in
  `makeProfile` — they therefore appear (off) in the existing limits-dialog rules table, load as
  disabled from legacy JSON, and persist on save (documented compatibility change).
* Legacy single-threshold mode (`runPreflight(limits)`) never runs optional rules and keeps the
  established `minImagePpi` behaviour.

## 3. Effective PPI interpretation (Stage C)

The rules consume the Phase 7 geometry component (`computePlacementGeometry`, the 4,110-case
verified method) — there is no second PPI implementation. With the seam ON, the resolution
evaluated for a recorded image placement is `PlacementGeometry::ppiMin` (worst direction =
72/σ₁). Established behaviour `min(ppiU, ppiV)` remains the shipped default and the fallback
whenever no observation exists or the geometry has no resolution (Invalid). Collapsed placements
report `ppiMin`; an absent value is never treated as 0 PPI. Orthogonal placements (including all
rotations and mirroring) reproduce `min(ppiU, ppiV)` bit-for-bit at threshold boundaries, so only
genuinely sheared placements can differ — exactly the stage-G report.

## 4. Five-state metadata truth tables (optional rules)

`image-nonuniform-scale` / resolution rules (per placement geometry):

| Geometry state | Behaviour |
|---|---|
| Normal / NearSingular | evaluated (axisRatio, skew, ppiMin present) |
| Collapsed | resolution rules may use ppiMin; shape rule never fires (no axisRatio/skew) |
| Invalid | resolution rules keep the per-axis fallback; shape rule never fires; nothing fictional is invented |
| no observation (None scan / unrecorded) | shape rule skipped; resolution rules use PageObject per-axis values (status quo) |

`image-16bit` (PageObject `imageBitsPerComponent`, a plain recorded value): fires iff == 16.
Malformed bpc values never reach a PageObject (the scanner records only painted images); unknown
bpc (0) does not fire — unknown is not 16 and not 8.

`image-mask-low-res` (per SELECTABLE placement of an XObject-keyed resource):

| Resource mask metadata | Behaviour |
|---|---|
| mask Known = SoftMask/ExplicitMask **and** maskWidthPx/maskHeightPx Known | evaluate: `computePlacementGeometry(observation.ctm, maskW, maskH).ppiMin` vs the base image's threshold (colour/gray/1-bit by the base PageObject classification) |
| mask Known = ColorKey | never evaluated (not a sampled bitmap); not counted anywhere |
| mask Known = Stencil | never evaluated here — the stencil IS the image and is covered by `low-res-image-bitmap` |
| mask Known = SoftMaskInData | never evaluated (alpha inside the JPX codestream — Unsupported) |
| mask ConfirmedAbsent | nothing (read, and there is no mask) |
| mask dims Unknown/Unavailable/Malformed with a sampled mask kind, or mask state Unavailable | counted into ONE Info diagnostic: "N image(s) could not be mask-checked: mask metadata unavailable" — a rule that explicitly requires complete inspection does not silently pass |
| inline observation (`i:` key) | out of scope by design (inline dictionaries are discarded by MuPDF; no findings, no diagnostics) |
| mask-rule enabled but scan ran without Metadata (direct runPreflight callers) | no mask data → no findings, no diagnostics (documented; `preflightDocument` selects Metadata automatically when the rule is enabled) |

Unknown metadata never produces a low-resolution finding; it produces at most the single
diagnostic. No warning floods.

## 5. Placement-level semantics (reporting policy)

Effective PPI is evaluated per PLACEMENT, never once per resource: one reused image can appear in
`low-res-image` for one placement and be clean for another (covered by `phase7_5_shear.pdf`, one
XObject drawn three times at different sizes/shears). Aggregate findings keep the established
format (id list + lowest value); no new message wording for existing rules; new rules have their
own messages. Mask definitions (InsideSoftMask/StencilClipOnly observations) are never evaluated
as placements and never become selectable objects.

## 6. Profile compatibility

* Built-ins: Label flexo 300/300/600, Offset 300/300/600, Digital 200/200/200 — asserted unchanged.
* Legacy JSON: unknown keys ignored (unchanged policy); missing per-kind thresholds keep the
  profile defaults; missing optional-rule keys resolve to disabled; round trips preserve
  everything (tested, including unrelated-limit edits not flattening PPI values).
* The optional rules are configurable in the EXISTING limits-dialog rules table (the dialog
  renders `activeProfile_.rules`) — zero UI code changes were needed (§22 minimal-change clause).

## 7. Concurrency safety (preserved, not weakened)

No new MuPDF context anywhere; all contexts still come from `pdffix::newMupdfContext` (the 7.4
shared-locks containment). No direct document access outside the engine mutex; the mask rule
reads only cache-owned plain data via the same `scanObjects` call as everything else. The JPX
concurrency regression gate remains un-skipped and passing; the form-resource hang remains a
documented MuPDF dependency risk that ordinary cancellation cannot interrupt (unchanged).

## 8. Performance (stage H; `spikes/evidence/phase7_5/perf_run1.txt`, 9 repetitions, median)

Whole-document `preflightDocument` medians:

| Fixture | default (None) | seam on (Geometry) | mask rule (Metadata) |
|---|---:|---:|---:|
| clean.pdf (1 p) | 0.72 ms | 0.72 ms (+0.1 %) | 0.72 ms (−0.6 %) |
| preflight_big.pdf (150 p) | 9.61 ms | 9.67 ms (+0.6 %) | 9.74 ms (+1.3 %) |
| phase7_images.pdf (20 p, 76 paints) | 2.86 ms | 2.87 ms (+0.2 %) | 3.15 ms (+10.1 %, +0.3 ms) |
| phase7_metadata.pdf (58 p, 50 paints) | 9.25 ms | 9.28 ms (+0.3 %) | 9.75 ms (+5.4 %) |
| phase7_perf_images.pdf (100 p, 5,100 paints) | 13.21 ms | 16.23 ms (+22.8 %) | 22.59 ms (+71 %) |
| phase5_barcodes.pdf (20 p, 15 k objects) | 28.68 ms | 27.29 ms (−4.9 %, noise) | 26.19 ms (−8.7 %, noise) |

* The DEFAULT configuration (what every existing profile runs) is the `default` column: unchanged
  None-mode scans, optional rules off, seam off — no regression.
* Geometry mode costs ~nothing on real documents; the +22.8 % on the pathological synthetic is
  the 7.2-measured observation staging (≈0.45 µs × 5,100 paints) on a 13 ms baseline.
* The mask rule's cost is dictionary reads per distinct resource (Metadata-mode metadata step);
  +0.3 ms on real image documents, +71 % only on the 5,100-distinct-resource synthetic (22.6 ms
  absolute). Second pass `perf_run2.txt` agrees within noise.
* These stage costs are paid ONLY when a profile enables the corresponding rules; they are
  reported separately from the 7.4 shared-locks overhead (which applies to all configurations
  equally and was measured in Phase 7.4).

## 9. Verification summary

* CTest **20/20** (19 existing + `image_preflight_test`, 83 checks): `ctest_final.log`.
* Baseline: `phase7_5_preflight_baseline check` → **identical** with the seam off and all
  optional rules off, before and after the rule changes (8,020 rows; extended only by the new
  fixture's rows, verified row-for-row).
* Golden hashes: `render_hashes.txt` unchanged, byte-identical to main.
* Scanner equivalence: 63-file baseline unchanged (the new fixture is compared separately,
  outside the baseline, like the 7.3 fixture) — 10,634 checks.
* JPX gate: un-skipped concurrent sections pass.
* Fixture manifest: 7/7 entries verify (extended deliberately 5→7).

## 10. Limitations and remaining risks

* The worst-direction behaviour is NOT the default until the finding-difference report is
  signed off (the mandatory gate); after sign-off it is a one-line seam flip plus adopting the
  gated observation scan in `MainWindow::runPreflightChecks` (the document-wide path already
  implements the selection).
* The mask rule evaluates only XObject-keyed placements of sampled masks; inline-image masks,
  SMaskInData and Type 3 contexts are documented non-goals (five-state handling above).
* The optional-rule thresholds (1.02 / 0.5° / bpc 16) are plan constants, not profile limits;
  making them configurable is future work if requested.
* Performance numbers are synthetic-fixture based; no customer-workload claims.

## 11. Reproduction

```powershell
cmake --build build -j 2
ctest --test-dir build                                   # 20 targets (TMP/TEMP user-writable)
build/phase7_5_preflight_baseline.exe check testdata spikes/evidence/phase7_5/baseline_before.csv diff.txt
build/phase7_5_preflight_baseline.exe capture-worstdir testdata worstdir.csv   # stage-G input
build/phase7_5_perf.exe testdata 9
python -I testdata/generate_phase7_5_shear.py --out DIR  # byte-identical fixture regeneration
```

Evidence: `spikes/evidence/phase7_5/` — baseline_before.csv, finding_difference_report.md,
worstdir_capture.csv / worstdir_diff.txt, perf_run1/2.txt, ctest_*.log.
