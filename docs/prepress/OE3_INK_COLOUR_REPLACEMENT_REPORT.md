# OE-3 — ink-based Replace Matching Colour

Starting checkpoint: `0c6450d5045172958aefcf0e155c3761bd8251cd`.
The owner visually accepted OE-1, OE-1A and OE-2 and authorized OE-3,
including the replacement-specific scope and publication fixes. This
report covers only `feature/object-ink-editing`.

**Automated gates passed; ready for owner visual acceptance.** Production
and tests were qualified at `108ef644b8d8c42362b3b5769260fab7fbf5ff29`.
The subsequent evidence commit contains documentation, captures and logs.

Reviewable commits: `dd5cd58` baseline audit and OE-2 acceptance;
`0c5a4ec` replacement model, engine and verified publication;
`ac0d74c` editor and application integration; `c495f4d` ambiguous-source
guard and semantics; `108ef64` original/preview context regression fix.

## Implementation

- Edit, Properties → Ink Components and the Colours on page context menu
  open one compact editor. The existing `Ctrl+R` action/shortcut is
  unchanged. Source fill/stroke selection is independent of the target
  channels. The editor reads existing scan and inventory data, with
  numerical inputs and proof swatches driven by the active CMYK display
  transform. The inspector is still read-only.
- Explicit DeviceCMYK settings in page streams are matched per component
  in both channels across all pages. The strict editor pass protects
  auxiliary streams by disabling recursion. Recursive legacy alternate
  spot conversion is still available as a separate document-wide command.
  Page scope is disabled for shared-resource safety.
- Apply adds a pending rule, and the existing asynchronous Before/After
  generates a temporary PDF from the pending list. Reset and Cancel keep
  existing rules. The same draft cannot append a rule already covered by
  an earlier identical-source rule. Render/preview/page context
  invalidation and source identity checks block stale work.
- Save As uses the existing output transaction with no-replace commit,
  after reopening the staged PDF and checking page boxes and actual page
  interpretation. Source aliases, existing output, and publication-time
  collisions cannot be overwritten.

The full matrix, tolerance, source/fallback and graphics-state boundaries
are in [Colour replacement semantics](COLOUR_REPLACEMENT_SEMANTICS.md).
The pre-production audit is in
[OE3_COLOUR_REPLACEMENT_ENGINE_AUDIT.md](OE3_COLOUR_REPLACEMENT_ENGINE_AUDIT.md).

## Changed-file inventory

| Area | Files |
|---|---|
| Matcher and publication | `core/ColorReplace.{h,cpp}`; reuses `core/export/ExportOutputTransaction` and `ExportFileOps` without modifying them |
| Model and scan qualification | `core/ColourReplacementEditorModel.{h,cpp}`, `core/InkComponentModel.{h,cpp}`, `core/ObjectScanner.cpp`, `core/ObjectModel.h`, `core/ImageInspection.h` |
| UI and integration | `app/ui/dialogs/InkColourReplacementDialog.{h,cpp}`, `app/ui/widgets/InkPresentation.h`, `app/ui/widgets/InkComponentInspector.cpp`, `app/ui/panels/{FixupsPanel,ObjectPropertiesPanel}.{h,cpp}`, `app/MainWindow.{h,cpp}` |
| Test targets | `CMakeLists.txt`, `core/tests/oe3_replacement_test.cpp`, `app/tests/oe3_replacement_ui_test.cpp` |
| Records | This report, audit and semantics above; `ROADMAP.md`, `OBJECT_PROPERTIES_AND_INK_MANAGEMENT_PLAN.md`, `INK_COLOUR_EDITOR_UI_SPEC.md` under `docs/prepress/`; `spikes/evidence/oe3_ink_colour_replacement/` |

## Qualification design

The core regression constructs two independent PDF programs: one with
source operands and one with authored expected destination operands.
The test reopens the published output and compares scanner observations,
page/paint geometry and effective OP/op/OPM/alpha. It compares composite
and named plate bytes against the expected program, and checks differences
from Before fall in authored affected regions. The programs include
shared/nested Forms, clip paths, Multiply, luminosity masking, text,
annotations, spot case and resource-definition conflicts, a tiling
pattern, a shading and an image. Separate negatives exercise the
shared-Form page request, source aliases, existing output, a just-in-time
publication collision, failed output verification and cancellation.

The UI regression exercises the real action registry, Properties entry,
pending-rule list, source swaps, invalid and fractional edits under a
comma-decimal locale, selection/viewport stability and asynchronous
Before/After. Offscreen Qt tests cover keyboard and accessible names;
they are not actual Windows desktop or assistive-technology checks.

