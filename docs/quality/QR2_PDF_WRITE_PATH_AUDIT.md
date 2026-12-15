# QR-2 — PDF Write Path Audit

Date: 2026-12-15  
Branch: `quality/core-print-remediation`  
Starting HEAD: `0ff7918c9c34892cb990ba6c24285179b5821bba`

This document audits every production, preview, and test code path in LibreXpress capable of writing a PDF file.

## 1. Inventory and Classification

| Path / Function | File | Classification | Current Safety Status | QR-2 Action |
|---|---|---|---|---|
| `saveVerifiedReplacement` | `core/ColorReplace.cpp` | 1. User-facing persistent output | **Qualified (OE-3/OE-3A)** — uses `OutputTransaction`, `FileStat` source check, verification, `commit` | Preserve; extract/reuse shared publication helper if helpful |
| `outlineTextInFile` | `core/TextOutline.cpp` | 1. User-facing persistent output | **UNSAFE (H5)** — writes directly to `outPath`, exact-string `inPath == outPath` only, publishes even when `verifyFailures > 0` or `canVerify == false`, no `OutputTransaction`, no cancellation | Migrate to shared verified publication contract; gate publication on verification |
| `applyFixups` | `core/Fixups.cpp` | 1. User-facing persistent output (also used for 2. Live Preview) | **UNSAFE** — stages `output + ".pdffix-..."` outside `OwnedTempDir`, check-then-rename (`fs::exists` + `fs::rename`, overwrites on MSVC), `fs::copy_file` no-op bypass, `weakly_canonical` alias check, no source-changed-before-commit check, no cancellation | Migrate to shared verified publication contract |
| `applyBleed` | `core/Bleed.cpp` | 1. User-facing persistent output (also used for 2. Bleed Preview) | **UNSAFE** — stages `output + token + ".tmp"` outside `OwnedTempDir`, check-then-rename (`fs::exists` + `fs::rename`, overwrites on MSVC), `fs::copy_file` no-op bypass, `weakly_canonical` alias check, no source-changed-before-commit check, no cancellation | Migrate to shared verified publication contract |
| `writePageBoxes` | `core/PageBoxes.cpp` | 1. User-facing persistent output | **UNSAFE** — stages `output + ".pdffix-..." + ".tmp"` outside `OwnedTempDir`, check-then-rename (`fs::exists` + `fs::rename`, overwrites on MSVC), no `FileStat::sameFile` source check, no source-changed-before-commit check, no cancellation | Migrate to shared verified publication contract |
| `replaceColorsInFile` | `core/ColorReplace.cpp` | 2. Private temporary preview / internal staged writer | **Safe when caller-staged** — called by `saveVerifiedReplacement` into `tx->stage(...)` and by `MainWindow::startPreview` into `QTemporaryDir` | Preserve; ensure callers handle staging/cleanup |
| `makeBoxAdjustedPdf` | `core/export/ExportRasterizer.cpp` | 2. Private temporary staging output (TIFF export) | **Safe internal staging** — called by `TiffExportBackend` into `adjGuard.path` (unique temp path) | Preserve; out of persistent-publication scope |
| `core_test.cpp` / `fixup_probe.cpp` | `core/tests/` | 3. Development or test-only output | Test fixture creation / CLI probe | Keep test-only |

## 2. Detailed Path Analysis

### 2.1 `saveVerifiedReplacement` (`core/ColorReplace.cpp`)
- **Entry point & call chain:** `MainWindow::saveReplacedPdf` (`app/MainWindow.cpp:3580-3607`) -> `QtConcurrent::run` -> `pdffix::saveVerifiedReplacement`.
- **Source & destination handling:** UI uses `QFileDialog::getSaveFileName(..., DontConfirmOverwrite)` and rejects existing destination or `QFileInfo::absoluteFilePath()` match. Core checks `ops->stat(output)` (`kErrFileNotFound`), `replacementSourceMatches(*ops, input, expectedSource)` (volumeSerial + fileIndex + size + mtime), and `OutputTransaction::begin(..., {dest.parent_path(), input, "replacement"})` which enforces `FileStat::sameFile` against source.
- **Overwrite policy:** Never overwrites. `MoveFileExW(..., 0)` (no `MOVEFILE_REPLACE_EXISTING`).
- **Temporary-file handling:** Staged inside `OwnedTempDir` in destination folder with owner marker (`pid` + process start time).
- **Generation failure behavior:** `tx->abort()` cleans up registered staged file and `OwnedTempDir`; returns leftovers if cleanup fails.
- **Verification behavior:** `verifyReplacement` reopens staged PDF, checks page count, geometry, and content; failure aborts transaction without publishing.
- **Cancellation behavior:** Polled before begin, after generation, inside `verifyReplacement`, and inside `OutputTransaction::commit` before rename.
- **Publication method:** `tx->markWritten` -> `tx->commit(cancel)` (`MoveFileExW` no-replace).
- **Cleanup behavior:** `tx->abort()` on error; `OwnedTempDir::dispose()` on commit; leftovers reported in `error`.
- **Applicable regression tests:** `oe3_replacement_test`, `oe3a_restricted_test`, `oe3_replacement_ui_test`, `oe3a_restricted_ui_test`.

