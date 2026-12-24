# Phase 8.4 — TIFF print-export UI and controller

Status: implementation and verification notes for the native Qt 6 TIFF workflow.

## Scope

Phase 8.4 adds File → Export → Export for Print, a focused native Widgets dialog, and an
`ExportController` that calls the existing immutable-source, planning, `ExportJob`, and
`TiffExportBackend` pipeline. It does not add another renderer or expose EPS/PostScript.

The dialog supports Original and a currently accepted After-preview revision, page scopes and PDF
boxes, supported TIFF color/layout/depth/compression/container/raster options, independent ink
selection, planned filenames and resource estimates, asynchronous status/progress, cancellation,
and a result/cleanup report. It is modeless so the main window stays usable; an open-document
generation change invalidates inspection, while a submitted export continues from its private
snapshot. Main-window shutdown cancels/joins child export workers before generation state is
destroyed. User settings are remembered; named presets serialize options only.
Preset JSON version 1 intentionally excludes input/output paths and document-specific ink selections.

## Capability and limitation language

- 1-bit output is named **Threshold — Not Screened**. No screening, calibration curve, minimum dot,
  or RIP result is implied.
- Inventory coverage comes from the existing reduced-resolution preflight pass. A preview reading
  of zero is labelled preliminary and is not evidence of zero coverage in the export-resolution
  render. The TIFF backend makes the final per-page absent/blank decision.
- The planner's memory and disk figures are estimates, not hard OS limits. Unsafe pages/strategies
  and unsupported page geometry are refused; the requested DPI is never silently lowered. The
  displayed temporary-disk total includes the retained inspection snapshot and the job-owned copy;
  the planner's staging limit covers staged outputs/adjusted copies, not those source copies.
- ICC embedding and destination-profile conversion remain unavailable. RGB is direct output, not
  CMYK proof. BigTIFF over 4 GiB and external RIP/CorelDRAW interoperability remain unqualified.
- Existing outputs are never overwritten. Export runs against its own snapshot; viewer navigation
  does not affect the submitted job. Cancellation is cooperative and waits for a safe backend
  checkpoint.

The libtiff dependency evidence remains `PHASE8_2_DEPENDENCIES.md` and `spikes/evidence/phase8_3/`.
Its pinned 4.7.2 provenance declares CCITT support; the UI also queries the linked codec at runtime.
Known Phase 7.7 timing risk and Phase 8.2A band-fidelity constraints remain unchanged. In particular,
the recorded 150-page scan timer has P99/worst **83.35 ms** (`PHASE7_7_NOTES.md` §9), and the
pathological single-page MuPDF decode cancellation limitation remains documented there. The current
Phase 7.7 integration test passed in this run; that does not erase the previously measured tail.

## Tests

`export_dialog_test` is an offscreen UI/controller integration test. It opens the dialog on a real
PDF, checks asynchronous inspection and ink inventory, and performs a low-resolution grayscale
export through the production controller/job/backend into a temporary folder, then cancels a second
job and checks that no partial TIFF was published. It also verifies preset restoration and that EPS
and PostScript are absent from the selectable modes. `ui_smoke_test` checks the registered File-menu
action and modeless behavior. The pre-existing `tiff_separation_export_test`,
`export_job_test`, golden render test and full CTest suite remain separate gates.

Final automated run (Release x64, Qt offscreen, 2026-12-12): CTest **31/31 passed**, including the
new `export_dialog_test`; `ui_smoke_test` passed and reported zero unlabelled interactive widgets.
`render_golden_test` passed in CTest, and the protected golden file remains SHA-256
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`. The independent TIFF
validation remains the Phase 8.3 evidence run (21/21), not a newly repeated Phase 8.4 gate.

## Manual check still required

Before release, inspect the dialog at normal and high-DPI Windows scaling, keyboard-only and screen
reader navigation, large multi-page documents, real cancellation, and an accepted After preview.
Third-party RIP/CorelDRAW interoperability and completed >4 GiB BigTIFF remain pending; Phase 8.5
and EPS/PostScript are explicitly outside this report.
