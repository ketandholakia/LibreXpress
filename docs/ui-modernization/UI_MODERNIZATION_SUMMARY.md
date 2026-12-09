# LibreXpress UI modernization — complete summary and changelog

Seven phases transformed LibreXpress from an unstyled Qt default UI into a themeable, dockable,
accessible prepress workstation — with zero rendering changes (23/23 golden hashes throughout)
and zero modifications to `core/`.

## Phase 0 — Safety net (`136fcdb`, `70cb3c5`)

- `librexpress_app` object library shared by the exe and UI tests.
- `render_golden_test`: pixel-exact hashes for composites, soft proofs (synthetic + real ICC
  checksum-verified fixture), spot/solo/TAC/overprint/Before-After cases; hashes externalized to
  `testdata/golden/render_hashes.txt` with a pinned-SHA-256 tripwire; `--print` never writes.
- `ui_smoke_test`: offscreen window, opens a PDF, exercises every tab and checkbox, functional
  assertions, accessibility inventory.
- Light-theme baseline screenshots; ICC and golden READMEs; Phase 0 notes (branch dependency,
  Qt6::Svg, colour-converter warning, portability backlog).

## Phase 1 — Design system foundation (`9690f1c`, `2e57ac1`)

- `DesignTokens` (WCAG-AA-verified Light/Dark palettes, typography, spacing, metrics, contrast
  helpers) and theme-independent `OverlayColors`.
- `ThemeManager`: Light/Dark/System with OS scheme tracking, palette + QSS generation,
  persistence, invalid-value fallback.
- `LibreXpressStyle` (QProxyStyle over Fusion) and centralized `theme.qss.in` replacing both
  inline stylesheets; Light/Dark screenshots; zero-unlabelled inventory established.

## Phase 2 — Icons, ActionRegistry, toolbar (`bc21a40`, `1fd8e70`)

- 22 pinned Lucide `0.469.0` SVGs (ISC) with provenance and checksums; `IconProvider` with a
  theme/HiDPI-aware engine across 4 states and cache invalidation.
- `ActionRegistry`: unique ids, shortcut preservation, conflict detection, shared QAction
  instances across menus/toolbars.
- Toolbar reorganized into 6 logical groups with persistent Icons-only / Icons-and-text /
  Compact modes; `SegmentedControl` for mutually exclusive Before/After with an independent
  Live toggle; `mainToolBar` objectName fixed with stateV2 compatibility verified.

## Phase 3 — Panel architecture (`a35623a`, `bec9792`, `16f5d3e`, `3f92c67`, `e2d86c2`, `d20eeed`)

- Extracted `SeparationsPanel` (+`InkRowDelegate` with swatches, Spot badges, coverage bars,
  Eye/Solo controls), `OverlaysSection` (full box names + color keys), `ObjectsPanel`,
  `PreflightPanel` (collapsible limits, severity counts and filters, explicit states),
  `FixupsPanel` (four persisted collapsible sections); reusable `SectionHeader` and
  `CollapsibleSection`.
- Narrow-width (260–400 px) layouts verified; nine more pinned Lucide icons; `panels_test`.

## Phase 4 — Workspace polish (`5cfe2c3`, `c9f3340`, `53b1e44`, `18c5631`, `2191eb6`)

- `EmptyState` welcome card (Open action, hints, safe recent files, never auto-open).
- `PageView` 1%–6400% zoom API (`setZoom`/`zoomIn`/`zoomOut`/`fitToWidth`) and `ZoomControl`
  (logarithmic slider, editable presets, invalid-input rejection, anti-loop sync).
- `StatusInfoBar`: fast-path readout, preview banner, page counter, dimensions, display-only
  proof indicator, detail PPI; four more pinned Lucide icons.

## Phase 5 — Docking, workspaces, accessibility, DPI (`6ae0f8d`, `db3c043`, `e4afc32`, `89800d9`)

- Four independent dockable/floating/tab-stacked panels with stable ids and visibility actions
  (`Ctrl+Shift+1…4`); `WorkspaceManager` with Default/Inspect/Fix-ups/Focus presets and Focus
  snapshot restore; Workspace menu with Save/Restore/Reset layout.
- Versioned stateV3 persistence with schema validation; legacy stateV2 preserved untouched;
  `ScreenGeometryUtils` multi-monitor recovery; `KeyboardShortcutsDialog` (`F1`) generated from
  the registry; first-show dock activation; three new test targets.

## Phase 6 — Hardening, packaging, release preparation (this phase)

- Dark Phase 5 evidence completed (presets, floating panel, shortcuts dialog).
- `workspace_layout_test` strengthened to assert full document/UI state preservation across
  preset switches (document, page, raster, zoom, overlays, selection, Solo, preflight limits and
  findings, ICC proof indicator, preflight profile, pending rules, Before/After, Live Preview),
  repeated Focus transitions, Focus-exit restart reliability (never traps the user) and a
  12-iteration theme/workspace/floating/visibility stress cycle.
- `MainWindow` gained read-only `selectedCountForTest`/`findingsCountForTest` test views.
- Windows packaging: `scripts\package_windows.bat` stages `dist\LibreXpress-win64\` (exe with
  embedded application icon, Qt runtime + plugins, license notices); verified launching outside
  the source tree with a minimal PATH.
- Documentation: user guide, developer UI architecture guide, release-QA checklist, branch
  integration plan, Phase 6 RC screenshot collection, README updates.
- Application icon (`LibreXpress.ico`, 16–256 px) embedded as Qt window icon and Windows
  executable resource (`d3c3bb9`).

## Controlled integration (post-Phase 6)

`integration/ui-features` (worktree `D:\ketan\github\pdffix_integration`) merges the parallel
`phase5-images-barcodes` work (barcode encode/decode feasibility spike + fixtures) into the
modernized UI. No textual conflict occurred; the spike remains a standalone development
executable and no barcode/image UI exists in the Qt application yet. Details, barcode fixture
results and packaging verification: `INTEGRATION_REPORT.md`. Branch/commit references in
`INTEGRATION_PLAN.md` were recalculated at integration time (ui-modern vs main: ahead 31 /
behind 0 at assessment; 32 / 0 at the integration merge).

## Invariants held across all phases

- 23/23 rendering golden hashes unchanged since Phase 0.
- `core/` untouched; all rendering, ICC, separation, preflight and fix-up algorithms identical.
- No inline per-widget `setStyleSheet` outside `ThemeManager`.
- Accessibility inventory: 0 unlabelled interactive widgets.
