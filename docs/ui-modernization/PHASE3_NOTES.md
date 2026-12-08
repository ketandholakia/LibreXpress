# UI modernization — Phase 3 panel architecture & redesign

## 1. Extracted panel architecture

All four functional panels were extracted sequentially from `MainWindow` into self-contained,
independently dockable `QWidget` components using Phase 1 (`DesignTokens`, `ThemeManager`,
`LibreXpressStyle`, `OverlayColors`, centralized `theme.qss.in`) and Phase 2 (`IconProvider`)
infrastructure — with zero inline `setStyleSheet()` calls (enforced by `theme_test`):

| Component | Path | Responsibility |
|---|---|---|
| `SectionHeader` | `app/ui/widgets/SectionHeader.h` | Compact header bar with title, optional badge, and trailing action slot |
| `CollapsibleSection` | `app/ui/widgets/CollapsibleSection.{h,cpp}` | Keyboard-accessible (`Space`/`Enter`) collapsible section with Lucide chevron & `QSettings("ui/sections/*")` persistence |
| `InkRowDelegate` | `app/ui/widgets/InkRowDelegate.{h,cpp}` | Custom separation row delegate: profile-derived swatch (never theme-recolored), elided ink name, `Spot` badge, compact coverage bar, Lucide `eye`/`eye-off` visibility button, distinct accent Solo `"S"` toggle, and verbatim engine coverage percentage |
| `OverlaysSection` | `app/ui/panels/OverlaysSection.{h,cpp}` | Full page-box names (`MediaBox`, `CropBox`, `BleedBox`, `TrimBox`, `ArtBox`), `Safe margin`, `Highlight die-line spot`, `Wireframe`, `OverlayColors` keys, independent toggles, and `Edit page boxes...` |
| `SeparationsPanel` | `app/ui/panels/SeparationsPanel.{h,cpp}` | Ink list, `All`/`None` actions, explicit empty state, keyboard `Space`/`S` toggling, and embedded `OverlaysSection` |
| `ObjectsPanel` | `app/ui/panels/ObjectsPanel.{h,cpp}` | `Under cursor` (deduplicated fast-path hover card), `Current selection` (count badge + `Same fill`/`Same stroke`/`Clear` actions + details), and `Colors on page` (exact swatches, Fill/Stroke counts, tooltips, double-click & context menu signals) |
| `PreflightPanel` | `app/ui/panels/PreflightPanel.{h,cpp}` | Collapsible `Limits & TAC` section (preserving exact limits, ranges, precision, suffixes), `Findings` with real severity counts & `All`/`Err`/`Warn`/`Info` filtering (no synthetic "Passed" count), WCAG >= 4.5:1 live theme recoloring, explicit `NoDocument`/`NotChecked`/`Checking`/`NoObjects`/`Ready` states, and report actions |
| `FixupsPanel` | `app/ui/panels/FixupsPanel.{h,cpp}` | Frameless scroll container hosting 4 persisted collapsible sections (`Fix-ups`, `Bleed`, `Report` with pending-changes badge, `Legacy colour-replacement rules`) |

## 2. State ownership & docking preparation

- `MainWindow` retains sole ownership of PDF documents, `PdfSeparationEngine`, `PlateState`
  vector, compositing, ICC soft-proofing, `PageObjects`, selection indices, `PreflightProfile`,
  `PreflightFinding` execution, fix-up / color-replacement execution, and Before/After live
  preview.
- Panels communicate exclusively through typed data structs (`InkRowData`, `ColorTableRow`,
  `PreflightFindingRow`, `PreflightPanel::LimitsData`, `FixupsPanel::FixupCheckState`) and
  explicit signals, with zero circular dependencies back into `MainWindow`.
- Existing `toolsDockV2` (`QDockWidget` hosting `toolTabs`) and `window/stateV2` layout
  compatibility are preserved for Phase 3; each panel is now independently hostable by its own
  `QDockWidget` in Phase 5.
- Minimum width of `toolsDockV2` is `260 px`; all four panels are verified automatically at
  `260 px`, `300 px`, `340 px`, and `400 px` in `panels_test`.

## 3. Additional pinned Lucide icons (v0.469.0)

Nine additional verbatim Lucide `0.469.0` SVGs from the same pinned commit
(`ea0ac2f92b073b82ef851e11d6d179a9a419e640`, ISC license) were added to
`app/resources/icons/lucide/` and recorded with SHA-256 checksums in
`app/resources/icons/lucide/README.md`: `chevron-down`, `chevron-right`, `circle-alert`, `copy`,
`download`, `eye-off`, `focus`, `trash-2`, `triangle-alert` (31 embedded Lucide icons total, all
verified by `icons_test`).

## 4. Manual QA item carried forward

- **Live Windows OS theme switching (`View → Theme → System`):** Automated tests verify
  `ThemeManager::resolveTheme()` and `handleSystemColorSchemeChanged()` deterministically, and
  live Windows startup in `System` mode was verified against the host's Light theme
  (`AppsUseLightTheme = 1`), but interactively toggling Windows Personalization Light/Dark mode
  while LibreXpress is running has not been automated and remains a manual QA verification step
  (procedure documented in `PHASE1_NOTES.md`).