### 2.2 `outlineTextInFile` (`core/TextOutline.cpp`) — **H5**
- **Entry point & call chain:** `MainWindow::outlineText` (`app/MainWindow.cpp:3653-3675`) -> `QtConcurrent::run` -> `pdffix::outlineTextInFile` -> `runOutline`.
- **Source & destination handling:**
  - UI (`MainWindow.cpp:3653-3659`): Does NOT pass `QFileDialog::DontConfirmOverwrite`; only checks `QFileInfo(outPath).absoluteFilePath() == source.absoluteFilePath()` (case-sensitive string compare, misses Windows case-insensitivity, 8.3 short names, UNC/mapped drives, hard links, symlinks/junctions) and does NOT check `QFileInfo::exists(outPath)`.
  - Core (`TextOutline.cpp:310`): Only checks `inPath == outPath` (exact string compare). Allows overwriting source via any alias and allows overwriting any existing destination file.
- **Overwrite policy:** Direct overwrite via `pdf_save_document(ctx, doc, outPath, &wopts)`.
- **Temporary-file handling:** None. Writes directly to `outPath`.
- **Generation failure behavior:** Partial/corrupt file can be left at `outPath` (or source truncated/destroyed if aliased).
- **Verification behavior:** `canVerify` opens `inPath` and `outPath` *after* `outPath` is already written. Even when `options.verify` is true and `verifyFailures > 0` or `!canVerify` or a page fails rendering/comparison, `outlineTextInFile` still returns `true` and leaves `outPath` published.
- **Cancellation behavior:** None (`CancellationToken` not accepted).
- **Publication method:** Direct write; no transaction.
- **Cleanup behavior:** None.
- **Applicable regression tests:** None in `core_test` for H5 safety (to be added in QR-2).

### 2.3 `applyFixups` (`core/Fixups.cpp`)
- **Entry point & call chain:**
  1. Persistent Save: `MainWindow::saveDocumentFixups` (`app/MainWindow.cpp:3351-3362`) -> `pdffix::applyFixups` (on GUI thread).
  2. Live Preview: `MainWindow::startPreview` (`app/MainWindow.cpp:3972`) -> `QtConcurrent::run` -> `pdffix::applyFixups` into `QTemporaryDir`.
- **Source & destination handling:**
  - UI (`MainWindow.cpp:3351-3358`): Uses `DontConfirmOverwrite`, checks `QFileInfo::exists(output) || QFileInfo(output).absoluteFilePath() == input.absoluteFilePath()`.
  - Core (`Fixups.cpp:788-790`): Checks `fs::exists(output) || fs::weakly_canonical(input) == fs::weakly_canonical(output)`. Misses hard links and publication-time races.
- **Overwrite policy:** Check-then-rename (`fs::exists(output)` at line 1045 followed by `fs::rename` at line 1048). On MSVC/Windows, `std::filesystem::rename` replaces an existing destination if created between check and rename. When `temporaries.empty()`, calls `fs::copy_file(..., fs::copy_options::none)` directly to `output`.
- **Temporary-file handling:** Writes `output + ".pdffix-" + timestamp + "-" + index + ".tmp"` directly in destination folder without `OwnedTempDir` or owner marker.
- **Generation failure behavior:** Calls `cleanup()` + `RemoveTemporaryFiles` RAII.
- **Verification behavior:** Re-opens temporary PDFs, runs `verifyHairlines` / `comparePlates` / `overprintPlatesIntact` / `verifyBleedOutput`, and re-checks preflight counts. Failure aborts before `fs::rename`.
- **Cancellation behavior:** None (`CancellationToken` not accepted).
- **Publication method:** `fs::rename` or `fs::copy_file` (unsafe).
- **Cleanup behavior:** `fs::remove` in `cleanup()` and RAII destructor; cleanup failures silently ignored.
- **Applicable regression tests:** `core_test` (`testFixups`) — does not test publication-time collision, hard links, source mutation, or cancellation.

