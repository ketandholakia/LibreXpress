# UI modernization — Phase 2 icons, action registry & toolbar

## 1. Icon infrastructure (`app/ui/icons/IconProvider.{h,cpp}`)

- **Pinned upstream assets:** 22 verbatim Lucide SVG icons + ISC `LICENSE` from
  `lucide-icons/lucide` tag `0.469.0` (commit `ea0ac2f92b073b82ef851e11d6d179a9a419e640`). Full
  file list and SHA-256 checksums live in `app/resources/icons/lucide/README.md`.
- **License & notices:** ISC License (portions from Feather Icons under MIT), recorded in
  `app/resources/icons/lucide/LICENSE`, `THIRD_PARTY_NOTICES.md`, and `app/AboutInfo.cpp`
  (verified by `about_info_test`).
- **Rendering & caching:** Embedded via `app/resources/librexpress.qrc` (zero runtime network
  access). `IconProvider` wraps a custom `QIconEngine` (`ThemedSvgIconEngine`) that recolors
  `currentColor` from the active `DesignTokens` across `Normal`, `Active`, `Selected`, and
  `Disabled` states, renders via `QSvgRenderer` at exact HiDPI scales (100%, 125%, 150%, 200%),
  caches pixmaps keyed by `(iconId, resolvedTheme, iconState, logicalSizePx, dprMilli)`, and
  invalidates the pixmap cache automatically on `ThemeManager::themeChanged`.
- **Rendering isolation:** Ink swatches, spot colors, ICC soft proofing, and PDF raster pixels
  never pass through `IconProvider`.

## 2. ActionRegistry (`app/ui/actions/ActionRegistry.{h,cpp}`)

- Centralizes all application `QAction` definitions under stable identifiers (`file.open`,
  `view.fit`, `view.actual`, `select.sameFill`, `select.sameStroke`, `select.clear`,
  `view.before`, `view.after`, `view.livePreview`, `view.toggleBeforeAfter`,
  `preflight.editProfile`, theme/canvas/toolbar mode actions, etc.).
- Rejects empty or duplicate action IDs, validates zero conflicting shortcuts, preserves every
  existing shortcut (`Ctrl+O`, `Ctrl+Q`, `Ctrl+0`, `Ctrl+1`, `Ctrl+Shift+F`, `Ctrl+Shift+S`,
  `Esc`, `Ctrl+R`, `Ctrl+Shift+A`, `Ctrl+B`), preserves existing test `objectName`s, and reuses
  the exact same `QAction*` instances across menus and toolbars.
- `MainWindow` retains full orchestration and signal-connection ownership; no PDF or business logic
  lives in `ActionRegistry`.

## 3. Toolbar redesign & SegmentedControl (`app/ui/widgets/`)

- **Six logical groups** on `mainToolBar` (`ToolbarGroup` containers separated by toolbar
  dividers):
  1. **File:** Open (`folder-open`)
  2. **Navigation:** Fit to window (`maximize-2`), Actual pixels 1:1 (`scan-search`)
  3. **Selection:** Same fill (`paint-bucket`), Same stroke (`pen-tool`), Clear (`circle-x`)
  4. **Comparison:** `SegmentedControl` for mutually exclusive **Before | After** + independent
     checkable **Live** (`zap`) toggle button (never in the same exclusive action group)
  5. **Raster settings:** `Page` spinbox + page count, `Raster` width combo
  6. **Preflight profile:** `Profile` combo + `Edit` (`sliders-horizontal`)
- **Display modes** (`View → Toolbar` and toolbar right-click context menu), persisted under
  `QSettings("ui/toolbarMode")` with safe fallback to `Icons and text`:
  - `Icons only` (20 px icons for secondary actions; technical labels preserved)
  - `Icons and text` (16 px icons + concise text beside icons; default)
  - `Compact` (16 px icons, tighter padding/spacing; technical labels preserved)
- **Label preservation & 1280 px fit:** Before/After, Live, Page, Raster, and Profile remain
  clearly labelled in all three display modes. All six groups fit cleanly within 1280 px width
  in every mode without clipping (verified in `segmented_control_test` and `toolbar_1280px.png`).
- **`mainToolBar` `objectName` compatibility:** Assigned `objectName("mainToolBar")` to eliminate
  Qt's `QMainWindow::saveState()` unnamed-toolbar warning after verifying backward compatibility
  with legacy `stateV2` snapshots (`testStateV2BackwardCompatibility` in `segmented_control_test`).
