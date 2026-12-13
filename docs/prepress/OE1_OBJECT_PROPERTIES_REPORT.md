# OE-1 — read-only object properties (owner acceptance pending)

**Starting HEAD:** `52afd85cf9faacae28872d1f9ddc9c9dc5919ee1`
on `feature/object-ink-editing`, clean at start; one dedicated worktree
registered for that branch. Git cannot establish whether another process
has opened the directory, so exclusive *process* ownership is not claimed.
No M1C, M2–M6 or OE-2+ work was started. **Final implementation HEAD
`a0ce404`; evidence commit follows.** Regression results are recorded in
the verification table below.

Reviewable implementation checkpoints: `00bdffd` (Qt-free model +
paint-callback metadata), `c74e660` (persistent Qt bar and UI test),
`0c72860` (failed-open invalidation), `e6eedda` (consistent screenshot
fixtures), `4ba6cbc` (visible-state layout assertion correction),
`a0ce404` (spacing and fixture-state clarity). A
separate completion/evidence commit follows verification.
The temporary detached checkout for independent build verification is
under the approved local temp directory; no protected worktree was edited.

## Changed-file inventory

| Area | Files | Purpose |
|---|---|---|
| Core | `core/ObjectModel.h`, `ObjectScanner.cpp`, `ObjectProperties.{h,cpp}`, `core/tests/oe1_properties_test.cpp` | Extra read-only paint-channel metadata, Qt-free aggregation, focused tests. |
| Qt | `app/MainWindow.{h,cpp}`, `app/ui/widgets/ObjectPropertiesBar.{h,cpp}`, `app/tests/oe1_toolbar_test.cpp`, `CMakeLists.txt` | Central-layout bar, stale-context integration and offscreen tests. |
| Docs/evidence | This report, `ROADMAP.md`, `OBJECT_EDITING_RESEARCH_CLOSURE.md`, `OBJECT_PROPERTIES_AND_INK_MANAGEMENT_PLAN.md`, `spikes/evidence/oe1_object_properties/` | Status, baselines, deterministic fixture, test logs and screenshots. |

## Property accuracy and geometry semantics

OE-1 is read-only. `core/ObjectProperties.*` is a Qt-free
`PropertyState`/`PropertyContext` summary that rejects mismatched document
generation, original/preview version, preview revision, page, scan
revision, invalid/duplicated IDs, incomplete scans and stale worker
results. No PDF source-operator locator is created. A missing property
never becomes a false/zero value; known, mixed, unknown and not-applicable
are distinct states. Multi-selection uses union of **clipped scanner
paint bounds**, not a shared object's intrinsic dimensions. Multiple
types are listed rather than silently choosing a primary type.

`ObjectScanner` records additional *observed* effective paint callback
`fz_color_params`: fill overprint for a fill callback, stroke overprint
for a stroke callback, and the **shared OPM** on supported paint callbacks.
It retains the original `overprint` field, order, IDs, callback count,
clipping, hit-testing and output rendering unchanged. A `B` paint still
creates separate fill/stroke scanner objects. No value is inferred for
the unobserved channel. Blend mode has no scanner field and is displayed
as **Unknown**. Image pixels are not sampled to infer a fill colour;
image X/Y effective PPI and colour-space metadata use existing scanner
data, while image mask's actual fill is shown if available.

Bounds are MuPDF `fz_bound_page` **display page-space points**:
`ObjectScanner::runScan` translates the page bound's x0/y0 to (0,0)
then runs the page via `fz_run_page`. The top-left of the *displayed,
rotated CropBox* is the origin; Y increases downward. Page rotation,
CropBox position and `/UserUnit` are already incorporated by MuPDF's
page transform. Do **not** apply them a second time. Toolbar units
convert display points only (pt; mm = pt × 25.4/72; in = pt/72),
shown to two decimals. This coordinate system is **not** raw PDF
content-stream coordinates. Scanner bounds incorporate clipping,
stroke outlines, transformed glyph extents and axis-aligned image
bounds; they are not exact untransformed path/image dimensions or a
source-edit geometry. Hover and selection share the same scanner
coordinate system. `PageGeometry` page boxes are separate descriptive
data, not substituted for object bounds.

## UI and architectural boundaries

`ObjectPropertiesBar` lives in the central layout **above** `PageView`,
never as an overlay over artwork. It is hidden with no valid selection;
hover does not update it. It exposes count/type, labelled scanner
X/Y/W/H and units, fill/stroke source descriptions, ICC display swatches
only for explicit DeviceCMYK with an available existing display profile,
stroke width, channel-specific effective OP, shared OPM, opacity,
blend-mode Unknown, image PPI X/Y and image colour-space metadata.
Other colour spaces have text descriptions but **no guessed preview
swatch**. The unit combo changes display only. Narrow windows move
detail into a More menu and keep the canvas unobscured. Chrome styling
uses ThemeManager semantic palette in Light/Dark/System. The toolbar's
accessible description and labelled focusable unit/menu controls expose
property states independent of swatch colour. Existing Alt hover card,
Objects and Images panels, presets, Focus mode, shortcuts and before/
after machinery remain separate.

