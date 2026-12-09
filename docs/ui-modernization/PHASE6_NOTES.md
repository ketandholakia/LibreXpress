# UI modernization — Phase 6 hardening, QA and release preparation

Phase 6 completed 2026-12-09 on `ui-modern`. This document records what was verified, fixed and
staged in the final phase.

## 1. Phase 5 outstanding items completed

- **Dark theme visual evidence** (§4.1): `testdata/ui_baseline/phase5-dark/` now contains all
  four workspace presets, the floating Separations panel and the keyboard-shortcut reference
  dialog, captured by `workspace_layout_test` in Dark theme.
- **Workspace state preservation** (§4.2): `workspace_layout_test` now asserts preservation of
  the open document, Solo/visibility state, exact coverage strings, page-box overlays, object
  selection, raster width, zoom, page number, preflight limits (TAC), finding counts, ICC proof
  indicator, preflight profile, one pending conversion rule and Before/After + Live Preview state
  across Inspect and Fix-ups preset switches. Workspace changes never execute, discard or save
  document modifications (verified via the pending-rule count and unmodified document).
- **Focus workspace** (§4.3): repeated Focus/restore transitions verified; exiting while Focus
  is active was tested end-to-end — `workspace_layout_test` saves stateV3 while Focus is active,
  constructs a fresh `MainWindow` (simulated restart) and verifies the user is not trapped:
  `ensureDocksAccessible()` reopens a tool dock and `Restore saved layout` still works.
- **Manual QA backlog** (§4.4): recorded in `RELEASE_QA_CHECKLIST.md` as PENDING items; nothing
  was claimed as performed that wasn't.

## 2. UI consistency audit (§5)

All screens and dialogs were inspected through the Phase 6 screenshot collection (Light and
Dark): main window, welcome card, all four panels, page-box/profile-editor/About dialogs, the
keyboard-shortcut reference, empty states, the preview banner, toolbar modes and disabled
states. The audit found and fixed:

- **Fixed:** the profile-editor dialog screenshot capture — after Phase 2 turned
  `Edit profile...` into an icon/short-caption `QToolButton`, `theme_test`'s dialog-capture
  helper no longer matched it. The helper now matches on accessible names and mnemonic-stripped
  toolbar captions (`dialog_profile_editor.png` restored in Phase 1/6 collections).

No scattered per-widget stylesheets were introduced; `theme_test`'s lint still passes.

## 3. Functional regression matrix (§6)

Executed across the 14 CTest targets (offscreen) plus the live desktop launch:

- **Document lifecycle**: menu/toolbar/EmptyState/double-click/drag-drop open, `Ctrl+O`,
  recent documents, missing-recent recovery, invalid-file handling, document replacement,
  multi-page navigation — `ui_smoke_test`, `workspace_test`, `workspace_layout_test`.
- **PDF inspection**: separation list/coverage/visibility/Solo, cursor readout, TAC highlight,
  object inspection, same-fill/stroke, selection clear, page boxes, safe margins, die-line,
  wireframe — `ui_smoke_test`, `panels_test`, `accessibility_test`.
- **Color management**: ICC profile load + proof (fixture checksum), spot swatches, proof
  switching, canvas independence, theme switching with a loaded document — `theme_test`,
  `workspace_test`, `render_golden_test`.
- **Preflight**: profile selection, limit editing, all-pages checks, severity filters, findings
  navigation, copy/export — `panels_test`, `workspace_layout_test`.
- **Fix-ups**: rules, spot-to-CMYK, hairline/text/dieline fix-ups, bleed workflow, preview,
  Before/After, Live Preview, save-fixed, copy/export, legacy rules — `panels_test`,
  `workspace_test`, `workspace_layout_test`.
- **Workspace**: presets, floating/docking, tab stacking, hide/show, save/restore/reset,
  restart persistence, corrupt recovery, geometry recovery — `workspace_layout_test`,
  `screen_geometry_test`.