### 2.4 `applyBleed` (`core/Bleed.cpp`)
- **Entry point & call chain:**
  1. Via `applyFixups` (`Fixups.cpp:834`) when bleed is selected alongside other fixups (note: `applyFixups` calls `planBleed`/`writeBleed`/`verifyBleedOutput` directly).
  2. Bleed Preview: `MainWindow::previewBleedInViewer` (`app/MainWindow.cpp:3206`) -> `pdffix::applyBleed` into `QTemporaryDir`.
  3. Direct API: `pdffix::applyBleed` (`Bleed.h:46`).
- **Source & destination handling:** Checks `fs::exists(output) || fs::weakly_canonical(input) == fs::weakly_canonical(output)`. Misses hard links and publication-time races.
- **Overwrite policy:** Check-then-rename (`fs::exists(output)` at line 1023 followed by `fs::rename` at line 1027 — overwrites on MSVC!). When `plan.fixCount() == 0`, calls `fs::copy_file` directly to `output` and `fs::remove(output)` if reopen fails.
- **Temporary-file handling:** Writes `output + ".pdffix-bleed-" + timestamp + ".tmp"` directly in destination folder without `OwnedTempDir`.
- **Generation failure behavior:** `fs::remove(temporary, ec)` and returns false.
- **Verification behavior:** `verifyBleedOutput` reopens temporary PDF and verifies boxes, spots, preflight, and mode-specific plate checks.
- **Cancellation behavior:** None.
- **Publication method:** `fs::rename` or `fs::copy_file` (unsafe).
- **Cleanup behavior:** `fs::remove(temporary, ec)`; failures silently ignored.
- **Applicable regression tests:** `core_test` (`testBleed`) — does not test publication-time collision, hard links, source mutation, or cancellation.

### 2.5 `writePageBoxes` (`core/PageBoxes.cpp`)
- **Entry point & call chain:** `MainWindow::editPageBoxes` (`app/MainWindow.cpp:2490-2501`) -> `pdffix::writePageBoxes`.
- **Source & destination handling:**
  - UI (`MainWindow.cpp:2490-2499`): Does NOT pass `QFileDialog::DontConfirmOverwrite`; checks `QFileInfo::exists(output)` only (no source alias check).
  - Core (`PageBoxes.cpp:130-131`): Checks `fs::exists(input)` and `fs::exists(output)`. No `FileStat::sameFile` source check; no source-changed-before-commit check.
- **Overwrite policy:** Check-then-rename (`fs::exists(output)` at line 167 followed by `fs::rename` at line 171 — overwrites on MSVC!).
- **Temporary-file handling:** Writes `output + ".pdffix-" + timestamp + ".tmp"` directly in destination folder without `OwnedTempDir`.
- **Generation failure behavior:** `fs::remove(temp, ec)`.
- **Verification behavior:** Reopens `temp` via `PdfSeparationEngine`, verifies `pageGeometry` matches requested `BoxChange` within `0.025f` pt.
- **Cancellation behavior:** None.
- **Publication method:** `fs::rename` (unsafe).
- **Cleanup behavior:** `fs::remove(temp, ec)`; failures silently ignored.
- **Applicable regression tests:** `core_test` (`testPageBoxes`) — does not test publication-time collision, hard links, source mutation, or cancellation.

### 2.6 `makeBoxAdjustedPdf` (`core/export/ExportRasterizer.cpp`)
- **Entry point & call chain:** `TiffExportBackend` (`TiffExportBackend.cpp:134, 403`) -> `makeBoxAdjustedPdf`.
- **Classification:** Private temporary staging output inside `ExportOutputTransaction` / `adjGuard.path` (not a user-selected persistent PDF).
- **Status:** Uses `pathExists(dstPath)` and `CancellationToken`; out of persistent PDF publication scope for QR-2.
