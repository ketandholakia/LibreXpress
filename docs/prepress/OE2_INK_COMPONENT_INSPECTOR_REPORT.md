# OE-2 — read-only Ink Component Inspector

**Implemented; automated gates passed within the qualified boundary.
Owner visual acceptance pending. Stop before OE-3.**
OE-1/OE-1A owner visual acceptance was explicitly confirmed in the OE-2
authorization. Exclusive coding ownership of
`D:\ketan\github\pdffix_objectedit` was confirmed by the owner.

Starting HEAD: `e4d254a`, clean `feature/object-ink-editing`.
Production implementation/test checkpoints:

| Commit | Purpose |
|---|---|
| `893e250` | Baseline, owner authorization/ownership and API audit |
| `66e99bf` | Qt-free component model, states and native metadata contract |
| `de70b88` | Owned scanner metadata and independent fixtures |
| `fa27631` | Properties inspector, integration, tests and build targets |
| `9cf7ba0` | Qualification, source fixtures, context guards and performance harness |
| `b8a80e4` | Idle-aware open tests, exact-name row lookup and unsupported-state guards |
| `c3118b3` | Windows offscreen font setup for readable evidence |
| `cdd68e1` | Reserved process identity in a Separation; independent 40th fixture |
| `25ac06a` | Missing OP metadata stays Unknown; unknown class stays distinct from unsupported |
| `661c869` | Canvas regression also checks global origin and displayed page/pan rectangle |

Final production implementation is `25ac06a`; final test HEAD is
`661c869`; documentation/evidence commit
follows. No production code changed for the final font setup correction.
Approved golden manifest SHA-256:
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
No golden regeneration, PDF editing, dependency installation, publishing,
merging, pushing, tagging or packaging is part of OE-2.

## Architecture and audit

Full audited API/semantics:
[`INK_COMPONENT_INSPECTION_SEMANTICS.md`](INK_COMPONENT_INSPECTION_SEMANTICS.md).
MuPDF source/header version: **1.28.7**; actual linked engine creation and
callback fixtures are checked by `ink_component_scanner_test`.

New immutable `ObservedColorSpace` snapshots preserve exact ordered decoded
colourant names, runtime classification, component count and scan-local
definition identity. Existing `ObjColor::comps` supplies native callback
values. Legacy matching/display fields are unchanged. Runtime spaces are
retained only during a scan to prevent pointer-reuse aliases, then dropped;
only owned strings/values and numeric identity tokens leave the scan.
No MuPDF pointer is retained in a UI snapshot.

`InkComponentModel` reuses OE-1 context/selection validation. It records
selected observation IDs, rejects stale/duplicate/invalid/truncated inputs,
and keeps fill/stroke observations independent. It never constructs source
operator addresses or automatically pairs combined-paint callbacks.

Inventory is an adapter over the existing `PageSeparation::planes`, not a
new inventory subsystem. The scope is labelled **current-page cached
rendered inks, possibly partial, not document-wide**. Selection or the
inventory toggle does not trigger an all-pages scan.

## Implementation inventory

| Area | Files |
|---|---|
| Qt-free metadata/model | `core/ObservedColor.h`, `ObjectModel.h`, `ObjectScanner.cpp`, `InkComponentModel.{h,cpp}` |
| UI | `app/ui/widgets/InkComponentInspector.{h,cpp}`, `app/ui/panels/ObjectPropertiesPanel.{h,cpp}`, `app/MainWindow.cpp` |
| Tests | `core/tests/ink_component_model_test.cpp`, `ink_component_scanner_test.cpp`, `app/tests/ink_component_inspector_test.cpp`, extended `oe1a_properties_panel_test.cpp` |
| Build | `CMakeLists.txt`: three new test targets; explicit Ninja compile=4/link=1 pools |
| Fixtures/performance | `spikes/oe2_ink_component_inspector/`, `testdata/oe2_inks/` |
| Docs/evidence | This report, semantics/spec/plan/roadmap updates, `spikes/evidence/oe2_ink_component_inspector/` |

Existing fix-ups, colour replacement, TIFF export, separation rendering,
ICC conversion algorithms, hit testing and image/JPX locking are not
changed. Scanner equivalence and golden gates remain mandatory.

## Colour-space qualification boundary

