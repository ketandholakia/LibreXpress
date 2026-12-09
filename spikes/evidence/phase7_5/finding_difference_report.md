# Phase 7.5 — Preflight finding difference report (decision D2 review gate)

**Status: PENDING USER SIGN-OFF.** The worst-direction evaluation is implemented behind the
`preflight_testing::setWorstDirectionPpi` seam, which is **OFF by default**: shipped behaviour is
byte-identical to the Phase 7.4 evaluator until this report is approved. Nothing in this phase
activates the changes below.

Method: `phase7_5_preflight_baseline capture-worstdir` (seam forced on for the rule evaluation,
per-page Geometry observations supplied) diffed against the committed pre-change baseline
(`baseline_before.csv`, 8,020+ rows; identical to the Phase 7.4 evaluator with the seam off).
Raw files: `worstdir_capture.csv` and `worstdir_diff.txt` in this directory.

## Complete difference (63-file corpus × 5 profiles, all pages)

Affected rule codes: **`low-res-image` only.** No gray, 1-bit, or non-image rule changed.
Affected fixtures: **`phase7_images.pdf` page 3** (the 7.1 fixture's intentionally sheared
placements) and **`phase7_5_shear.pdf`** (the new purpose-built fixture). Every other fixture and
page — 61 files, 259 pages — is row-for-row identical.

| # | Fixture / page / profile | Old (seam off) | New (seam on) | Reason |
|---|---|---|---|---|
| 1 | phase7_images.pdf p3, all 5 profiles | `low-res-image`, ids `0;1` (Digital: `1`), "lowest 153 ppi" | same ids, "lowest **137 ppi**" | The page's sheared placements evaluate to a stricter worst-direction value (137 < 153). Both values are already below the threshold: same objects, no new/removed finding — the reported number is the truthful worst direction. |
| 2 | phase7_5_shear.pdf p1, Label flexo / Offset / Custom 300-200-1200 / Legacy-250 | no finding | NEW `low-res-image`, id `0`, "lowest 229 ppi" | The fixture's `sheared_crossing` placement: per-axis 313 ppi (clean today), worst-direction 229 ppi. Exactly the case D2 targets; the placement is sheared 30°. |
| 3 | phase7_5_shear.pdf p1, Custom strict (450 ppi) | ids `0;1;2`, "lowest 300 ppi" | ids `0;1;2`, "lowest 229 ppi" | All three placements already fired at 450; only the reported minimum becomes the truthful worst-direction value. |

## Classification against the approval envelope

* Approved: "correct stricter resolution findings for applicable sheared placements" — rows 1–3.
* Approved: existing-message improvements — none made; existing message wording is unchanged
  (zero churn; the `lowest` number inside the message is the evaluated resolution itself).
* Non-image findings: unchanged (diff contains no other code).
* Built-in profiles acquiring optional rules: none (the optional rules are seeded disabled and
  absent from the diff entirely — the capture-worstdir run keeps them disabled).

## Optional rules (separate from the seam)

`image-nonuniform-scale`, `image-16bit`, `image-mask-low-res` are seeded DISABLED in every
profile, resolve to disabled for legacy JSON, and never run in legacy limits mode: they produce
**zero findings** anywhere in the corpus diff (verified — the diff contains only `low-res-image`).
They emit findings only in dedicated tests and only when a profile explicitly enables them.

## Hand-computed cross-check (independent of the production implementation)

`sheared_crossing`: 100 px over |U| = |V| = 23 pt, axes at 30°.
Jacobian σ₁ = 1.3660254… (stable singular-value form), ppiU = ppiV = 7200/23 = 313.0435,
ppiMin = 313.0435/1.3660254 = **229.1637** — the fixture CSV pins 12 digits; the evaluator's
finding reports "229 ppi".