## Remaining unavailable and risks

Blend mode; opposite channel OP where no callback occurred; ICC swatch
without a loaded display profile or for non-DeviceCMYK original colours;
exact source shape/image geometry; source operator addresses. A merged
selection containing known and unknown values remains Unknown rather
than falsely resolving to known. Raster/scan processing latency and
offscreen screenshots are not real-desktop DPI or assistive-technology
qualification. No property is editable.

## Focused acceptance coverage

`oe1_properties_test` exercises empty selection, single fill-only and
stroke-only paths, combined fill/stroke observations, text, actual images,
mixed colour/OP/OPM, missing shading metadata, duplicates, truncated
scans, stale document/preview/scan/page identities, and the real rotated,
cropped, `/UserUnit 2` fixture with split effective `/op` and `/OP`.
`oe1_toolbar_test` exercises synthetic vector/text/image/mixed previews,
unit conversion, Light/Dark/System, narrow width, accessible unit control,
real PDF selection, Focus-mode entry/restore, hover independence, page
navigation, and canvas containment. Existing UI/workspace/hover/Images
regression targets remain part of the full CTest gate. Screenshots are
offscreen evidence, not manual DPI or screen-reader acceptance.
An initial test run incorrectly compared geometry while the toolbar was
**hidden** (Qt retains hidden-widget geometry); that assertion failed.
The test now asserts containment only after a real selection makes the
bar visible. This failed attempt is not counted as a successful gate.

## Verification record

| Gate | Result |
|---|---|
| Pre-change baseline | 32/32 existing CTest, `render_golden_test` and `scanner_equivalence_test` passed on unchanged binaries (`spikes/evidence/oe1_object_properties/baseline_ctest.log`); direct same-binary golden rerun reported **all 23 cases passed** (`baseline_golden.log`). |
| OE-1 unit and UI tests | Passed on the final Release build at `a0ce404`: `oe1_properties_test` ("property aggregation/stale gates passed") and `oe1_toolbar_test` ("offscreen toolbar tests passed"). Core: 10,000 four-object summaries in 31.5 ms; UI: 100 synthetic updates in 9 ms (tiny offscreen samples, no large-PDF throughput claim). |
| Full post-change CTest / golden | **34/34 CTest passed** (268.57 s, `-j 1`) on the final build, including existing UI/workspace/hover/Images/accessibility targets plus the two new OE-1 tests. `render_golden_test`: **all 23 cases passed**. |
| Fresh checkout build | Clean detached checkout: first full build **229/229** Release steps in a new build directory; advanced cleanly through `e6eedda` to `a0ce404` and rebuilt incrementally with **0 errors**. The separate checkout was built, not its full test suite. |
| Approved SHA-256 | `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` before and after the change; `testdata/golden/render_hashes.txt` unmodified. |
| Automated screenshots | `spikes/evidence/oe1_object_properties/screenshots/`; synthetic toolbar selections captured with Qt offscreen, **not** real-desktop or accessibility qualification. |

**Recommendation:** All OE-1 verification gates listed above have passed;
the implementation is ready for **owner acceptance**. OE-2 requires
separate authorization and must not be inferred from this read-only
toolbar.

## OE-1A addendum (2026-12-13): top bar superseded by a dockable sidebar

Owner review requested removal of the central `ObjectPropertiesBar`
because its show/hide changed the PDF viewing area. OE-1A relocates the
same read-only property data into `ObjectPropertiesPanel`, hosted by the
hidden-by-default `dockProperties` dock (action `panels.properties`).
Selection now updates panel data only; it never opens, raises, resizes,
tab-switches or closes the dock, and the PDF canvas geometry, zoom, fit,
scroll and page position remain unchanged. The panel reuses the OE-1
Qt-free summary/staleness model and adds image pixel size/bits display.
`ObjectPropertiesBar`, its test and its central-layout slot are removed;
there is no second properties UI. Presets, panel menu, stateV3 persistence,
Focus snapshot restore and legacy states without the dock are supported
without a schema or shortcut conflict. See
`OE1A_PROPERTIES_SIDEBAR_REPORT.md` and
`spikes/evidence/oe1a_properties_sidebar/` for the acceptance record.
The selected-object rewriting NO-GO and the stop before OE-2 remain in
force.
