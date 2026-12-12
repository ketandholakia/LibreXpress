# Phase 8.4A — TIFF export UI qualification notes

## Scope and disposition

This is a qualification record for the TIFF-only Phase 8.4 UI/controller work. It is not a Phase 8.5
authorization. EPS/PostScript work, release promotion, publication, and external RIP qualification
remain out of scope.

The code at baseline commit `3678b8cbb9f3e4399b9c45d95ea03227b1777d4d` is modified in the working tree;
the Phase 8.4 implementation has not yet been committed. At the initial audit the branch was
`phase8-print-export`, with no staged changes and these Phase 8.4 files untracked: controller,
dialog, dialog test, and UI report. Other modified files are listed by `git status`; preserve all
until reviewed. Stable main is `60862ce5d03df3cbc061fe5349f06e6e8db1b055`.

## Automated evidence

- Release x64 build of `LibreXpress`, `export_dialog_test`, and `ui_smoke_test` succeeded.
- `export_dialog_test` and `ui_smoke_test` passed directly using Qt's offscreen platform.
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

The current modeless dialog captures source paths, generation, accepted preview revision, and current
page when it is opened. It snapshots asynchronously and submitted jobs use their own snapshot. The
new-document/viewer-change lifecycle was not exercised interactively. In particular, the source is
not prominently named in the dialog, and a dialog left open across document replacement requires
manual qualification before the UI can be called stale-source-safe. The UI test only covers the
tested open/inspect/export/cancel route.

The settings page is a scroll area and has a nominal minimum size of 880×640 logical pixels, but
small-resolution fit, focus order, long colorant/filename rendering, and 100/125/150/200% scaling
are unverified. No claim of accessibility or high-DPI qualification is made.

The package scripts exist, but no Phase 8.4A candidate ZIP, isolated extraction launch, staged
application export, or clean-PC run is evidenced by this document. Use the deployment documents for
the pre-existing package baseline; do not treat an older ZIP hash as this candidate.

## Ink semantics

The ink table explicitly calls reduced-resolution values preliminary and says a preview zero is
not authoritative. Core planning uses declared per-page ink identities; its absent-ink policy is
not based on a zero preview sample. The separation backend renders selected plates and distinguishes
undeclared from declared colorants. The manifest records the source snapshot, selected identities,
per-page presence, files, hashes, and limitations. The requested new qualification fixtures for
thin technical lines, tiny spots, white artwork, and varnish were not separately exercised here;
therefore those edge cases remain unverified for the UI qualification.

## Decision

**NO-GO for Phase 8.5 authorization on the evidence collected here.** This is not a rejection of the
8.4 implementation: its automated gate passed. It means the additional qualification requested in
8.4A—interactive lifecycle, actual application export matrix, independent read-back, screenshots/
accessibility/DPI, and staged candidate verification—must be completed and reviewed by the owner
before Phase 8.5. This report itself does not authorize 8.5.
