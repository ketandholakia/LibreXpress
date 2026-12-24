# Merge one ink into another: specification

Date: 2026-12-24
Status: **stages 1 and 2 approved by the owner on 2026-12-24 and implemented.** Stages 3 and 4 are not approved.
`ROADMAP.md` is unchanged.

**Merge ink moves everything printed in one spot ink onto another spot ink, across the whole document, and
removes the first ink.** Example: a file has `Brand Red` and `PANTONE 485 C`, the job will print only
`PANTONE 485 C`, and every `Brand Red` object must move to that plate at the same tint.

## 1. Sources

This specification is based on ISO 32000-2, the MuPDF 1.28.7 public headers and the existing LibreXpress code.
Merging inks is a common prepress operation. This document contains no code, internal names or decompiled output
from any other product, and none may be used to implement it.

ISO 32000-2 clauses used: 8.6.6.4 (Separation), 8.6.6.5 (DeviceN), 8.6.7 (overprint control), 11.3.5.2
(separable blend modes), 11.7.3 (spot colours and transparency) and 7.10 (functions).

## 2. Terms

| Term | Meaning |
|---|---|
| Source | The ink being removed. There can be several. |
| Target | The ink that receives the artwork. It must already be in the document. |
| Tint | Amount of ink, 0 to 1. In Separation and DeviceN spaces 0 is no ink and 1 is solid. |
| Plain spot colour | A `Separation` colour: one ink. |
| Mixed colour | A `DeviceN` colour: several inks in one object. |
| Definition | An ink's alternate colour space and tint transform. It controls the preview, not the plate. |

## 3. What exists today

The **spot-mapping** fix-up (`FixupSelection::spotNames`) renames Separation inks. `checkSpotMappingConflicts`
stops it, correctly for a rename, in these cases:

- the source and target have different definitions, which is normal for two genuinely different inks;
- the source or the target appears in any DeviceN colour space.

Merge ink covers those cases. It is a separate operation. Spot mapping stays as it is, for fixing two spellings
of the same ink.

## 4. Scope

| Artwork | Stage 1 | Stage 2 | Stage 3 | Stage 4 |
|---|---|---|---|---|
| Plain spot fills, strokes and text | Yes | Yes | Yes | Yes |
| Mixed colours in fills, strokes and text | Refuse | Yes | Yes | Yes |
| Axial and radial gradients | Refuse | Refuse | Yes | Yes |
| Images | Refuse | Refuse | Refuse | Yes |
| Function-based and mesh gradients (types 1, 4 to 7) | Refuse | Refuse | Refuse | Refuse |
| Tiling patterns, Type 3 fonts, soft masks, annotations | Refuse | Refuse | Refuse | Refuse |

**Refuse** means: if a source ink is used there, write nothing, and name the ink, the kind of artwork and the
first page. A merge that leaves some artwork on the source ink still needs the extra plate, so a partial result is
not useful. Artwork of these kinds that does not use a source ink does not block the merge.

Out of scope:

- process inks (Cyan, Magenta, Yellow, Black) as source or target, including `Separation /Cyan`;
- the special colourants `/All` and `/None`;
- merging only selected objects. Selected-object rewriting is NO-GO in `ROADMAP.md`;
- adding a new ink. Use spot mapping to rename an ink to a name the document does not use.

## 5. Rules

### 5.1 Request

- Names match exactly and are case-sensitive, as in spot mapping.
- Several sources can go to one target, and one request can have several targets.
- Refuse a source equal to its target, a source listed twice, and a target that is also a source (`A → B`,
  `B → C`). Do not resolve chains automatically.
- Refuse when the source or target is missing from the document.
- Refuse when the same ink name has conflicting definitions. The existing fingerprint check can be reused for each
  name. Source and target definitions **may** differ from each other.

### 5.2 Plain spot colour

Replace the source's colour space with the target's Separation space. Keep the tint exactly. A 40% source tint
becomes a 40% target tint. There is no adjustment for a lighter or darker target ink.

Selecting a Separation or DeviceN space without setting a tint means full tint (1) for every ink. Rewriting only the
colour space keeps that meaning, for plain and mixed colours.

If the target occurs only in mixed colours, take its Separation definition from the DeviceN `Colorants` dictionary.
If there is none, refuse.

### 5.3 Mixed colour

For source tints `s1 … sn` and target tint `t` in the same colour:

```
result = 1 − (1 − t) × (1 − s1) × … × (1 − sn)
```

A missing ink counts as 0, so an object with only the source keeps its tint. The order of the sources makes no
difference, and the result never goes above 1. Applied to tints, this is what a Multiply blend of the two inks gives,
because the PDF blend formulas work on the additive complement of a subtractive tint.

