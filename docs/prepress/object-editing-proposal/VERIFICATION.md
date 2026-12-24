# Verification plan, milestones, and decision gates

**Planning only. No tests or application changes are authorized by this document.**

## Milestones

| Milestone | Deliverable | Exit gate |
|---|---|---|
| M0 — Revised proposal and owner approval | Approve scope, UI semantics, ink-row availability, and spike boundaries. | Written authorization **before** any feasibility spike; no EPS/PS, QA2 or TIFF work. |
| M1 — Read-only operator identity and selected-object mapping feasibility | Map scanner observations to PDF operator events and Form invocation chains without editing files. | Unique supported path/text identity; truncation, ambiguity and stale selections fail closed. |
| M2 — Ink editing, DeviceN and per-ink overprint feasibility spike | Isolated fixture experiments: original-space CMYK/Separation/DeviceN tint operands, zero vs absent, OP/OPM and hypothetical individual plate-control encodings. | No silent spot conversion or flattening; explicitly determine whether any per-ink checkbox can be honest. Unsupported is a valid result. |
| M3 — Targeted PDF rewrite and shared-resource isolation spike | Temporary output with isolated operators/resources and Form instances. | Source unchanged, original spot resources preserved where promised, unselected identical colours and shared-Form uses unchanged. |
| M4 — Separation-plane verification and safety qualification | Reopen/rescan; process/spot plane deltas, knockout/overprint footprint, unsupported and malformed cases. | All expected deltas accounted for and unrelated plates/geometry/resources preserved; 32-test/23-golden baseline protected. |
| M5 — Final UI and production implementation specification | Freeze supported feature matrix, light/dark UI, errors and acceptance criteria. | Written owner GO; no implementation implied. |
| M6 — Production implementation (not authorized) | Code, tests, documentation and app qualification. | Requires **separate** owner authorization. |

Any failed M1–M4 gate is **NO-GO** for affected object-scoped features. Do not fall back to
color-value or bounding-box matching without changing the product label and obtaining
approval.

## Fixture matrix

Create deterministic PDFs with source hashes and independently inspectable content:

1. DeviceCMYK path: fill only, stroke only, fill+stroke; distinct fill/stroke colors.
2. Text: ordinary simple/CID fonts, fill, stroke, fill+stroke; text render modes that
   do and do not paint; ordinary text vs Type 3 exclusion.
3. Equal colors on different objects; same object color reused in unrelated areas;
   overlapping paths and clipping paths.
4. Graphics-state inheritance, nested `q/Q`, ExtGState dictionaries containing
   unrelated alpha/blend/soft-mask/line settings, and explicit OP/op/OPM changes.
5. A single Form XObject invoked more than once (different transforms and different
   page locations), and a Form shared across pages; edit only one invocation.
6. Nested Forms, recursive/cyclic references if valid, tiling patterns, shadings,
   image masks, annotations/widgets, soft masks, transparency groups, and Type 3
   programs to verify skip/fail-closed behavior.
7. Spot, DeviceN, process-plus-spot overlap, knockout/overprint interactions, and
   objects where fill and stroke overprint differ.
8. Multi-page documents, rotated/cropped pages, malformed content, scan truncation,
   and large object counts to exercise stale IDs, bounds, and rejection paths.
9. DeviceCMYK-only numeric edits, each C/M/Y/K component separately, process
   TAC below/above active-profile limit; fill vs stroke independence and
   mixed multi-object selections.
10. Single `/Separation` tint (including zero and 100%), multiple named spot
    components in `/DeviceN`, and combined C/M/Y/K + two or more spot
    components; compare original resource identities, names, ordered
    components, alternate colour spaces, tint transforms and NChannel
    attributes before/after.
11. White, varnish, die-line and ordinary named spots: overprint vs knockout;
    present 0% tint vs absent colourant; `/OP` and `/op` separately, shared
    `/OPM` 0 and 1 with nested `q/Q` and inherited ExtGState.
