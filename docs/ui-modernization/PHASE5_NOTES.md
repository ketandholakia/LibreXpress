# UI modernization — Phase 5 docking, workspace management, accessibility & DPI

## 1. Docking architecture

The single `toolsDockV2` host was replaced with four independent native `QDockWidget`s, each with
one authoritative panel instance and stable objectNames:

| Dock objectName | Panel | Visibility action (shortcut) |
|---|---|---|
| `dockSeparations` | `SeparationsPanel` (+ `OverlaysSection`) | `panels.separations` (`Ctrl+Shift+1`) |
| `dockObjects` | `ObjectsPanel` | `panels.objects` (`Ctrl+Shift+2`) |
| `dockPreflight` | `PreflightPanel` | `panels.preflight` (`Ctrl+Shift+3`) |
| `dockFixups` | `FixupsPanel` | `panels.fixups` (`Ctrl+Shift+4`) |

- Docks dock left/right, float, tab-stack (`tabifyDockWidget`), split (`splitDockWidget`),
  resize (`resizeDocks`), close, and restore via `saveState`/`restoreState`.
- Visibility actions are checkable, stay synchronized bidirectionally with dock visibility
  (tab-aware), and carry accessible names/descriptions.
- First show raises `dockSeparations` deterministically and resyncs panel/workspace actions
  (`MainWindow::showEvent`), since Qt resolves tabified visibility only once shown.
- Only native QMainWindow docking is used; no external docking framework.
- Preset application (`WorkspaceManager::applyPreset`) hides every dock, re-adds participants to
  their target areas (dissolving stale tab groups), shows/raises participants, tabifies columns
  with the first dock active, and hides excluded docks last — so excluded panels reliably stay
  hidden and no widgets are recreated (signal connections are never duplicated).

## 2. WorkspaceManager & presets

`app/ui/workspace/WorkspaceManager.{h,cpp}` is a layout-only component (no documents, edit rules,
separation state, preflight processing, or engines). Built-in presets:

- **Default** — all four panels tabified in the left area (familiar arrangement).
- **Inspect** — Separations left; Objects + Preflight tab-stacked right; Fix-ups hidden.
- **Fix-ups** — Separations left; Fix-ups + Preflight tab-stacked right; Objects hidden.
- **Focus** — hides all tool panels for maximum canvas; snapshots the arrangement in memory
  (`saveState`) and never writes layout settings while active; `Restore previous workspace`
  (`Ctrl+Shift+F12`) restores the exact snapshot.

Additional controls: **Save current layout**, **Restore saved layout**, **Reset layout**, plus a
View → Workspace → Panels submenu with the four visibility toggles and a **Focus canvas** action
(`F11`). New shortcuts verified conflict-free (`ActionRegistry::conflictingShortcuts`).

## 3. Persistence & migration (stateV3)

- `window/stateV3` (opaque `saveState` data), `workspace/schemaVersion` = 3, and
  `workspace/activePreset` are stored separately from `window/geometry`.
- Validation (`validateStateV3`) requires non-empty data and schema version 3; corrupt data,
  wrong versions, or empty values fall back to the Default preset with a status message.
- **stateV2 is preserved untouched** — read-only compatibility: its single-Tools-dock topology is
  incompatible with the independent docks, so it is never applied, and it is never deleted
  (`workspace_layout_test` asserts the exact bytes survive construction and workspace changes).
- Theme, canvas, preflight profile, recent files, and toolbar preferences are unrelated keys and
  are never reset by layout operations.

## 4. Multi-monitor handling

`app/ui/workspace/ScreenGeometryUtils.{h,cpp}` provides `availableUnion`,
`isVisibleOnAnyScreen` (20 % visibility threshold), and `sanitizedGeometry` (moves windows that
are not meaningfully visible onto a fallback screen, clamping oversized frames while preserving
usable minimum sizes and valid negative coordinates). `WorkspaceManager::ensureDocksAccessible`
applies it to floating docks and guarantees at least one tool dock remains visible. Verified with
deterministic simulated layouts in `screen_geometry_test` (QScreen cannot be instantiated
offscreen, so real-display multi-monitor checks remain manual QA).

## 5. Accessibility & keyboard

- Every dock, workspace action, and panel action exposes accessible names/descriptions;
  `InkRowDelegate` rows expose `AccessibleTextRole`/`AccessibleDescriptionRole` including the
  solo hint and coverage ("percent"); `SegmentedControl` exposes name, description, and correct
  disabled-state behavior for the After segment (`accessibility_test`).
- `KeyboardShortcutsDialog` (Help → Keyboard shortcuts, `F1`) is generated live from the
  `ActionRegistry` — it can never drift from the real action set.
- Tab order: canvas → page spin → raster width → profile.
- Real screen-reader (Narrator) verification was **not** performed in this phase — the widget
  metadata level is verified automatically; live Narrator checks remain manual QA.

## 6. DPI verification

Simulated DPR rendering (offscreen `QImage` with `setDevicePixelRatio` 1.0/1.25/1.5/2.0) verifies
crisp icons and layouts in `icons_test`; all widgets use device-independent sizes and the shared
`IconProvider` pipeline (no physical-pixel assumptions). Live desktop checks at 125 %/150 %
Windows scaling and window moves between mixed-DPI displays remain manual QA.

## 7. Manual QA items not completed

- Live Windows Narrator verification of ink visibility/solo/coverage, Before/After, collapsible
  sections, zoom and workspace actions.
- Real multi-monitor and mixed-DPI desktop verification (connect/disconnect a second monitor).
- Live Windows OS Light/Dark theme switching under `View → Theme → System` (carried from Phase 1).

## 8. Testing

14 CTest targets pass (11 prior + `workspace_layout_test`, `screen_geometry_test`,
`accessibility_test`); all 23 rendering golden hashes unchanged; `ui_smoke_test` continues to
report 0 unlabelled interactive widgets. Screenshots in
`testdata/ui_baseline/phase5-light/` (workspace presets, floating panel) were captured by
`workspace_layout_test`; Dark-theme preset captures remain available via the same harness on a
Dark-theme host run.