| Source | Target | Result | Simple addition |
|---:|---:|---:|---:|
| 0.40 | 0.00 | 0.4000 | 0.40 |
| 0.25 | 0.25 | 0.4375 | 0.50 |
| 0.50 | 0.30 | 0.6500 | 0.80 |
| 0.80 | 0.60 | 0.9200 | 1.40, not valid |
| 1.00 | 0.20 | 1.0000 | 1.20, not valid |
| 0.50 and 0.50 | 0.50 | 0.8750 | 1.50, not valid |

Rewrite the colour space as follows:

1. **Only the source is present:** put the target's name in the source's position.
2. **Both are present:** remove the source from `Names`, write the result in the target's position, and drop the
   source operand. The number of operands goes down.
3. **One ink is left:** write the target's plain Separation space instead of a one-ink DeviceN.
4. **Attributes dictionary:** remove the source from `Colorants` and make sure the target is there. Remove the source
   from `MixingHints`. Refuse if the source or target is listed under `Process`.

### 5.4 Preview colour of a mixed colour

The old tint transform describes the source ink, so a rewritten DeviceN needs a new one. This changes the on-screen
colour only. Plates come from the ink names and tints.

- Support a DeviceCMYK alternate for both the DeviceN space and the target. Refuse others.
- For each C, M, Y and K component, combine two values with the formula in 5.3: the old transform with source and
  target set to 0, and the target's own CMYK at the new target tint.
- Write a sampled (Type 0) function. Use the largest odd grid, from 17 down to 3 samples per ink, whose data is at most
  1 MiB. Refuse if even 3 samples per ink is too large.
- Cache by original colour space, so that a repeated mix gets one new definition.

### 5.5 Graphics state and clean-up

- Keep overprint (`OP`, `op`, `OPM`), alpha, blend mode, clipping, stroke settings and geometry unchanged.
- After the merge, the source name must not appear in any resource reachable from a page. An unused definition can
  still produce an empty plate.
- Refuse if a halftone dictionary has an entry for the source ink. Dropping it silently could change screening.
- A Form that inherits its colour from the page is a known hazard here. If a colour space loses an operand and a Form
  sets operands without selecting a colour space first, refuse.

## 6. Overlapping objects

Moving two inks to one plate can lose ink where separate objects overlap. On separate plates an overprinting object
leaves the ink below it. On the same plate it replaces it.

| Situation | Before (source / target plate) | After | Expected by 5.3 | Outcome |
|---|---|---|---|---|
| Objects do not overlap | 0.50 / 0 | 0.50 | 0.50 | Accept |
| Source knocks out target | 0.50 / 0 | 0.50 | 0.50 | Accept |
| One object uses both inks | 0.50 / 0.30 | 0.65 | 0.65 | Accept |
| Source at 0.50 multiplies over target at 0.30 | 0.50 / 0.30 | 0.65 | 0.65 | Accept |
| Solid source overprints target at 0.30 | 1.00 / 0.30 | 1.00 | 1.00 | Accept |
| Source at 0.50 overprints target at 0.30 | 0.50 / 0.30 | 0.50 | 0.65 | **Refuse** |
| Mixed colour with 0 source overprints target at 0.30 | 0 / 0.30 | 0 | 0.30 | **Refuse** |
| Solid source at 50% opacity over solid target | 0.50 / 0.50 | 1.00 | 0.75 | **Refuse** |

The refusal names the page and position and says: *"Brand Red overlaps PANTONE 485 C here. Merging them would change
the printed result."*

## 7. Verification

The staged PDF is reopened and checked before it is published through `publishVerifiedPdf`, following
`PDF_PUBLICATION_CONTRACT.md`.

**The current merge check cannot be reused as it is.** `compareMappedPlates` expects a merged plate to be the per-pixel
*maximum* of its inputs. For a mixed colour with 0.50 and 0.30 it expects 0.50, but the correct result is 0.65, so
it would reject correct output. Add a separate comparison that uses 5.3. Do not change the existing function, because spot
mapping relies on it.

On every page:

1. The source plates are gone, and no plate has been added.
2. Every other plate, process and spot, matches the original exactly.
3. The target plate equals the 5.3 result calculated per pixel from the original source and target plates. Allow a
   difference of 2 levels out of 255 where at least two of these plates have ink, for 8-bit rounding. Allow 0
   elsewhere.
4. Render both files with **antialiasing off** for this check. On a soft edge between a source object and a target
   object, each plate holds part of the pixel, and 5.3 does not describe that. `extractPage` has no such option today.
   The export rasteriser already renders without antialiasing.
5. Page count, page boxes, object count, geometry, overprint, alpha and blend mode are unchanged.
6. A resource scan finds no source name.

Images (stage 4) also need a check on decoded samples, because a scaled render averages pixels before the comparison.

## 8. Program structure

