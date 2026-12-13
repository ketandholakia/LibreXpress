# Object Properties & Ink Management — gated development plan

**Gated record; OE-1/OE-1A owner accepted, OE-2 read-only implementation
authorized separately. OE-3–OE-6 are not authorized.** Research closure:
`OBJECT_EDITING_RESEARCH_CLOSURE.md`. Selection is an observation, not an
editable PDF operator. Existing colour replacement operates by **colour
value** in a page or document, never by selected object. The six OE gates
below are independently reviewable; OE-5 is feasibility only. Keep the
Phase 8 TIFF/export and existing golden behavior unchanged.

## Actual API and feature inventory

| Component | Reuse | Constraint / verification gate |
|---|---|---|
| `core/ObjectModel.h`, `ObjectScanner.cpp`, `PdfSeparationEngine::scanObjects` | `PageObject` gives type, clipped display-page bounds, native callback components, width/alpha and existing image metadata. OE-2 adds owned `ObservedColorSpace` classification/count/exact names/scan-local definition identity; `PageObjects::truncated` flags incomplete scans. | OE-1 records channel-specific observed OP and one shared OPM separately from the legacy collapsed bool. Blend stays Unknown. ICC-disabled scanning can substitute source spaces; original resource/lexical identity is not established. Images are not sampled for ink tints. See `INK_COMPONENT_INSPECTION_SEMANTICS.md`. |
| `app/MainWindow.cpp` `selected_`, `primary_`, `updateSelectionUi`, `ObjectsPanel`, `HoverInfoCard` | Existing multiselect, bounds summary, colours-on-page table, Alt hover and image panel linkage. | `selected_` holds page-scan indexes, not permanent IDs; invalidate on document/page/version/preview-revision/scan change. Never let hover drive persistent selection. No change to independent Objects panel or Alt card. |
| `core/PdfSeparationEngine.h`, `PlateCompositor`, `CmykDisplay`; `SeparationsPanel`, `InkRowDelegate` | Process/spot plate previews, ICC-managed CMYK display, ink-row styling and tab navigation patterns. | Page pixel ink coverage/TAC (`InkSample`) is **not** original object tint/TAC; derive object TAC only from four original DeviceCMYK components. Render spot plate differences without converting original resources. Preview swatch is labeled soft proof, not source ink. |
| `core/ColorReplace.h/.cpp` | `ReplaceRule` matches `ObjColor` by family/colorants/components and tolerance; `SetCmyk` or spot `ConvertToCmyk`; page index or `-1` document; first rule wins; `ReplaceStats` counts **colour-setting rewrites**, conversion failures, unreadables. Uses MuPDF colour filter with Form recursion. | Both fill/stroke colour settings are processed; **no fill/stroke-only switch** in API, no spot-to-spot tint target, no exact affected-object count. An existing Form shared across pages may cause a *current-page* request to affect other pages. No claim of guaranteed overprint/OPM preservation until qualified by state/plate comparisons. Images, patterns, shadings, annotations excluded. |
| `app/MainWindow.cpp` `askCmykTarget`, `addRule`, `saveWithReplacements`, `startPreview`, `setPreviewView` | Existing CMYK numeric inputs, rule list, temporary-file Before/After with generation/revision invalidation, new-file save. | Current CMYK dialog swatch uses naive multiplication; replace with `CmykDisplay`-managed soft proof. `saveWithReplacements` rejects same input/output but does not require an *unused* destination; OE flow must reject collisions before writing. Preview summary is colour **settings**, not objects. |
| `core/Fixups.h/.cpp`, `PreflightProfile` | `previewFixups`, `applyFixups`, per-fix eligibility/skips and verified new-file flow; black-text and dieline overprint are narrowly qualified operations. | `FixupSelection` has **no general overprint option**. Existing fix-ups do not prove arbitrary fill/stroke/OPM changes. Preserve all current fix-up paths and profile semantics. |

## Core/UI architecture proposal

