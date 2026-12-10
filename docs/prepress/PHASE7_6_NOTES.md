# Phase 7.6 — Professional Images panel: notes and completion report

Branch `phase7-image-inspection` (worktree `D:\ketan\github\pdffix_phase7`), from the Phase 7.5
closure `89e4d9e` on `main` `39ed588`. MuPDF 1.28.7, Qt 6.8.3, MSVC 14.44, Release x64. No merge,
rebase, push, tag or publish. `main`, the other worktrees and the uncommitted barcode work in
`pdffix_desktop` were not touched.

## 1. Stage B — Phase 7.5 approval gate CLOSED (separate commit `89e4d9e`)

The project owner approved the D2 review on 2026-12-10: the committed finding-difference report
matches the approved outcomes exactly (153→137 ppi on the existing sheared page; 313→229 ppi on
the purpose-built shear fixture; no other rule or finding touched). Worst-direction effective PPI
is now the production behaviour of the low-resolution image rules wherever the caller supplies
the page's image observations. The retired per-axis evaluation survives only as a regression-test
control (`preflight_testing::setLegacyPerAxisPpi`; no production path sets it).

Every production preflight path now evaluates the approved semantics — the handover's mandatory
audit:

| Path | Wiring |
|---|---|
| Current page | The render job collects `PageImageScan` observations at the profile's required detail level; `runPreflightChecks` passes them and refreshes asynchronously when the stored level is below what the active profile needs (never evaluates stale-level data as current). |
| All pages | `preflightDocument` selects Geometry whenever a resolution/shape rule is enabled, Metadata when the mask rule is enabled — the least expensive sufficient mode per the handover's table. |
| Before/After preview | `activeEngine()` abstracts the engine; the SAME wiring observes the preview document with no mixed results (generation-checked per request). |
| Fix-up verification | Before/after verification scans now carry observations, so the comparison is consistent under production semantics on both sides. |
| Profile changes | `applyProfileToControls` re-syncs panel thresholds and re-runs the checks (refreshing observations when the level requirement grows). |
| Legacy callers | `runPreflight(limits)` keeps established behaviour (per-axis values are the only data those callers have — no fictional resolution). |

Consistency tests: `image_preflight_test` (90 checks) now proves current-page findings equal the
all-pages run page by page (mirroring the production inputs incl. geometry and the reverse-text
raster), and that enabling all three optional rules produces findings through the production
document pathway (`preflightDocument`), not merely direct evaluator calls. The production corpus
capture `baseline_after.csv` differs from the pre-activation baseline in exactly the approved
rows (`activation_diff.txt`); `capture-legacy` reproduces the retired behaviour for comparison.

## 2. Images panel architecture

```
ImageInventoryController (7.4; engine_ = ORIGINAL document, generation-checked)
  progressUpdated -> ImagesPanel::setProgress (bounded, per page)
  scanFinished(accepted, result) -> accepted ? setInventory(result.inventory) : Superseded state
ImagesPanel (presentation only: typed data in, intent signals out)
  ImagesInventoryModel (QAbstractTableModel; placements | resources views over ONE inventory)
  ImagesProxyModel (QSortFilterProxyModel: numeric kSortRole sorting, tag-based filters, search)
```

* The model NEVER touches MuPDF: everything shown is plain data from the accepted result.
* View modes share one inventory (no duplicate scans); the model exposes typed sort roles so
  numeric columns sort numerically and unavailable values sort last instead of behaving as zero.
* Sorting/filtering never modify the inventory; deterministic tie-break by row index.

## 3. Implemented UI

Scope selector (Current page | All pages, SegmentedControl), Scan/Cancel button, inventory
summary (placements, resources, below-threshold, unknown/incomplete, scope + completeness),
view selector (Placements | Resources), filter combo (all / below minimum resolution / colour /
grayscale / 1-bit / reused / embedded / inline / unknown-incomplete / mask-bearing), search box,
table, properties pane, status line. Properties include identity (origin, key, object id, reuse
with scope wording), geometry (ppi U/V, worst-direction, rotation, mirroring, shear), colour and
encoding (five-state filter chain, compression, declared vs estimated sizes), and masks (kind,
dimensions) — with base/mask metadata kept apart.

Five-state presentation: Known → value; ConfirmedAbsent → "None"/"none (verified)"; Unavailable →
"Unavailable"; Unsupported → "Unsupported"; Malformed → "Malformed"; no raw reason strings reach
operators. Unavailable is never zero, "Raw" or an invented value; unknown status is visually and
textually distinct from passing.