| Space / paint | Implemented boundary |
|---|---|
| Observed explicit DeviceCMYK | Four observed native components including present zeros; complete nominal process sum; ICC-managed display preview when existing transform available |
| Separation | Exact decoded name and observed native tint; exact reserved process names retain process identity; no alternate-CMYK values or fabricated four-component sum |
| DeviceN | Ordered exact names/native values and definition identity; exact canonical process names follow audited MuPDF semantics; sum only with four unambiguous valid process components |
| NChannel | Observed DeviceN components only; original NChannel subtype/attributes unavailable, never asserted |
| All / None | Explicit special colourants, not ordinary spot inks; no inferred absent plates/process sum |
| DeviceRGB | Native observed values, not process ink percentages |
| DeviceGray | Native observed value; not a verified Black plate |
| ICCBased / CalRGB / CalGray | Original subtype not always recoverable; production scanner's existing ICC-disabled policy can substitute device spaces; label observed runtime space only |
| Lab | Native observed components if retained; no process ink inference |
| Indexed | Runtime indexed components if retained, otherwise observed expanded base values; no original-index claim after expansion |
| Pattern | Tile-contained child paints reject uniform pattern-tint inspection; expanded child observations outside a tile remain only callback observations, not a uniform source-pattern colour |
| Shadings / images / masks | Uniform ink inspection unsupported; no pixel sampling; existing image Properties remain |
| Missing/malformed metadata | Unknown/unsupported reason, not a fabricated zero |

This is **not original lexical operand inspection**. MuPDF may clamp
malformed operands or repair invalid colour spaces before painting. OE-2
rejects invalid counts/nonfinite/out-of-range ink values which reach it;
it cannot recover pre-interpreter values. Original resource dictionaries,
tint-transform editing and source-space locators are outside scope.

## Component and multi-selection semantics

Known zero means a component was present at zero. Absent is used only where
the observed ink space proves absence. Missing channel observations are
not paired with the opposite channel. Unknown, Unsupported, Not applicable,
Mixed and Mixed presence remain explicit.

Compatible equal values remain common; unequal values become Mixed.
Presence in only some observations is Mixed presence. Different named
space definitions with identical displayed names remain separate mapping
rows, with unavailable common values. Matching names, RGB colours,
alternates or bounds do not establish mapping equivalence. No averaging.
Applicable observation counts and mapping/native indexes are available in
row tooltips.

The process sum is computed per eligible observation, then aggregated.
It does not add values from different objects. Spots, white, varnish,
technical colourants and Separation alternates never contribute.
Incomplete DeviceN process mapping has no complete sum. A common sum may
be shown even when individual component values differ, but a common
tint-dependent preview is withheld in that case.

The existing active preflight profile supplies the informational threshold.
Above-limit text is not a new official finding. It is a nominal component
sum, not final page TAC: overlap, transparency, overprint, ICC conversion
and rendering/RIP conditions can change final coverage.

## UI, swatches and overprint

The new collapsible **Ink Components** section occupies OE-1A's existing
Properties extension point inside its scroll area. It adds no dock/top bar.
Fill/Stroke uses the existing keyboard-accessible `SegmentedControl`.
The inventory checkbox switches present-only/all-cached-inks views.
Tint cells are read-only; full exact names, availability and native/mapping
indexes have accessible text/tooltips. Invalid UTF-8 name bytes are escaped
losslessly rather than collapsed into visually identical replacement text.

Swatches distinguish:

1. ICC-managed solid process **identification** colours.
2. Cached spot **identification** colours labelled approximate,
   alternate-derived (not the observed paint tint).
3. Tint-dependent DeviceCMYK **paint preview** through the existing display
   transform, distinct from rendered composite artwork.

Unavailable swatches use neutral semantic hatching/borders, not guessed RGB.
White/varnish retain names and visible borders. No RGB-to-tint inversion or
new colour conversion algorithm is introduced.

Only OE-1's observed channel OP and one shared OPM are displayed. Unknown,
Mixed and Not applicable remain truthful. No per-ink overprint controls,
knockout predictions, graphics-state modifications or editing actions exist.

## Regression, performance and evidence

All 34 prior CTest targets are retained and three OE-2 targets added.
The extended OE-1A matrix also changes Fill/Stroke, inventory mode and
section expansion while comparing canvas geometry, global canvas origin,
displayed page rectangle (including pan offset), zoom, visible bounds and
active dock tabs across hidden, visible and tabified states. This retains
the earlier assertions and strengthens them; a fully visible page cannot
silently move merely because its clipped visible-image rectangle is unchanged.

