# Phase 8.4A verification record

Date: 2026-12-12
Worktree: `D:\ketan\github\pdffix_export`
Branch: `phase8-print-export`
Starting source commit: `3678b8cbb9f3e4399b9c45d95ea03227b1777d4d`
Stable main reference: `60862ce5d03df3cbc061fe5349f06e6e8db1b055`

## Repository and protection checks

- Started at the expected Phase 8.3 commit; source changes were unstaged and new 8.4 files
  untracked (see recorded `git status --short` in the session; no staged diff).
- No active `cmake`, `ninja`, `cl`, `link`, or LibreXpress process was found before qualification.
- `pdffix_desktop` remained on `phase5-images-barcodes` with pre-existing modified barcode files and
  untracked files; it was not modified. Other listed worktrees were not modified.
- Build/test processes were serialized; no concurrent build was started.

## Build and test evidence

- Release x64 targets `export_dialog_test`, `ui_smoke_test`, and `LibreXpress` built successfully
  using the existing configured build directory.
- `export_dialog_test.exe`: passed (Qt offscreen).
- `ui_smoke_test.exe`: passed; printed `0 unlabelled interactive widget(s)`.
- `tiff_separation_export_test.exe`: **1,002,074 checks, 0 failed**. This is core production-backend
  verification and does not replace independent decoding of application-generated outputs.
- Full Release CTest: **31/31 passed**, including `phase7_7_integration_test` and
  `render_golden_test`.
- A separate clean detached worktree at code commit `0dde4347cee3def5c1ec9b7854bfdf06f05a96a5`
  configured with pinned local dependencies, completed a full 221-step Release build, passed
  **31/31 CTest tests**, and passed all 23 golden cases with the same unchanged hash.
- Golden file SHA-256:
  `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`; `git diff --quiet` reported
  unchanged.
- `git diff --check`: passed.
- Existing Phase 8.3 independent TIFF evidence is 21/21 from
  `spikes/evidence/phase8_3/`; this was not re-run as application-generated UI evidence.
- Clean-checkout setup retry log: initial configure could not find Ninja/compiler; the next attempt
  cached the literal `$ninja` token. The following attempt found MSVC but CMake selected a missing
  `mt.exe` and an Embarcadero `rc.exe`. The successful configure explicitly supplied the installed
  Ninja, Windows SDK `mt.exe`/`rc.exe`, and VC/SDK environment paths. The pinned local libtiff
  provenance showed a valid signature for the documented fingerprint; no dependency download or
  shared dependency-tree rebuild was performed.

## Portable candidate evidence

- Created with existing `scripts/package_zip.ps1`, using the current Release build and unique new
  destinations (no existing `dist` directory was overwritten).
- Candidate:
  `dist/LibreXpress-0.1.0-win64-portable-tiff-qa.zip`
- Size: 66,179,392 bytes.
- SHA-256: `2a7f209b03925478eb1c1ca6d892844092f617a0704e3969afe9606ce73b087f`.
- Package scan found the app executable, Qt runtime DLLs/plugins, and license/documentation files;
  no test executable, PDF, ICC/ICM file, local dependency archive, Ghostscript binary, or separate
  libtiff DLL was present. Package policy/script and pinned dependency evidence support static
  libtiff; this scan alone does not prove a clean-machine codec run.
- `dumpbin /dependents` showed Qt and Windows/runtime dependencies and no separate libtiff DLL.
  A byte-string scan then found development paths from `D:\ketan\github\pdffix_export_deps` and
  `C:\src\mupdf` in `LibreXpress.exe`, plus `C:\src\mupdf` in the copied README. This fails the
  requested portable-path gate; candidate is quarantined, not distributed. An initial scan script
  had a Python raw-string syntax error on a trailing backslash; the corrected scan completed and
  produced the findings above.
- Isolated copy launched against `cmyk_spot_test.pdf` with a minimal PATH and Qt offscreen. It
  remained running after startup; `CloseMainWindow()` failed to close it in this offscreen session,
  so the process was force-stopped. This is a **failed graceful-shutdown attempt**, not a graceful
  exit pass. No staged TIFF export, preset persistence, or clean-PC test was completed.

## Not evidenced

No real-desktop screenshots or Light/Dark comparison; no Narrator/NVDA or keyboard-only review; no
100/125/150/200% scaling review; no full actual-application 22-case export matrix; no independent
read-back of a TIFF produced by that matrix; no accepted-After/lifecycle stress; no staged export;
and no staged graceful exit or export. Clean-checkout build/test was performed at
`0dde4347cee3def5c1ec9b7854bfdf06f05a96a5`; subsequent changes are documentation-only. See
`docs/prepress/PHASE8_EXPORT_UI_SPEC.md` for each requirement's status and
`docs/prepress/PHASE8_4_NOTES.md` for the qualification disposition.