Read-only `SelectionSnapshot` in a *new* UI-facing adapter: document
fingerprint/generation, before/after document version, preview revision,
page, scan revision, selected IDs and primary ID; validate against current
`PageObjects` before every display or action. Build per-property tagged
values `Known / Mixed / NotApplicable / Unknown / Unsupported` (do not
fold unknown into false/zero). Single object shows its own clipped bounds;
multiple objects show union bounds explicitly labelled **selection
bounds**, never a fictitious shared object width. Convert points to user
units only at presentation (pt/mm/in), preserving crop-box-relative,
top-left origin and precision. If scan truncated/stale: clear detail,
announce refresh, never silently reuse IDs.

UI host: **OE-1A revision (owner-requested, 2026-12-13).** The original
OE-1 compact row above the canvas has been removed. It could change the
PDF viewing area when the selection appeared/disappeared, so properties
now live in a read-only, dockable **Properties** sidebar
(`dockProperties`, action `panels.properties`, class
`ObjectPropertiesPanel`). Selection updates only the panel data: it never
opens, raises, resizes, floats, tab-switches or closes the dock, and never
changes the canvas size, zoom, fit, scroll or page position. The panel
reuses `core/ObjectProperties.*`, `PropertyContext` staleness validation,
scanner metadata, unit conversion and ICC swatches; it does not duplicate
summary logic. It is available but hidden in Default/Fix-ups, tabified
with Objects in Inspect (Objects remains the active tab), and hidden with
the other docks in Focus; Focus restore and stateV3 persistence include it
without a schema change. Sections are compact and collapsible with
right-aligned selectable values, no horizontal scrollbar at narrow widths,
live Light/Dark/System updates, keyboard access and accessible names.
The reserved empty `inkInspectorSlot` is the OE-2 extension point; no
editable tint/overprint/spot/colour control is implemented. Use
`ThemeManager`/`DesignTokens`, `LibreXpressStyle`, `IconProvider`, existing
ink-row/swatch patterns, and `CmykDisplay` for preview; preserve the
separations panel, image selection and keyboard shortcuts. Never overlap
PDF artwork or steal Alt-hover mouse events. Read-only numeric fields
render as selectable text (not deceptive enabled editors). The prior
OE-1 top-bar design remains recorded in `OE1_OBJECT_PROPERTIES_REPORT.md`
and `INK_COLOUR_EDITOR_UI_SPEC.md` as history; it is not a competing UI.

Replacement workflow: derive a **colour sample** from the selected
object or Colours-on-page, immediately detach it from selection identity,
present explicit scope and match criteria, then call the **unchanged**
`replaceColorsInFile` only for verified combinations. Pin source fingerprint,
scope and rule revision through preview/save; reject stale results, output
path collisions and unsupported/shared-Form scope cases. Keep existing
temporary previews isolated, clean failed artifacts, verify original
hash unchanged and output on successful Save As. For separation differences,
extract before/after process and spot planes by exact channel names,
dimensions and page; show a labelled difference or **Unavailable** if
alignment fails. Non-target process/spot plane drift is a blocking error
unless independently explained and approved.

## OE-1 through OE-6 roadmap and individual decisions