Resolution column = threshold comparison against the ACTIVE profile's colour/gray/1-bit limits
(labelled "Resolution"; states Meets/Below/Unavailable/Unknown) — explicitly NOT a preflight
verdict, and no row implies the document passes preflight.

Scope/completeness wording follows amendment 6: partial inventories say so ("PARTIAL (some pages
not scanned)") and reuse counts in the properties use "in scope (partial inventory)" vs
"document-wide". Non-selectable observations (pattern tiles, soft-mask definitions, clipped-away,
stencil clips) appear with their disposition in Usage, are filterable, and say why selection is
unavailable — no fabricated ids, no fake hit-test rectangles (canvas selection remains 7.7).

## 4. Scan lifecycle and scope semantics (documented)

* Opening a document auto-scans the CURRENT page; switching scope auto-starts that scope; the
  All-pages inventory is NOT re-run on page changes or filter/sort changes; a profile change does
  NOT auto-rescan the inventory (explicit Scan).
* States: NoDocument / Ready / Scanning / Completed / Cancelled / Failed / Superseded, with a
  visible status line per state; Cancel stays responsive (page-granular); progress is bounded
  (per page).
* The controller scans the ORIGINAL document always: during Before/After preview the panel keeps
  describing the original PDF and its scope label says "(original document)" — full preview-version
  routing is deferred to 7.7 as permitted, with no misleading associations.
* Closing/reopening the dock is plain Qt dock visibility (no callbacks dangle); document
  replacement clears invalid inventory via the generation-checked session; stale request results
  never update the panel (verified by tests).

## 5. Workspace integration (D5)

`dockImages` registered through the same `makeToolDock` path as the four existing docks
(objectName `dockImages`, action `panels.images`, Ctrl+Shift+5, no conflicts — verified by the
shortcut-conflict checks in the existing tests). The Inspect workspace now shows Images tabified
with Objects and Preflight (right column); Default and Fix-ups keep it hidden; Focus hides all
docks. stateV3 compatibility: existing saved states restore the four known docks and leave
dockImages at its default placement (verified by the updated tests; no schema bump needed).
Reset, floating, tabifying, hide/show action sync and Focus restore all go through the unchanged
WorkspaceManager paths.

## 6. Tests and accessibility

* New CTest target #21 `images_panel_test` (56 checks): model basics (counts, statuses, five-state
  labels, resource view, numeric roles), proxy filters and search, numeric sorting, panel states
  and threshold re-classification, and the REAL controller lifecycle (document scan, supersession
  with request ids, cancellation on the 150-page fixture, stale-generation rejection).
* Updated for the fifth dock deliberately: `ui_smoke_test`, `segmented_control_test`,
  `panels_test`, `workspace_layout_test` now expect five registered docks.
* Accessibility: every interactive control carries an accessible name/description (scope segments,
  view segments, filter combo, search, scan button, table, properties, status); table headers are
  QTableView headers; keyboard navigation via native widgets; no new shortcuts; no colour-only
  status (text labels). `ui_smoke_test`'s unlabelled-widget count stays 0.

## 7. Performance

`preflightDocument` stage costs were measured in Phase 7.5 (unchanged code path). The panel adds
model/proxy work only over already-accepted plain data: synthetic-inventory construction and
filter/sort operate on ~3-row to ~5,000-row vector copies in sub-millisecond time; no scan is
triggered by construction, sorting or filtering. Event-loop responsiveness was measured with the
automated offscreen suite (the lifecycle test runs real scans through `processEvents` pumps and
keeps the loop responsive; cancellation latency inherits the 7.4 page-level measurement of
3.8–9.9 ms). REAL desktop interaction QA (mouse-driven resizing, drag-docking, screen-reader
passes) is PENDING — documented rather than marked passed.

## 8. Limitations and remaining risks

* No thumbnails (not required by the plan); the table uses type icons/text only, and no image
  streams are decoded for the list.
* Preview-version inventory routing is deferred to 7.7 (the panel labels the original document).
* Canvas selection, page navigation from rows and highlighting are 7.7 (the signals
  `placementActivated`/`resourceActivated` are emitted but intentionally unused).
* Real-desktop QA (visual, screen reader, drag behaviour) pending; offscreen checks cover
  widget states, counts and ordering.
* Panel performance numbers on real customer files not claimed (synthetic fixtures only).

## 9. Reproduction

```powershell
cmake --build build -j 2
ctest --test-dir build                                   # 21 targets
build/images_panel_test.exe                              # panel/model/controller checks
# screenshots (Light/Dark, widths): set LX_IMAGES_GRAB_DIR and run build/images_panel_test.exe
```