| Final gate | Result / evidence |
|---|---|
| Local Release build at `661c869` | Passed; `release_build.log` |
| Local serial CTest | **37/37 passed**, 212.36 s; `ctest.log` |
| Clean committed fresh-checkout Release build | Passed; initial independent full build plus final rebuild at `661c869`; `fresh_release_build.log`, `fresh_final_rebuild.log` |
| Fresh-checkout serial CTest | **37/37 passed**, 122.91 s; `fresh_ctest.log` |
| Model / real-callback / inspector / canvas tests | Passed standalone and/or in both final full suites |
| Scanner equivalence | **10,634 checks, zero failures**; 63 files / 261 pages / 16,440 legacy objects identical in image-detail modes, zero generated inputs skipped; `scanner_equivalence.log` |
| Image metadata / JPX concurrency | Passed in both full suites; existing 8-thread separate-engine and 4-thread shared-engine checks retained |
| Workspace / layout / accessibility / UI smoke / image inspection | Passed in both full suites |
| Golden rendering | **23/23 passed** standalone and in both full suites; `golden.log` |
| Golden SHA-256 | Required `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` unchanged; `golden_sha256.log` |
| Input fixture integrity | **40/40 source PDF hashes unchanged**; `fixture_integrity.log` |
| Build resource controls | Generated Ninja compile pool **4**, link pool **1**, 161 compile / 56 link attachments in both builds; pool logs |

The separate verification checkout/build are
`C:\Users\Ketan\AppData\Local\Temp\opencode\oe2_fresh` and
`C:\Users\Ketan\AppData\Local\Temp\opencode\oe2_fresh_build`.
It began as a new clean checkout/full build and was advanced through
committed corrections to `661c869`, rebuilt independently and fully tested.
No primary-worktree object cache was copied. Its tracked worktree is clean.
Builds and full test suites did not overlap.

Representative capture measurements: view **586×1631**, zoom **0.237**
(rounded log value), full visible image **2400×2400** at (0,0), displayed
page **(8.8,531.3), 568.4×568.4**, global view origin **(538,74)**.
All compared fields stayed unchanged. Inspector-only canvas PNGs are also
byte-identical, SHA-256
`F9157C74C0CB77201B28D9368488904801E94A7A0933179CCB56692FEAFDCC30`.
These are offscreen negotiated-layout measurements, not desktop dimensions.
The absent-file warning in `canvas_capture.log` is intentional failed-open
coverage, not a failing gate.

Deterministic fixtures: **40 PDFs**, authored independently of production
extraction, with declared expectations and SHA-256 manifest. They include
process, multi-spot/process+spot, white/varnish/technical, long/escaped/case
names, All/None, native spaces, text, images/masks, pattern/shading,
inheritance/OPM and malformed/repaired inputs. Unsupported/repair cases
are not promoted to source-space support.

Performance methodology distinguishes synthetic model/layout refresh
measurements from the representative scanner-equivalence workload and
from total allocator/working-set peaks. No performance acceptance claim
is made from small fixtures alone.

### Measured performance and memory

| Measurement | Observed result | Boundary |
|---|---|---|
| 10,000 single-selection model summaries | 52.81 ms total (~5.28 µs each) | Synthetic four-component paint plus small inventory; not large-PDF throughput |
| 100 summaries, 1,000 equal selected observations each | 239.56 ms total (~2.40 ms each) | Synthetic compatible selections; not worst-case incompatible DeviceN |
| Incremental snapshot handles | 32 bytes/object | Two `shared_ptr` handles; excludes metadata/control blocks, pattern flag/padding and allocator overhead |
| 40 real fixture first scans | 5.354 ms total, 66 observations | Tiny authored files; excludes document loading |
| Estimated owned snapshot metadata across those scans | 11,784 bytes | Sum over fixtures, not simultaneous live memory or allocator peak; excludes scan-local maps/retained MuPDF definitions |
| Accepted OE-1A scanner-regression workload, median of 5 | 1412.29 ms; peak working set median 13,307,904 bytes | Existing accepted `f03e972` build (code baseline accepted at `e4d254a`) |
| OE-2 same scanner-regression workload, median of 5 | 1387.19 ms; peak working set median 13,549,568 bytes | +241,664 bytes (~0.23 MiB); small wall-time variation is not proof of a speedup or a speed/heap SLA |
| 1,007-entry cached-inventory UI refresh | 54 ms | Synthetic layout/model update, includes event settling; not a production-PDF latency guarantee |

Final raw comparison is `performance_qualified.json`, five serial alternating runs per
binary. Both reported **10,634 checks, zero failures**, including the
unchanged 63-file frozen scanner baseline and the Phase 7 metadata/shear
mode checks. The comparison includes load/scan/serialization/hit probes and
program overhead, not isolated scanner CPU. Cold-cache effects, other
machine activity, OS paging and run variance limit any causal attribution.
The earlier `performance.json` run is retained as historical measurement;
its different timings/working sets illustrate this variance, not an
additional qualification claim.
Memory is OS process peak working set sampled through Windows APIs, not
private heap allocation or retained-metadata-only bytes.