| Milestone | Deliverable and acceptance gate | Current decision |
|---|---|---|
| **OE-1 - persistent properties** | Read-only properties: count/type, X/Y/W/H + unit, fill/stroke swatches, width, fill OP, stroke OP, shared OPM, opacity, blend mode where known, image effective PPI X/Y, pixel size and colour space. | **OE-1 and OE-1A owner accepted at `e4d254a`.** Dockable Properties replaces the top bar. Selection must not resize or move the PDF canvas. Prior reports/evidence retained. |
| **OE-2 — ink component inspector** | Read-only Fill/Stroke inspection of observed callback components, exact names/mapping identity, cached current-page inks, zero vs absent/mixed/unknown/unsupported, complete process sums, observed OP/shared OPM, labelled display swatches. | **Implemented; automated gates passed (37/37 local + fresh, 23/23 golden); owner visual acceptance pending.** Bounded qualification and limitations: `OE2_INK_COMPONENT_INSPECTOR_REPORT.md`, `INK_COMPONENT_INSPECTION_SEMANTICS.md`. Stop before OE-3. |
| **OE-3 — Replace Colour redesign** | Adapt existing CMYK `SetCmyk` and narrowly verified `ConvertToCmyk` options only; scope and tolerance explicit; show prominent **not selected-object** warning. Both only until engine proves role filtering. Counts labelled “colour settings rewritten” after an actual preview; affected-object count only after separate scanner↔filter verification. Spot-preserving tint replacements require separate independent source/resource/plate gate; do **not** offer as currently implemented. | **Conditional GO for UI design**, **NO-GO for new replacement capabilities**. |
| **OE-4 — separation-aware preview** | Extend existing Before/After temporary-file flow with composite/process/spot plane diffs, verified counts, expected ink changes, unsupported warnings, untouched original and new-file-only Save As; shared Forms and cross-page scope regression. Never silently flatten spots. | **Conditional GO for design**, implementation requires plate/transaction gate. |
| **OE-5 — overprint-only general fix-up** | Feasibility experiment, separate from existing targeted black-text/dieline fixes. Options fill/stroke `Preserve/On/Off`, shared OPM `Preserve/0/1`. Prove effective inherited `/OP` (writes stroke **and** fill), `/op` (overrides fill), `/OPM`, q/Q, Form sharing/resources, unsupported content, before/after expected plate changes, and fail-closed new-file behavior. | **NO-GO for production**; owner-approved feasibility only. |
| **OE-6 — integration / owner acceptance** | Only after individual gates: automated UI/core tests, before/after and plate/reference review, stale/race/cancel/Save As, accessibility, Light/Dark/high DPI/narrow window, 32/32 CTest and 23/23 existing golden cases with approved reference SHA unchanged, plus owner-operated QA. | **NO-GO until OE-1–4 approvals and independent owner review**; OE-5 not prerequisite. |

### Explicit supported/unsupported feature policy

- **Read-only eligible:** direct scanner-observed original DeviceCMYK and
  Separation tints/names, unconverted image metadata and clipped bounds;
  DeviceN original colorants/components may be *listed* with an
  unsupported-edit label. Unknown effective OP/OPM/blend stays unknown.
- **Existing engine candidate:** colour-value → DeviceCMYK across fill
  **and** stroke settings, selected current page or document (subject to
  shared-Form spillover qualification); spot → CMYK alternate conversion
  only if user explicitly chooses it and plate loss is clearly disclosed.
- **Not currently supported:** selected-object-only rewrite, role-only
  replacement, spot-preserving Separation tint replacement, adding inks,
  per-ink overprint checkboxes, DeviceN edit, text/Forms targeted edit,
  generic overprint fix-up. Zero tint is not a missing colourant; White,
  Varnish and DieCut are **exact PDF ink names**, not an inferred RGB class.

## Verification and risk controls

Automated tests should cover same-colour objects (different locations),
combined B fill/stroke, image masks, clipped-out paints, alpha/mixed
selection, zero/absent/unknown, spot vs process plates, shared Form on two
pages, `/Contents` arrays, ICC display, stale preview/page/document,
cancel/retry and read-only widgets. Audit current-page scope against shared
Form spillover before exposing it; reject if uncertain. Compare original
SHA and non-target plates, protect pre-existing output files, report
unsupported/skipped content rather than asserting completeness. Large PDFs:
bound scan/plate memory and cancel async preview on revision mismatch.
UI tests: accessible field names/status independent of swatch colour,
Tab/Shift-Tab/Escape, focus visibility, translation expansion, 100–200%
DPI and narrow-window wrapping. Never regenerate approved goldens to
hide differences; no phase 8.5 or unrelated worktree changes.

See `INK_COLOUR_EDITOR_UI_SPEC.md` for concrete Light/Dark wireframes and
interaction details. **OE-2 authorization supersedes the earlier stop at
OE-1/OE-1A.** Implement only read-only component inspection, then stop for
owner visual acceptance. OE-3 and all rewriting remain separately gated.
See `INK_COMPONENT_INSPECTION_SEMANTICS.md` for the audited callback
provenance boundary; runtime ICC/calibrated/indexed spaces can differ from
source spaces. Never promote a display equivalent to an original ink component.