- New files `core/InkMerge.h` and `core/InkMerge.cpp`, Qt-free, with a read-only preview and an apply step.
- MuPDF's `color_rewrite` callback receives the colour space, the operand count and the operands, and can change all
  three. That covers stages 1 and 2. It is also called with an operand count of 0 when a colour space is selected
  without a tint; see 5.2. `shade_rewrite` and `image_rewrite` exist for stages 3 and 4, but each needs a
  spike before the stage is approved.
- Use the existing resource limits, cancellation token and source-file identity checks.

```cpp
struct InkMergeRequest {
    std::map<std::string, std::string> sourceToTarget;  // exact names
};
struct InkMergeReport {
    int plainColours = 0;                // Separation colour settings that will move
    int mixedColours = 0;                // DeviceN colour settings that will be rewritten
    int combined = 0;                    // mixedColours where two or more tints are combined
    std::vector<std::string> blockers;   // empty = can be applied
    std::vector<std::string> warnings;
};
bool previewInkMerge(const std::string& input, const InkMergeRequest&, InkMergeReport*,
                     std::string* error, const CancellationToken& = {});
```

The apply function takes the same request plus the output path, expected `FileStat`, `IFileOps` and
`PdfPublishResult`, as `applyFixups` does.

## 9. User interface

- Right-click a spot ink in **Separations** > **Merge into another ink…**
- The dialog shows the source, a list of the other spot inks, both swatches and the preview counts.
- It says: *"Every Brand Red object on all pages will print in PANTONE 485 C at the same tint. Brand Red will be
  removed."*
- If there are blockers, list them and disable **Merge**. Do not offer a partial merge.
- If either ink is a die line or other technical ink (`isDielineSpot`), ask first, as spot-to-CMYK does.
- The merge appears with the other pending changes, and in **After** and **Save**. The controls are keyboard-accessible
  and have accessible names.

## 10. Acceptance tests

Existing files can cover part of this: `phase3_spot_merge.pdf`, and in `testdata/oe2_inks/`, `multi_spot.pdf`,
`nchannel.pdf`, `different_definitions.pdf`, `similar_names.pdf` and `special_all.pdf`. Create the rest with
`testdata/generate_ink_merge.py`.

| ID | Stage | Case | Expected |
|---|---|---|---|
| IM-01 | 1 | Two spots with different definitions, tints 0, 0.4 and 1 | Tints kept, source plate gone |
| IM-02 | 1 | Fill, stroke and text, on two pages and in a Form | All moved |
| IM-03 | 1 | Source and target names differ only in case | Only the exact source moves |
| IM-04 | 1 | `A → B` with `B → C`; `A → A`; missing ink | Refused, no file written |
| IM-05 | 1 | Process ink, `/All` or `/None` as source or target | Refused |
| IM-06 | 1 | One source name with two definitions | Refused |
| IM-07 | 1 | Source at 0.50 overprints target at 0.30 | Refused, with page and position |
| IM-08 | 1 | Solid source overprints target at 0.30 | Accepted |
| IM-09 | 1 | Source and target objects share an edge | Accepted, no false edge difference |
| IM-10 | 1 | Source used in a gradient, image, pattern or annotation | Refused, naming the artwork |
| IM-11 | 1 | Source defined but not used | Definition and empty plate removed |
| IM-12 | 1, 2 | Colour space selected, no tint set, then painted | Full tint on the target plate |
| IM-13 | 2 | Mixed colour with only the source | Renamed, tint kept, new preview colour |
| IM-14 | 2 | Mixed colour with both: every row of the table in 5.3 | Matches the table |
| IM-15 | 2 | Two inks reduced to one | Plain Separation space written |
| IM-16 | 2 | Two sources into one target, in either order | Same result |
| IM-17 | 2 | NChannel attributes; source under `Process` | Updated; refused |
| IM-18 | 2 | Mixed colour with 0 source overprints target | Refused |
| IM-19 | 2 | Form sets operands on an inherited colour space that shrinks | Refused |
| IM-20 | All | Cancel at each step; source file changed during the merge | No output, original unchanged |
| IM-21 | All | Run the same merge on the output | Refused: source ink not found |

Also add a mutation test: replace the 5.3 formula with addition, then with maximum. IM-14 must fail both times.

## 11. Decisions for the owner

Decisions 2 to 4 are open. Until they are decided, leave those features out.

1. **Approve stage 1 only, or stages 1 and 2 together?** **Decided 2026-12-24: stages 1 and 2 together.**
2. **Should users be able to accept an overlap that changes the print?** Recommended: not in the first version.
3. **Should merges be saved in preflight profiles?** Recommended: later, together with repeatable action lists.
4. **Should a merge offer a tint adjustment,** for example 100% to 80%? Recommended: later, as a separate option.