12. Exact same source colour on an unselected object and in a shared Form
    invocation on another page; attempted eyedropper copy across compatible
    and incompatible colour spaces; no-colour paint vs zero tint.
13. Unsupported ICCBased/Lab/Indexed/Pattern, shadings, damaged/recursive
    resources and malformed tint transforms; verify readable-but-not-editable
    display and fail-closed rewrite behavior.

## Required checks

### Selection/UI

- No selection; single selection; Ctrl-add/remove; select same color; change page;
  document reload; scan failure/truncation; Preview/After switch; stale asynchronous
  render completion.
- Same, mixed, missing-channel, present-at-zero and unsupported values are
  rendered accurately. Test Fill/Stroke/Both, No colour/Solid, disabled
  Gradient/Pattern placeholders, numeric bounds/precision, live swatch,
  eyedropper object identity, and Reset/Preview/Apply/Cancel.
- Exercise Light/Dark theme, text scaling, keyboard order, accessible exact
  ink names and fixed-footer compact dialog; verify process TAC warning
  uses **original** process values, not alternate CMYK for spot-only paint.
- Test single shared OPM selector (Preserve/0/1); there must be no separate
  fill/stroke OPM controls. Per-ink controls remain disabled/read-only until
  independently proven.
- Toolbar state does not follow hover. Disabled reasons are accessible and specific.
- Mixed values stay unchanged until explicit user input; pending edits target the
  original generation/page/object locators only.

### PDF rewrite safety

- Source file SHA-256 is identical before/after preview and Save As.
- Output is a new file; existing destination is rejected; failures remove unpublished
  temporary output.
- Untargeted object content, page count, page boxes, transforms, and resource behavior
  remain unchanged within defined operator-level invariants.
- Shared Form test: edited invocation changes; unselected invocations and other pages
  remain unchanged. If isolation cannot be proven, operation is rejected.
- Reopen and rescan output; verify original colour space and ordered colourants,
  requested tints, effective fill/stroke OP and **shared** OPM. Confirm
  alternate, tint transform and spot identity are preserved; prohibit
  silent spot-to-CMYK conversion.
- Test both Preserve and explicit On/Off for each OP channel and one
  Preserve/0/1 OPM,
  including inherited state, nested save/restore, and state reset boundaries.

### Composite and separation-plane verification

- Render before/after composites for visual regression, but do not treat composite
  equality as proof of overprint correctness.
- Extract all process and spot separation planes before/after at identical settings.
- Check expected target-ink additions/removals and expected non-target-plate changes
  where overprinting makes those changes intentional.
- Require exact plane equality for all unaffected areas/objects in deterministic
  fixtures; any allowed raster tolerance must be predeclared and limited to renderer
  effects, never used to excuse unexpected ink changes.
- Compare plate names, count, polarity, and per-plane pixel deltas; retain heatmaps
  and quantitative reports in evidence.
- Provide an expected-difference mask/ink table per fixture: CMYK tint change
  only on targeted process components; Separation/DeviceN changes only to
  intended spot/process plates; OP/OPM may intentionally change knockout
  footprints on other inks beneath the artwork. Verify present 0% vs
  absent-component behavior separately under OPM 0 and 1. No unexpected
  deltas outside affected artwork or on unselected shared-Form uses.
- Compare swatch RGB/ICC-soft-proof display to actual original PDF tint
  numbers and independently extracted separation planes; never accept RGB
  equivalence as plate equivalence. If possible cross-check a second
  interpreter/RIP for white/varnish/DeviceN per-ink claims.
- For the overprint-only fix-up, compare before/after plate footprint and verify
  no color components, geometry, opacity, blend mode, or unrelated ExtGState values
  changed.

## Risks and mitigations

