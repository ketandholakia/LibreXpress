# QR-5B: Export QA Test Presets — Implementation & Qualification Report

- **Branch:** `quality/core-print-remediation`
- **Starting HEAD:** `cec39f556150c0ac5dca4d6be84ee9cfc348d1ad` (QR-5A)
- **Implementation Commit:** `5b80a24b98abee414bea1c4964787fb328767d6b` (`QR-5B: add built-in TIFF export QA presets`)
- **Test & Fixture Commit:** `3a8c533` (`QR-5B: add preset regression tests and fixture`)
- **Local Release Build:** `D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe`
  - SHA-256: `E08BBFAD6BED9FCA00D6E3E4D0172CFAEC75572DB2845CEBE0C5C90A4129C9E9`
- **Fresh Detached Checkout Build:** `D:\ketan\github\pdffix_quality_deps\qr5b_fresh_build\LibreXpress.exe` (built from `D:\ketan\github\pdffix_quality_deps\qr5b_fresh_source` at `3a8c533`)
  - SHA-256: `8738586DF3008DB932B3B5E9BE0B63F68A5F83AF670834ED6A8D5B5FFC7C15AE`
- **Approved Golden Manifest (`testdata/golden/render_hashes.txt`) SHA-256:**
  - `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` (unchanged)

## 1. Scope & Architecture

QR-5B adds 20 built-in, read-only QA presets (`QA-01` through `QA-20`) to **Export for Print** (`ExportForPrintDialog`) using the existing JSON preset schema and option validation path, without modifying the TIFF rendering engine, planner safety rules, or `OutputTransaction` publication guarantees.

### Key Files Changed
- `app/ui/dialogs/ExportQaPresets.h`, `app/ui/dialogs/ExportQaPresets.cpp`: Defines `QaExportPreset`, `builtInQaExportPresets()` (`QA-01`..`QA-20`), `findBuiltInQaExportPreset()`, and `isBuiltInQaPresetName()`.
- `CMakeLists.txt`: Registers `app/ui/dialogs/ExportQaPresets.cpp` in `librexpress_app`.
- `app/ui/dialogs/ExportForPrintDialog.h`, `app/ui/dialogs/ExportForPrintDialog.cpp`:
  - Separates user presets from a disabled `"Built-in QA Presets (Read-Only)"` section header and `qa:QA-01`..`qa:QA-20` entries in `exportPreset`.
  - Adds `exportPresetDescription` label showing the active preset's verification guidance or `Modified (from <id> — <name>)` when any option diverges from the loaded preset.
  - Disables `Delete` for built-in QA presets and guards `Save` / `Import` against overwriting reserved built-in QA preset names.
  - Clears `ackTechFoldCheck_` and `ackTechFoldKey_` on preset load (and never serializes `acknowledgeTechnicalInkFold` or `acknowledgedTechnicalFoldKey` into presets).
  - Extends JSON preset schema support with `"technicalInks"` and `"allPages"` so QA-15/QA-16 and full-document defaults round-trip through the existing preset loader.
- `testdata/qr5b/qr5b_missing_plate_2page.pdf`: 2-page fixture (Page 1: Cyan + `DieCut` + `PANTONE 485 C`; Page 2: Cyan only) for `QA-19`.
- `app/tests/export_dialog_test.cpp`: Verifies 20 unique QA IDs, read-only Delete button, `QA-04 -> QA-01` `Bits8` reset, `QA-14` 600 DPI, `Modified` indicator, and `QA-16` acknowledgement reset.
- `app/tests/export_app_integration_test.cpp`: Adds `runQr5bQaPresetScenarios()` executing real end-to-end application exports for `QA-01`, `QA-04`, `QA-08`, `QA-09`, `QA-15`, `QA-16`, `QA-19`, and `QA-20`, plus hermetic `QSettings().clear()` at startup.

## 2. Verification Summary

| Check | Local Release | Fresh Detached Checkout (`3a8c533`) | Evidence |
|---|---:|---:|---|
| Release build (compile pool 4, link pool 1) | PASS | PASS (`284/284`) | `spikes/evidence/quality/qr5b/local_build.log`, `fresh_build.log` |
| Serial CTest (`-j 1`) | **51/51** (308.40 s) | **51/51** (404.08 s) | `spikes/evidence/quality/qr5b/local_ctest.log`, `fresh_ctest.log` |
| `render_golden_test.exe` | **23/23** | **23/23** | `spikes/evidence/quality/qr5b/local_goldens.log`, `fresh_goldens.log` |
| `scanner_equivalence_test.exe` | PASS (exit 0) | PASS (exit 0) | `spikes/evidence/quality/qr5b/local_scanner.log`, `fresh_scanner.log` |
| Light / Dark dialog screenshots (`QA-08`) | Captured | — | `spikes/evidence/quality/qr5b/qa_preset_light.png`, `qa_preset_dark.png` |
| Golden manifest SHA-256 | Unchanged | Unchanged | `spikes/evidence/quality/qr5b/local_golden_sha256.log`, `fresh_golden_sha256.log` |

## 3. Owner Acceptance Readiness

- Selecting a built-in QA preset never triggers an automatic export and never overwrites an existing destination file.
- `QA-16` never pre-checks technical-ink folding acknowledgement.
- Companion checklist for owner-operated acceptance: `docs/quality/QR5_OWNER_ACCEPTANCE_CHECKLIST.md`.
- **Recommendation:** **GO** for QR-5 / QR-5A / QR-5B owner acceptance.
