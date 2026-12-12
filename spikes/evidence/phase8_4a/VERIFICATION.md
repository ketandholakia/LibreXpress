# Phase 8.4A verification record

Date: 2026-12-12  
Worktree: `D:\ketan\github\pdffix_export`  
Branch: `phase8-print-export`  
Starting source commit: `3678b8cbb9f3e4399b9c45d95ea03227b1777d4d`  
Stable main reference: `60862ce5d03df3cbc061fe5349f06e6e8db1b055`

## Repository and protection checks

- Started at the expected Phase 8.3 commit; source changes were unstaged/unstaged and new 8.4 files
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
- Full Release CTest: **31/31 passed**, including `phase7_7_integration_test` and
  `render_golden_test`.
- Golden file SHA-256:
  `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`; `git diff --quiet` reported
  unchanged.
- `git diff --check`: passed.
- Existing Phase 8.3 independent TIFF evidence is 21/21 from
  `spikes/evidence/phase8_3/`; this was not re-run as application-generated UI evidence.

## Portable candidate evidence

- Created with existing `scripts/package_zip.ps1`, using the current Release build and unique new
  destinations (no existing `dist` directory was overwritten).
- Candidate:
  `dist/LibreXpress-0.1.0-win64-portable-tiff-qa.zip`
- Size: 66,177,715 bytes.
- SHA-256: `f7af4d7efbc5f7d8a59258ebc0809a891030dd24d31242fe26466e4b39c3736f`.
- Package scan found the app executable, Qt runtime DLLs/plugins, and license/documentation files;
  no test executable, PDF, ICC/ICM file, local dependency archive, Ghostscript binary, or separate
  libtiff DLL was present. Package policy/script and pinned dependency evidence support static
  libtiff; this scan alone does not prove a clean-machine codec run.
- Isolated copy launched against `cmyk_spot_test.pdf` with a minimal PATH and Qt offscreen. It
  remained running after startup; `CloseMainWindow()` failed to close it in this offscreen session,
  so the process was force-stopped. This is a **failed graceful-shutdown attempt**, not a graceful
  exit pass. No staged TIFF export, preset persistence, or clean-PC test was completed.

## Not evidenced

No real-desktop screenshots or Light/Dark comparison; no Narrator/NVDA or keyboard-only review; no
100/125/150/200% scaling review; no full actual-application 22-case export matrix; no independent
read-back of a TIFF produced by that matrix; no accepted-After/lifecycle stress; no staged export;
no fresh checkout from a final source commit. See `docs/prepress/PHASE8_EXPORT_UI_SPEC.md` for each
requirement's status and `docs/prepress/PHASE8_4_NOTES.md` for the qualification disposition.