| Risk | Mitigation / stop condition |
|---|---|
| Scanner object identity cannot be mapped to a PDF operator exactly. | M1 proof; no edits on ambiguity. |
| Shared Form edits leak to unselected instances/pages. | Instance and redirect only after fixture proof; otherwise exclude. |
| Fill/stroke overprint collapse or shared OPM misrepresented as two controls. | Extend model with independent effective OP and one shared OPM (or Unknown); Preserve default; qualify any operator-local override. |
| Per-ink OP checkbox implies nonexistent native PDF switch. | Leave read-only/disabled; M2 proves a faithful transformation or declares unsupported. |
| Spot/DeviceN tint edit loses colorant names, alternates or tint transforms. | Reuse original resource where possible, compare resources and ink planes; no implicit CMYK conversion. |
| Zero tint is mistaken for omitted colourant; process TAC uses spot alternate. | Tri-state per ink, TAC from actual process components only, M2 zero/absent fixtures. |
| Text spans/paint callbacks differ from source operators or render mode. | Restrict first scope; verify simple/CID text; exclude Type 3 and ambiguous text. |
| Patterns, shadings, transparency, images, annotations, clipping or masks are missed. | Explicit unsupported inventory and fail-closed behavior; no silent global edits. |
| Separation preview hides or misleads about overprint effects. | Inspect every plate and display expected plate changes. |
| Rewrite alters tags, resources, signatures, structure, or unrelated graphics state. | Operator-level preservation tests; report invalidated digital signatures; reject unsupported tagged/structured cases unless verified. |
| Stale selection/rule targets a different object. | Generation-bound locators; invalidate on any source or scan revision change. |
| MuPDF API/source behavior differs from deployed build. | Verify build-linked version and run compiled prototype against pinned MuPDF 1.28.7; do not rely only on headers. |
| UI implies broader support than rewrite can safely provide. | Per-object eligibility and precise skip counts; no blanket success message. |

## Final GO / NO-GO

**GO to production specification only if all are true:**

1. Owner has approved the feasibility work and later reviews M5; a separate
   authorization is required **before M6**, not as part of this proposal.
2. Supported object classes map one-to-one to paint operators in every fixture.
3. Shared Form invocation isolation demonstrably preserves every unselected use.
4. Original-space CMYK/spot values, fill/stroke OP and shared OPM survive
   read-back with Preserve semantics; no silent spot conversion.
5. Separation-plane results are explained and verified, including expected overprint
   footprints; no unexplained changes occur.
6. Unsupported/ambiguous cases consistently fail closed and are truthfully reported.
7. Preview and Save As never modify the source and output verification is mandatory.
8. Previously qualified Phase 8.4C **32/32 CTest** and **23 golden render
   cases** remain the later implementation baseline; golden reference SHA-256
   `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`
   is unchanged. This planning revision does not rerun QA or touch QA2.

**NO-GO** if any target cannot be uniquely mapped, any unselected content changes,
any plate delta is unexplained, or any unsupported case is silently rewritten.
Fallback options: ship a read-only persistent properties toolbar; retain the current
color-value Replace Color semantics with clearer wording; keep overprint editing
restricted to existing document-wide fix-ups until a safe object-edit model exists.
Per-ink overprint stays **NO-GO** unless a faithful, independently verified
representation is demonstrated; DeviceN editing may be separately deferred
without blocking ordinary CMYK/Separation candidates.

## Repository and qualification safeguards

At proposal revision: branch `phase8-print-export`, HEAD
`f59ba6ad721e186fefe761c98995a6d704eaef0c`, stable `main`
`60862ce5d03df3cbc061fe5349f06e6e8db1b055`. Only this untracked
planning package is in the working tree. The Phase 8.4C application report
records the clean fresh-checkout 32/32 result and 23 golden cases; the
approved golden reference file hash was checked unchanged, not regenerated.
No current tests were run, to avoid disrupting owner-operated QA.
Do not modify QA2, stable main, other worktrees, TIFF export, ICC conversion,
barcode development or existing fix-ups. No production code, dependencies,
merge, push, tag, release, or Phase 8.5 EPS/PostScript work is authorized.
