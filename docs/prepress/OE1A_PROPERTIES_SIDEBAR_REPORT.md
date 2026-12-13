# OE-1A — dockable Properties sidebar

**Subsequent owner decision:** OE-1/OE-1A visually accepted at `e4d254a`;
the owner separately authorized read-only OE-2. The pending-acceptance
wording below is the original completion record, retained as history.

**Owner visual acceptance pending.** This is the read-only relocation of
OE-1, not authorization for OE-2 or selected-object rewriting.

Branch: `feature/object-ink-editing`. Starting HEAD: `eff8c23`.
Implementation/test HEAD: `f03e972`. Documentation/evidence commit follows.
No merge, push, tag, installer or package was produced.

## Outcome and scope

The selection-dependent `ObjectPropertiesBar` above the PDF canvas is
removed, along with its sources, central-layout slot and toolbar test.
`ObjectPropertiesPanel` is hosted by **Properties** (`dockProperties`),
registered as `panels.properties` (Ctrl+Shift+6). There is one properties
UI. The existing Objects selection/hover summary is unchanged.

The central canvas host contains only `PageView`. Selection changes update
read-only panel data without opening, raising, moving, resizing or hiding
the dock. Stable panel size hints prevent empty/populated content from
renegotiating the dock width and resizing the canvas.

### Reviewable commits

| Commit | Purpose |
|---|---|
| `ddeb85a` | Remove top bar; add Properties panel, action, theme rules and workspace integration |
| `872f843` | Migrate panel/model tests and add canvas/workspace regression |
| `1897fc8` | Distinguish full object-scan rendering from detail-render/document-check busy state |
| `f03e972` | Complete vector/text/image × view-mode × dock-state matrix; assert active tab labels |

The detail-render fix matters: the shared application `busy_` flag also
covers jobs which do not invalidate the object inventory. A valid summary
must not disappear when selection changes during those jobs. Full object
scan renders still invalidate the summary, and `PropertyContext` still
rejects mismatched document generation, preview revision, scanner revision,
document version and page.

## Data and presentation

- Reuses Qt-free `core/ObjectProperties.*`, `PropertyState`,
  `PropertyContext`, existing scanner metadata and ICC `CmykDisplay`.
  No new scan or rendering task is introduced by Properties.
- Sections: selection summary/clear; geometry and mm/pt/in; fill; stroke
  and width; effective fill OP, stroke OP and shared OPM; opacity/blend
  mode; image pixel dimensions, effective X/Y PPI, colour space and bits.
- Geometry is the clipped scanner paint bound in displayed page-space
  points from the rotated CropBox top-left, Y down. Only presentation
  unit conversion is applied; CropBox/rotation/UserUnit are not reapplied.
- Known On/Off, Mixed, Unknown and Not applicable remain distinct.
  Missing colour/channel information is not invented. Blend mode remains
  Unknown. Shared OPM is not presented as separate fill/stroke modes.
- Read-only, selectable, right-aligned values; collapsible sections and
  vertical scrolling. No horizontal scrollbar at tested 260/300/360/400 px.
  Image section appears only for image-related metadata.
- Light/Dark/System changes use ThemeManager/semantic tokens. Colour
  preview is governed by the existing display transform, not theme colour.
  Synthetic isolated-panel captures pass no transform and deliberately show
  an unavailable swatch rather than a fabricated colour.
- Accessible names/descriptions and keyboard-operable units, clear button,
  section toggles and selectable values are provided.
- `oe1aInkInspectorSlot` is an empty, hidden architectural extension point.
  No editable colour, tint, spot, overprint or ink control is implemented.

## Workspace and lifecycle

| Situation | Properties behaviour |
|---|---|
| Default | Available in Panels; hidden |
| Inspect | Tabified with Objects; Objects remains active |
| Fix-ups | Available; hidden |
| Focus | Hidden with the other docks; prior layout can be restored |
| User-opened / floating | Same current valid selection; standard Qt dock/tab/resize support |
| Persisted layout | Included in existing stateV3, without schema change |
| Missing/legacy layout | Safe Default fallback; a newly created Properties dock starts hidden |
| Selection alone | Does not change dock visibility or active tab |
| Page/Before–After/full-scan transition | Old summary invalidated |
| Failed open | Summary cleared before attempting the new document |
| Alt hover | Independent of persistent Properties selection |