## Focused results and measurements

The core and UI gates passed on the local Release build. The core test
replaced nine explicit colour settings on two pages, found byte-exact
matches to the authored composite and all plate planes, and verified
unchanged source SHA-256. It also checked cancellation, the late writer's
contents, existing files and a source hard link. Its single syntax warning
is from the intentional missing-resource negative.

| Sample | Observed result |
|---|---:|
| MainWindow command to offscreen modal, including initial source data | 5.45–8.12 ms |
| Standalone open with scanned source and 1,001 cached named inks | 154.08 ms |
| 200 synchronous numeric edit and ICC swatch updates | 11.17 ms total |
| 10,000 Qt-free rule constructions | 0.79 ms total |
| Two-page authored fixture, staged/reopened/verified save | 31.72 ms |
| Four Before/After and reopen/cancel cycles | 1,448 ms total; working set grew 23,000 KiB |

These are single offscreen runs. The preview interval includes one
completed generation, cached reuse, and viewer rendering and dialog
transitions; the test also supersedes an earlier request. The working-set
delta includes Qt and both original and cached preview rasters, not
retained allocations attributed to the dialog or a peak/leak measurement.
Large-document latency, physical proofs and real-desktop interaction are
outside this measurement.

Sixteen labelled captures, sizes and hashes are enumerated in
`spikes/evidence/oe3_ink_colour_replacement/capture_inventory.json`. See
`ui/offscreen_selected_fill.png`, `ui/offscreen_explicit_stroke.png`,
`ui/offscreen_live_proof_sum.png`, `ui/offscreen_dark_narrow_inventory.png`,
`ui/offscreen_unsupported_spot.png`, and
`ui/offscreen_existing_{before,after}_view.png` in that directory. The
canvas-only before/after opening captures are byte-identical.

## Release and regression gates

| Gate | Local | Clean detached checkout |
|---|---:|---:|
| Release build | Passed, 1,925 s | Passed, 2,292.3 s |
| Serial CTest | 39/39, 296.50 s | 39/39, 300.25 s |
| Rendering goldens | 23/23 | 23/23 |
| Scanner equivalence | 10,634 checks, zero failures | 10,634 checks, zero failures |
| OE-2 fixture SHA-256 | 40/40 unchanged | 40/40 unchanged |

All 37 baseline targets and both new OE-3 targets passed. The full runs
include existing replacement/spot-conversion tests, workspace, accessibility,
and image metadata with its JPX concurrency checks. Builds ran serially
relative to one another. Both Ninja graphs assign 166 compile edges to
depth 4 and 58 link edges to depth 1; target-specific counts and full logs
are under `spikes/evidence/oe3_ink_colour_replacement/`. The UI capture
test deliberately attempts to open a missing file; the MuPDF diagnostic
in the test output belongs to that negative case.

The golden reference remains
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
The detached source remained clean at the qualified checkpoint.

Owner build: `D:\ketan\github\pdffix_objectedit_deps\oe1\LibreXpress.exe`
(`3A5AE17B9CF465DB13184668E969BF24B4AE0483C3450CEE0727DA53A7780DD5` SHA-256).

## Owner visual checklist

1. Open a DeviceCMYK fixture in Before, select one fill or stroke, and
   open Replace Matching Colour from Edit and Properties. Verify the
   selected paint is the source sample and the workspace stays put.
2. Select combined fill and stroke observations and verify neither
   channel is silently chosen. Select mixed paint within a single
   channel and verify Apply is unavailable.
3. Type fractional percentages in your locale; test invalid paste,
   Reset, Cancel, and the live ICC proof swatch. Verify above-limit is an
   informational nominal sum warning. Check zero, absent, technical ink
   names and unsupported spot/DeviceN values.
4. Verify document scope, both-channel targeting, the matching tolerance,
   and Preserve OP/OPM. Use Apply rule → After → Before, and verify a
   second Apply for the same source does not create a duplicate.
5. Try an occupied Save As name, then a new filename. Verify the original
   remains open and unchanged, and reopen and inspect the saved copy.
6. Review Light, Dark, System, narrow content scrolling, tab/shift-tab
   travel and reachable action buttons on your desktop.

## Remaining gates

OE-3A is needed before offering same-Separation tint changes. It needs
exact resource/transform identity, shared-use handling, and independent
spot/technical plate comparisons. The closed M1/M1A/M1B selected-object
research stays closed. OE-4 remains blocked on OE-3 owner visual
acceptance and separate approval; it would add detailed plate differences,
not change the meaning of a selected paint sample.
