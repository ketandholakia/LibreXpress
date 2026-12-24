# Phase 8.4A — TIFF export UI qualification notes

## Scope and disposition

This is a qualification record for the TIFF-only Phase 8.4 UI/controller work. It is not a Phase 8.5
authorization. EPS/PostScript work, release promotion, publication, and external RIP qualification
remain out of scope.

The audit started at baseline `3678b8cbb9f3e4399b9c45d95ea03227b1777d4d` on
`phase8-print-export`; that initial tree had unstaged modifications and untracked Phase 8.4 files.
The implementation and qualification notes were committed locally in logical stages. The working
branch remains separate from stable main `60862ce5d03df3cbc061fe5349f06e6e8db1b055`; no merge,
push, tag, or publication was performed.

## Automated evidence

- Release x64 build of `LibreXpress`, `export_dialog_test`, `ui_smoke_test`, and the separation suite
  succeeded after stale-generation and manifest qualification changes.
- `export_dialog_test` and `ui_smoke_test` passed directly using Qt's offscreen platform;
  `tiff_separation_export_test` reported **1,002,074 checks, 0 failed**.
- Full Release CTest run: **31/31 passed**. This verifies the registered tests only; it does not
  qualify every UI control, mode, actual-application export, screen-reader behavior, or deployment.
- Rendering golden file SHA-256 is
  `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` and was unchanged.
- `git diff --check` passed. CRLF-normalization notices from Git were informational.
- Existing Phase 7.7 event-loop timing evidence remains relevant: P99/worst 5 ms timer scheduling
  delay was 83.35 ms during a 150-page scan. A passing integration test does not remove that tail
  risk. The pathological single-page MuPDF decode cancellation limitation is still documented in
  `PHASE7_7_NOTES.md`.

## Qualification blockers and boundaries

No real desktop visual, keyboard-only, Narrator/NVDA, or multi-scale DPI review was performed. No
screenshots are represented as real-desktop evidence. No application-generated file from the
requested 22-case matrix has been independently decoded for this qualification. Existing core
separation evidence is not a substitute for those checks.

The modeless dialog captures source paths, generation, accepted preview revision, and current page
when it opens; the displayed filename and current-page label state that captured scope. The
generation guard rejects stale inspection completion and refuses submission when the document
generation changes; a test verifies that an old inspection cannot start a job. The full
new-document/preview/viewer lifecycle was not exercised interactively.

The settings page is a scroll area and has a nominal minimum size of 880×640 logical pixels, but
small-resolution fit, focus order, long colorant/filename rendering, and 100/125/150/200% scaling
are unverified. No claim of accessibility or high-DPI qualification is made.

An internal candidate was produced and launched from an isolated copy, but its portability audit
found compiled-in development paths in `LibreXpress.exe` and `C:\src\mupdf` in the packaged README.
It is quarantined and is **not suitable for distribution**. Offscreen shutdown did not complete
gracefully; no staged TIFF export or preset persistence was exercised. See
`docs/deployment/CLEAN_PC_QA_REPORT.md`; do not treat older ZIPs as this candidate.

## Ink semantics

The ink table explicitly calls reduced-resolution values preliminary and says a preview zero is
not authoritative. Core planning uses declared per-page ink identities; its absent-ink policy is
not based on a zero preview sample. The separation backend renders selected plates and distinguishes
undeclared from declared colorants. The manifest now includes a limitation explaining that
`PresentZeroCoverage` is only a preliminary reduced-resolution measurement; the separation suite
passed after this change. The requested new UI qualification fixtures for thin technical lines, tiny
spots, white artwork, and varnish were not separately exercised here; those UI edge cases remain
unverified.

## Decision

**NO-GO for Phase 8.5 authorization on the evidence collected here.** This is not a rejection of the
8.4 implementation: its automated gate passed. It means the additional qualification requested in
8.4A-interactive lifecycle, actual application export matrix, independent read-back, screenshots/
accessibility/DPI, and staged candidate verification-must be completed and reviewed by the owner
before Phase 8.5. This report itself does not authorize 8.5.

## Phase 8.4B deployment remediation update (2026-12-12)

The deployment-path remediation, isolated pinned dependency rebuilds, strict package audit, fresh
out-of-tree Release build (221/221), CTest (31/31), separation TIFF suite (1,002,074 checks, zero
failures), and golden rendering (23/23; supplied `render_hashes.txt` hash verified) are recorded in
`PHASE8_4B_DEPLOYMENT_REPORT.md`. QA2 passed package audit and staged minimal-PATH startup/open/close
with exit code 0. It is internal QA only.

**Acceptance remains NO-GO.** No actual-app matrix export was performed, no app-generated TIFF was
independently decoded, and lifecycle, real-desktop, accessibility, mixed-DPI, fresh-checkout, and
external qualifications remain open. Do not begin Phase 8.5.
