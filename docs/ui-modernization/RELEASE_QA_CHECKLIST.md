# UI modernization release-QA checklist

Status legend: **PASS** (verified), **SIM** (verified via simulated/offscreen test only),
**PENDING** (manual QA not yet performed), **BLOCKER** (must resolve before public release).

## Automated gates (all run via `build.bat`)

| Gate | Status |
|---|---|
| Standard `build.bat` completes (Release, MuPDF linked) | **PASS** |
| All 14 CTest targets pass | **PASS** |
| 23/23 rendering golden hashes unchanged | **PASS** |
| No inline per-widget `setStyleSheet` outside ThemeManager | **PASS** (`theme_test` lint) |
| No unlabelled interactive widgets | **PASS** (`ui_smoke_test` = 0) |
| No duplicate registered action identifiers | **PASS** (`ActionRegistry` rejects duplicates; `segmented_control_test`) |
| No conflicting registered shortcuts | **PASS** (`ActionRegistry::conflictingShortcuts`, asserted in 3 tests) |
| No document-state loss caused by workspace changes | **PASS** (`workspace_layout_test` state-preservation section) |
| Standard executable launches and opens a representative PDF | **PASS** (exit code 0, title verified) |
| Staged package launches outside the source tree with minimal PATH | **PASS** (dist copy to %TEMP%, exit 0) |

## Accessibility

| Item | Status |
|---|---|
| Accessible names/descriptions on all interactive widgets | **PASS** (inventory = 0 unlabelled) |
| Ink row semantics (name, coverage, solo, visibility) | **PASS** (metadata verified in `accessibility_test`) |
| Keyboard operation of ink visibility (`Space`) and Solo (`S`) | **PASS** (`panels_test`, `workspace_layout_test`) |
| SegmentedControl state reporting and disabled-After behavior | **PASS** |
| Keyboard-shortcut reference generated from registry | **PASS** (`F1`, verified in `accessibility_test`) |
| Windows Narrator end-to-end operation | **PENDING** (manual QA) |

## Display / monitors

| Item | Status |
|---|---|
| 100 %–200 % simulated-DPI icon and layout rendering | **SIM** (`icons_test`, `hidpi` screenshots) |
| Real desktop 125 %/150 %/200 % scaling | **PENDING** (manual QA) |
| Multi-monitor, mixed-DPI, monitor-removal recovery | **SIM** for geometry math (`screen_geometry_test`); **PENDING** real desktop |
| Floating panels across monitors | **PENDING** (real desktop) |

## Theme / OS integration

| Item | Status |
|---|---|
| Light/Dark in-app themes and live switching | **PASS** |
| Windows OS Light/Dark under `View → Theme → System` | **PENDING** (manual QA; signal path verified in `theme_test`) |

## Third-party licensing and redistribution

| Item | Status |
|---|---|
| LibreXpress AGPL-3.0-or-later (LICENSE + NOTICE shipped) | **PASS** |
| Lucide icons ISC/MIT notice shipped (`app/resources/icons/lucide/LICENSE` + THIRD_PARTY_NOTICES) | **PASS** |
| Qt LGPL-3.0 dynamic linking + notices + source offer | **PASS** with obligation: a public release must include or link the exact Qt 6.8.3 source offer |
| MuPDF AGPL-3.0-or-later notices | **PASS** (whole-workstation license applies) |
| Microsoft runtime (`vc_redist.x64.exe` shipped by windeployqt) | **PASS** (redistributable; document installer requirement for offline users) |
| ICC fixture `artifex_cmyk_swop.icc` redistribution | **BLOCKER for public release** — test fixture only; the release distribution must not ship the ICC test profile until its redistribution rights are confirmed. It is not copied into the staged `dist/` package (verified: dist contains only exe/DLLs/notices). |
| Pantone names in test fixtures | Not redistributed in the package; no Pantone data shipped — **PASS** |

## Public-release blockers summary

1. ICC fixture redistribution rights unresolved (fixture must be excluded from release
   artifacts — already excluded from the staged package).
2. Qt 6.8.3 source-offer obligation for LGPL compliance must be arranged for any public build.
3. Pending manual QA: Narrator, real OS theme switching, real multi-monitor/mixed-DPI runs.
