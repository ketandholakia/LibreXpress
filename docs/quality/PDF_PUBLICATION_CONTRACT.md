# PDF Publication Contract

Date: 2026-12-15  
Branch: `quality/core-print-remediation`

## 1. Scope
All persistent user-facing PDF-writing operations in LibreXpress (`saveVerifiedReplacement`, `outlineTextInFile`, `applyFixups`, `applyBleed`, `writePageBoxes`) must publish through the shared verified-publication lifecycle in `core/PdfPublication.h` (`publishVerifiedPdf`) backed by `pexport::OutputTransaction` and `pexport::IFileOps`.

## 2. Mandatory Lifecycle
Every persistent PDF publication executes the following sequence:

1. **Validate inputs and cancellation**: Reject empty source/destination paths, unsafe file names (`isSafeFinalName`), or pre-cancelled tokens.
2. **Capture source identity**: `ops->stat(input)` captures `volumeSerial`, `fileIndex`, `size`, `mtime100ns` and verifies `!isDirectory`. If the caller provided an expected `FileStat`, mismatch fails with `PdfPublishStatus::SourceChanged`.
3. **Refuse unsafe destination collisions**:
   - Reject case-insensitive textual path match (`samePathCaseInsensitive(input, output)`).
   - `ops->stat(output)` must fail with `kErrFileNotFound`. Any existing file, directory, hard link, symlink/junction, 8.3 short name, or UNC alias to an existing file (including the source) is rejected with `PdfPublishStatus::DestinationCollision`.
4. **Create private staging location**: `OutputTransaction::begin(ops, {destParent, input, purpose})` creates an exclusive `OwnedTempDir` inside the destination folder with an owner marker (`pid` + process start time).
5. **Generate PDF into staging**: The writer produces the candidate PDF at `stagedPath` inside `OwnedTempDir` and closes all writer handles before returning.
6. **Verify staged PDF**: The verifier reopens `stagedPath` and checks operation-specific invariants (page count, geometry, transformed content/plates, unaffected pages). Failed, incomplete, or cancelled verification aborts the transaction without publishing.
7. **Recheck source identity and cancellation**: `sourceIdentityMatches(*ops, input, sourceIdentity)` and `cancel.isCancellationRequested()` are rechecked immediately before commit.
8. **Mark written and commit without replacing**: `tx->markWritten(finalName, 0)` verifies the staged file exists and is non-empty, then `tx->commit(cancel)` polls cancellation and moves `stagedPath -> output` via `IFileOps::moveNoReplace` (`MoveFileExW(..., 0)` without `MOVEFILE_REPLACE_EXISTING`).
9. **Clean up and report**:
   - On any pre-commit failure or cancellation: `tx->abort()` removes registered staged files and `OwnedTempDir`; any leftovers are reported in `PdfPublishResult::leftovers` and `error`.
   - On commit: `OwnedTempDir::dispose()` removes the marker and empty staging directory. If cleanup fails, `committed` remains `true` and `status` is `PdfPublishStatus::CleanupIncomplete` with `leftovers` populated.

## 3. Commit Point and Filesystem Guarantees
- **Commit point**: Successful completion of `IFileOps::moveNoReplace(stagedPath, finalPath)` in `OutputTransaction::commit`.
- **Pre-commit**: Destination is untouched; any failure or cancellation leaves pre-existing files and the source PDF byte-for-byte unchanged.
- **Post-commit**: Published output is never deleted, even if a late cancellation arrives after the commit point.
- **Collision safety**: `MoveFileExW(..., 0)` is enforced by the OS kernel at rename time, preventing TOCTOU overwrite races if a competing file appears between initial validation and commit.
- **Filesystem limits**: Same-volume atomic rename requires staging inside `destParent`; cross-volume or network filesystems without atomic `MoveFileExW` no-replace semantics are subject to underlying OS/filesystem guarantees.