The large-inventory UI measurement uses 1,007 cached inventory entries and
includes event settling; its final capture-run timing is in `ui_capture.log`.
Repeated channel/inventory toggles (100), hidden update/show, 40 repeated
load/scan/close fixture cycles, context rejection and existing image
concurrency tests exercise cleanup/repetition. Production-scale all-pages
interactive switching, cancellation stress on arbitrary huge PDFs, and
worst-case thousands of incompatible colour-space definitions are not
fully characterized; no broad performance guarantee is made.

### Verification corrections (not counted as passing gates)

An early focused run passed both core targets but failed two UI checks:
the failed-open test attempted the open during an existing detail render
(the application correctly declined it), and the long-name check assumed
the named row came before canonical process inventory rows. The tests now
wait for engine idle and locate the exact full-name row. Clearing, exact
tooltip identity and canvas assertions were retained, not relaxed.

Screenshot review then found square glyphs in the standalone offscreen
widget test. It now sets the same Windows font directory as existing UI
tests; evidence was recaptured with readable text. No production renderer
or font installation was changed.

Final semantic review added reserved-process Separation and missing-OP
regressions. A partial intermediate build was deliberately stopped to
include those corrections; that interrupted attempt is not a gate result.
Only completed final logs are used for acceptance.

Executable for owner review:
`D:\ketan\github\pdffix_objectedit_deps\oe1\LibreXpress.exe`.
Evidence destination: `spikes/evidence/oe2_ink_component_inspector/`.
All supplied captures are automated offscreen, not real-desktop,
fractional-DPI or assistive-technology qualification.

Representative screenshots:

All 51 PNGs, pixel dimensions and hashes are listed in
`spikes/evidence/oe2_ink_component_inspector/capture_inventory.json`.

| State | Relative to evidence directory |
|---|---|
| Real DeviceCMYK / Separation / multi-spot DeviceN | `widgets/scanned_cmyk_fill.png`, `widgets/scanned_spot.png`, `widgets/scanned_multi_spot.png` |
| Real process+spot / white / varnish | `widgets/scanned_process_spot.png`, `widgets/scanned_process_spot_dark.png` |
| Zero vs absent / Stroke / sum warning | `widgets/zero_vs_absent.png`, `widgets/stroke_mode.png`, `widgets/process_sum_warning.png` |
| Mixed / unknown / unsupported / no selection | `widgets/mixed.png`, `widgets/unknown_metadata.png`, `widgets/unsupported.png`, `widgets/empty_light.png`, `widgets/empty_dark.png` |
| Narrow / large inventory | `widgets/narrow_dark.png`, `widgets/narrow_light_or_system.png`, `widgets/large_inventory.png` |
| Floating / tabified / Focus | `workspace/properties_floating_dock.png`, `workspace/inspect_tabified.png`, `workspace/focus_all_docks_hidden.png` |
| Canvas comparison | `workspace/canvas_before_inspector_update.png`, `workspace/canvas_after_inspector_update.png` |

`scanned_*` uses real production callbacks and existing page-plane metadata.
Other standalone captures are synthetic model/layout examples, not scanner
qualification by themselves. Individual table viewports can require
vertical scrolling to see all components. Long names/states may be elided
at narrow widths; full values/names and qualification remain accessible in
tooltips/accessible text. Synthetic widget captures use the existing
Artifex SWOP ICC fixture; MainWindow uses its normal active display profile.

## Owner acceptance and next gate

1. Launch the executable above; open `testdata/oe2_inks/cmyk_fill.pdf`;
   open Properties with Ctrl+Shift+6 and select the paint.
2. Compare `spot.pdf`, `multi_spot.pdf`, `process_spot.pdf`,
   `spot_process_cyan.pdf`, `zero_process.pdf` and `above_limit.pdf`.
3. Use `cmyk_stroke.pdf` / `combined.pdf` to inspect independent callbacks;
   do not expect automatic fill/stroke pairing.
4. Exercise the checklist below at normal desktop/DPI and with the owner's
   preferred screen reader; those sessions have not been performed here.

- Inspect DeviceCMYK/spot/DeviceN, present-zero vs absent, special colourants,
  incompatible selection and unsupported image/mask states.
- Switch Fill/Stroke and inventory mode; verify no dock activation, page
  movement, zoom or scrolling changes.
- Review long names, large lists, narrow/floating Properties, themes,
  Focus and restored layouts.
- Review proof/identification swatch labels and nominal-sum warning.
- Confirm there are no editable tint, Apply, replacement or per-ink OP controls.

**Stop after OE-2 for owner visual acceptance. OE-3 implementation is
NO-GO without separate authorization.** Any future OE-3 proposal must
preserve the distinction between colour-value scoped replacement and
selected-object rewriting. M1C/M2–M6 and selected-object rewriting remain
DEFERRED / NO-GO.