The old hover inspector and source-identity/rewrite limitations are
unchanged. A hidden Properties panel performs only existing in-memory
summary/presentation work; it does not request a scan or activate a dock.

## Verification

Toolchain: Windows x64, Qt 6.8.3, MSVC Release, pinned MuPDF/libtiff
dependencies used by the existing OE-1 build script.

| Gate | Result |
|---|---|
| Latest Release application and tests build | Passed at `f03e972`; `release_build.log` |
| Latest full serial CTest | **34/34 passed**, 231.62 s; `ctest.log` |
| Fresh detached checkout Release build + full serial CTest | **Build passed; 34/34 passed**, 197.50 s; `fresh_release_build.log`, `fresh_ctest.log` |
| Expanded `oe1a_properties_panel_test` | Passed standalone at `f03e972` |
| Golden rendering | **23/23 passed** standalone and in both final suites; `golden.log` |
| Golden manifest | Unchanged SHA-256 below |
| Scanner equivalence | Passed in both final CTest suites |
| Workspace/layout/accessibility/UI smoke | Passed in both final CTest suites |

Golden manifest `testdata/golden/render_hashes.txt`:
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
No golden hashes were regenerated.

The 34-test baseline is retained: `oe1_toolbar_test` is replaced by
`oe1a_properties_panel_test`, not counted as an additional baseline test.

### Canvas regression

The test runs vector, text and image selection sequences in Zoom, Fit
Page and Fit Width, with Properties hidden, visible and tabified-inactive.
Sequences include select, add, remove, clear and repeat. They compare:

- exact `PageView::geometry()`;
- zoom and `visibleImageRect()` coordinates/dimensions (tolerance `1e-9`);
- dock visibility and active dock-tab labels.

The before/after capture deliberately changes **empty → selected**.
Only the expected selection overlay changes; page placement is unchanged.
An earlier 1178×823 capture measured zoom 0.333 and a visible
2400×2400-image-pixel page at (0,0). After the expanded preset matrix,
the offscreen window's negotiated layout can be taller: the latest
standalone run measured a 586×1631 view, zoom 0.237, the same full
2400×2400 page at (0,0), unchanged by selection. These are per-run
measurements, not fixed desktop dimensions. Preset/user layout changes
are allowed to resize the canvas; selection-only changes are not.

Other automated checks cover empty/single/mixed/unknown/not-applicable
states, units, synthetic image metadata, narrow/floating/collapsible
layouts, live themes, accessible metadata, page navigation, failed open,
Before/After invalidation, Focus restore and workspace fallback.
Qt-free tests retain stale-context rejection and add image dimensions/bits.
`panel_test.log` records an additional successful standalone run. Its
missing-file warning is intentional failed-open coverage, not a test failure.

## Evidence and reproduction

Evidence: `spikes/evidence/oe1a_properties_sidebar/`.
See its README for capture provenance and inventory.

Executable for owner review:
`D:\ketan\github\pdffix_objectedit_deps\oe1\LibreXpress.exe`.

Build using `spikes/evidence/oe1_object_properties/run_build.cmd`.
Run CTest with `--output-on-failure --parallel 1`. Run the panel test with
`LX_OE1A_GRAB_DIR` set to an evidence destination to capture widgets.
The fresh checkout is under
`C:\Users\Ketan\AppData\Local\Temp\opencode\oe1a_fresh`, with a separate
`oe1a_fresh_build` directory. It uses committed sources and the same pinned
external dependencies, not a copied local build.

## Qualification limits and recommendation

All supplied PNGs are **automated Qt offscreen captures**, including
standalone panels with synthetic summaries. They are not real-desktop,
multi-monitor, fractional-DPI, native drag/tab interaction or screen-reader
qualification. Accessibility tests verify metadata/structure, not an
assistive-technology session. Narrow tests establish scrollbar policy and
functional controls, not a universal guarantee for arbitrarily long
DeviceN names/translations. Legacy tests cover missing/schema fallback;
they do not represent every historical user workspace.
The empty/narrow PNGs are Light-only, and image metadata is below the fold
in the image PNGs (its values are asserted by tests). There is no claim
that this evidence covers every requested visual state on a real desktop.

Owner visual review of live docking, narrow layouts, empty/selected states
and canvas stability is still required. **Stop at OE-1A. Do not start
OE-2 automatically**; it needs separate authorization after this review.
OE-2–OE-6, M1C and selected-object rewriting remain unimplemented;
selected-object rewriting remains **DEFERRED / NO-GO**.