Stress scenarios (§7) ran inside `workspace_layout_test`: 12 iterations of theme + preset +
floating + visibility cycling, and 4 repeated Focus/restore transitions, with post-stress
sanity checks (dock structure, document intact, zero shortcut conflicts). No crashes, leaks or
stale states observed.

## 4. Accessibility, DPI and monitors (§8, §10)

- Automated: zero unlabelled widgets; ink rows expose name/coverage/solo semantics with
  keyboard operation (`Space`/`S`); SegmentedControl reports state and disabled-After behavior;
  zoom controls, collapsible sections, dock visibility actions, workspace actions and the
  shortcut reference all verified in `accessibility_test`.
- **Simulated vs real:** icon/layout rendering at 100–200 % DPR and screen-geometry recovery
  are simulated (offscreen). Real desktop checks — Narrator, OS Light/Dark switching,
  125 %/150 % scaling, multi-monitor and monitor-removal — were **not** performed here and are
  recorded as PENDING release QA in `RELEASE_QA_CHECKLIST.md`.

## 5. Packaging (§9)

`scripts\package_windows.bat` stages `dist\LibreXpress-win64\` from `build\`: `LibreXpress.exe`
(with the embedded multi-size application icon), all Qt runtime DLLs deployed by windeployqt,
plugin directories (platforms, styles, imageformats, iconengines, tls, networkinformation,
generic) and LICENSE / NOTICE / THIRD_PARTY_NOTICES.md / README.md.

Verified: the staged folder was copied to `%TEMP%` and launched with a minimal PATH
(`C:\Windows\System32;C:\Windows`) — the application opened `cmyk_spot_test.pdf` and exited 0.
No source-tree or developer-PATH dependency. The staged package deliberately excludes the ICC
test fixture, test executables and build artifacts. A real clean-machine test remains manual QA.

## 6. License audit (§10)

Documented in `RELEASE_QA_CHECKLIST.md`. Public-release blockers:

1. **ICC fixture redistribution** — `testdata/icc/artifex_cmyk_swop.icc` must not ship in
   release artifacts until redistribution rights are confirmed (already excluded from the
   staged package).
2. **Qt LGPL-3.0 source offer** for the exact Qt 6.8.3 build must accompany any public build.
3. MuPDF AGPL obligations apply to any distribution (already documented in
   THIRD_PARTY_NOTICES.md).

The Lucide ISC/MIT notice, AGPL license and third-party notices are shipped in the staged
package and described accurately in the About dialog.

## 7. Branch integration readiness (§14)

See `INTEGRATION_PLAN.md` (read-only assessment): `ui-modern` can fast-forward `main` and
`live-preview`; `phase5-images-barcodes` merges afterwards with a single, well-localized
`CMakeLists.txt` conflict. No merge was performed.

## 8. Files changed in Phase 6

- Tests: `app/tests/workspace_layout_test.cpp` (state preservation, Focus restart, stress,
  Light+Dark grabs), `app/tests/theme_test.cpp` (dialog-capture matching), `app/tests/icons_test.cpp`
  (application icon), `app/MainWindow.{h,cpp}` (test state views, first-show sync, icon).
- Packaging: `scripts/package_windows.bat`, `.gitignore` (dist/).
- Application icon: `app/resources/LibreXpress.ico`, `librexpress.rc`, `librexpress.qrc`,
  `app/main.cpp`.
- Docs: `docs/USER_GUIDE.md`, `docs/DEVELOPER_UI_ARCHITECTURE.md`,
  `docs/ui-modernization/PHASE6_NOTES.md`, `UI_MODERNIZATION_SUMMARY.md`,
  `RELEASE_QA_CHECKLIST.md`, `INTEGRATION_PLAN.md`, `README.md`,
  `testdata/ui_baseline/README.md`.
- Screenshots: `testdata/ui_baseline/phase5-dark/` (6), `phase5-light/shortcuts_dialog.png`,
  `phase6-light/` (24), `phase6-dark/` (24); Phase 1–4 baseline trees refreshed from the
  current build.
