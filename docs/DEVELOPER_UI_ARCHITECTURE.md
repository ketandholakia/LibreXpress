# LibreXpress UI architecture (developer guide)

How the modernized UI is structured, for anyone extending it. The test targets are the fastest
way to explore behavior in practice.

## Design system (`app/ui/theme/`)

- **`DesignTokens.h`** — `DesignTokens` struct with Light/Dark color palettes (surfaces, borders,
  text, accent, states, semantic status, scrollbars), typography, spacing, radii, icon sizes and
  widget metrics; plus WCAG contrast helpers (`relativeLuminance`, `contrastRatio`,
  `contrastingTextFor`). `lightTokens()` / `darkTokens()` are the single color source.
- **`ThemeManager`** — singleton managing Light/Dark/System mode (`ui/theme` QSettings key),
  reacting to `QStyleHints::colorSchemeChanged`, generating `QPalette` + QSS + style tokens, and
  an independent canvas-background mode (`ui/canvasMode`, `ui/canvasCustom`). Emits
  `themeChanged` and `canvasBackgroundChanged`.
- **`LibreXpressStyle`** — `QProxyStyle` over Fusion: metrics, focus rings, HiDPI vector
  checkboxes/radios, spin/combo chevrons.
- **`theme.qss.in`** — the centralized stylesheet embedded in `librexpress.qrc` and expanded by
  `ThemeManager::renderQss()`. **Never call `setStyleSheet()` in application code**; `theme_test`
  enforces this outside `ThemeManager.cpp`.
- **`OverlayColors.h`** — fixed semantic colors for page-box overlays, safe margin, die-line,
  wireframe, selection/hover, page shadow and bleed preview. Independent of themes on purpose.

## Icons (`app/ui/icons/IconProvider.{h,cpp}`)

Loads embedded Lucide SVGs (`app/resources/icons/lucide/`, pinned upstream release recorded in
`README.md`), recolors `currentColor` from `DesignTokens` across Normal/Active/Selected/Disabled,
renders HiDPI via a custom `QIconEngine`, and caches pixmaps by (icon, theme, state, size, dpr).
The cache clears automatically on `themeChanged`. Add new icons by dropping the pinned SVG into
the folder, listing it in `librexpress.qrc`, adding its checksum to the folder README and
registering the id in `icons_test`.

## Actions (`app/ui/actions/ActionRegistry.{h,cpp}`)

Every QAction is registered with a stable id, text, optional icon, shortcut, tooltip, accessible
name/description and objectName. Menus and toolbars share the same instances. Use `actions::*`
constants for ids; never create parallel QActions. `conflictingShortcuts()` must stay empty.

## Reusable widgets (`app/ui/widgets/`)

`SegmentedControl` (Before/After), `ToolbarGroup` + `ToolbarDisplayMode`, `EmptyState`,
`StatusInfoBar` (fast-path readout + embedded `ZoomControl`), `SectionHeader`,
`CollapsibleSection` (QSettings-persisted), `InkRowDelegate`. All are theme-driven presentation
components: they emit user-intent signals and accept typed state; no business logic.

## Panels (`app/ui/panels/`)

`SeparationsPanel` (+`OverlaysSection`), `ObjectsPanel`, `PreflightPanel`, `FixupsPanel`. Each is
hosted by an independent `QDockWidget` (`dockSeparations` / `dockObjects` / `dockPreflight` /
`dockFixups`). `MainWindow` owns documents, engines and state; panels receive typed structs
(`InkRowData`, `ColorTableRow`, `PreflightFindingRow`, `LimitsData`, `FixupCheckState`) and emit
intent signals.

## Workspaces (`app/ui/workspace/`)

`WorkspaceManager` applies presets (Default/Inspect/Fixups/Focus), saves/restores/resets the
versioned `window/stateV3` layout, snapshots Focus arrangements in memory, and keeps docks
reachable. `ScreenGeometryUtils` sanitizes restored geometry against available screens. Do not
place documents or engines here.

## Settings schema

| Key | Meaning |
|---|---|
| `window/geometry` | Main window geometry |
| `window/stateV3` | Dock/toolbar layout (schema version in `workspace/schemaVersion`) |
| `window/stateV2` | Legacy layout — preserved, never applied or deleted |
| `workspace/activePreset` | Last applied preset id |
| `ui/theme`, `ui/canvasMode`, `ui/canvasCustom` | Theme and canvas |
| `ui/toolbarMode`, `ui/sections/*` | Toolbar display mode, collapsible section states |
| `view/livePreview`, `display/cmykProfile`, `display/cmykSimple` | Preview and proof |
| `preflight/profileName`, `preflight/profilePath` | Active preflight profile |
| `files/recent` | Recent documents (max 5) |

## Rendering regression protection

`core/tests/render_golden_test.cpp` hashes 23 composited fixtures and compares against
`testdata/golden/render_hashes.txt`, whose SHA-256 is pinned in the test. UI phases must never
need hash updates. `theme_test` additionally asserts bit-identical PDF pixels across themes,
canvas modes and a no-inline-stylesheet lint over `app/`.

## Tests and screenshots

14 CTest targets: `core_test`, `render_golden_test`, `settings_migration_test`, `about_info_test`,
`splash_test`, `ui_smoke_test`, `theme_test`, `icons_test`, `segmented_control_test`,
`panels_test`, `workspace_test`, `workspace_layout_test`, `screen_geometry_test`,
`accessibility_test`. Run everything with `build.bat`.

Screenshot harnesses (offscreen) write PNG trees when these environment variables are set:
`LX_UI_GRAB_DIR` (ui_smoke_test), `LX_PHASE1_GRAB_DIR` (theme_test), `LX_PHASE2_GRAB_DIR`
(segmented_control_test), `LX_PHASE3_GRAB_DIR` (panels_test), `LX_PHASE4_GRAB_DIR`
(workspace_test), `LX_PHASE5_GRAB_DIR` (workspace_layout_test). Baselines live under
`testdata/ui_baseline/`.

## Packaging

`scripts\package_windows.bat` stages `dist\LibreXpress-win64\` from `build\`: the executable
(includes the embedded `.ico`), windeployqt runtime, plugin directories and the license notices.
Launch the staged exe from outside the source tree to verify.

## Images Panel & Phase 7.7 Integration

- `PlacementLocator` (`core/ImageInspection.h`) binds selections to `(generation, DocumentVersion, previewRevision, pageIndex, paintOrdinal, objectId)` and rejects stale selections.
- `ImageInventoryController` (`app/ImageInventoryController.h/.cpp`) routes scans to `engine_` (`Original`) or `previewEngine_` (`Preview`) with a bounded 8-entry cache and `cancelAndWait()` guards before document load/close.
- `PageView` (`app/PageView.h/.cpp`) renders 4-corner placement-parallelogram highlights (`ImageHighlight`) and provides `ensureImageRectVisible` / `zoomToImageRect`.
