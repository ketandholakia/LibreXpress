# Phase 8 export architecture (Phases 8.1–8.4 TIFF track)

Core code: `core/export/` (namespace `pdffix::pexport`, part of the static library `pdffix_core`,
**Qt-free**). The native Phase 8.4 UI/controller is in `app/ExportController.*` and
`app/ui/dialogs/ExportForPrintDialog.*`; it delegates to the existing planner, immutable snapshots,
`ExportJob`, and TIFF backend rather than introducing another renderer. The implemented UI is
TIFF-only. EPS/PostScript remain deferred. Tests include the export geometry/planner/job and TIFF
backend suites plus the Qt `export_dialog_test`; 8.4A qualification gaps are tracked in
`PHASE8_4_NOTES.md` and `PHASE8_EXPORT_UI_SPEC.md`.

## 1. Layers and ownership

```
ExportSettings (value type, what the user asked for)
   │ validateSettings            ExportValidation   – pure, no I/O
   ▼
SourceSnapshot                   ExportSource       – private, hashed copy of the PDF the job exports
   │ IExportBackend::inspect     → DocumentFacts (page boxes, rotation, UserUnit, per-page ink reports)
   ▼
ExportPlan                       ExportPlanner      – pure function of (settings, facts, snapshot identity)
   │ files → planes → pages, sizes, limits, naming, warnings/errors
   ▼
OutputTransaction                ExportOutputTransaction – staging dir inside the destination, publish, rollback
   │ IExportBackend::exportFile / verifyFile (one staged file at a time)
   ▼
ExportJob                        ExportJob          – state machine, cancellation, progress, cleanup
```

Ownership rules:

* `ExportJob` owns its `SourceSnapshot` and its `OutputTransaction`; both are destroyed (and their directories removed) **before** the terminal state is published.
* `SourceSnapshot` owns its private directory inside `tempRoot`. `OutputTransaction` owns an `OwnedTempDir` inside the destination folder.
* The backend, `IFileOps` and `GenerationCounter` are shared/borrowed through `ExportJobConfig`; the job never deletes them.
* `ExportSettings`, `ExportPlan`, `ExportResult` are plain values; nothing in them points into viewer state.

## 2. Settings model (`ExportTypes.h`)

Coverage (what ink amount a pixel holds), TIFF photometric (`MinIsBlack`/`MinIsWhite`), polarity (`Positive` = ink is dark / `Negative`), mirror, and the production colour policies are **independent fields**. `storedSampleForCoverage(coverage, photometric, polarity)` is the only place that combines them:

| Polarity | Photometric | stored sample |
|---|---|---|
| Positive | MinIsBlack | `255 - cov` |
| Positive | MinIsWhite | `cov` |
| Negative | (either) | inverse of the positive result |

`thresholdIsInk(cov, pct)` uses integer arithmetic (`cov*100 >= pct*255`). There is **no overwrite option anywhere** (owner decision D4). Defaults: MinIsBlack, Positive, LZW, container Auto, AA on for composites and separations, missing-ink policy `WriteBlankPlates`, ICC embedding off, 300 dpi.

Limits (`ExportLimits`): dpi 36–9600, 400,000 px per side, 2e10 px per page, 64 MiB band, 200 GiB temp disk, 4 GiB memory, 3.5 GiB classic-TIFF limit, 100,000 pages, 4096 output files, 16-row overlap margin, band peak factor 4.0.

Format gate: `VectorEps`/`VectorPs` → error `format.on_hold`; `RasterEps`/`RasterPs` → `format.unavailable`. Only TIFF can pass validation.

## 3. Geometry (`ExportGeometry.h`)

* Boxes are normalised, rotation (multiple of 90°, normalised to 0–359) and UserUnit are applied **once**, in `selectPageBox`.
* Missing Trim/Bleed/Art fall back to CropBox with a warning; a missing CropBox falls back to MediaBox (`geometry.crop_absent`); a box is clipped to the media box only for CropBox; a box **outside** MediaBox is an error; a box beyond the CropBox but inside the media box sets `requiresAdjustedCropBox` (the later rasteriser exports it through a temporary copy whose `/CropBox` is the selected box; the snapshot itself is never modified).
* Pixel size: `ceil(pt * dpi / 72 − 1e-6)`, i.e. **outward** rounding (A4 595.276 pt at 300 dpi → 2481 × 3508). The rasteriser must call `computeRasterSize`, not reimplement it. All arithmetic is checked 64-bit (`checkedAdd/Mul`); overflow is an error and nothing is allocated.
* Page ranges: `N`, `N-M`, `N-` (open end), comma separated, ≤ 9 digits; `-M` is invalid. Result is ascending without duplicates (`scope.range_normalized` warning when the input was not already so). A page outside the document is an error, never clamped (only the open end of `N-` is bounded by the page count).

## 4. Planner (`ExportPlanner.h`)

`planExport` produces `ExportPlan { files[] → planes[] → pages[] }` plus issues. It is deterministic and does no I/O.

* **Layouts.** Single multi-page file, file per page, file per ink, and combinations; the single file / per page / per ink naming uses `sanitizeFileComponent`, a page-number width of `max(3, digits(pageCount))`, and case-insensitive uniqueness (`-2`, `-3`).
* **Sizes.** `uncompressedPayloadBytes` is exact. `SizeBound{bytes, proven}`: None is exact; PackBits, Deflate and LZW get format-derived **proven** worst-case bounds; CCITT G4 is **unproven** (heuristic = payload). Constants: strip target 256 KiB, IFD allowance 4096, headers 8/16 bytes.
* **BigTIFF.** `Auto` selects BigTIFF when the proven bound exceeds the 3.5 GiB classic limit; for unproven bounds when payload > limit/6. Forcing classic TIFF when the **proven** bound exceeds the limit is an error (`tiff.classic_too_large`); with an unproven bound (G4) it is a warning (`tiff.classic_unbounded`).
* **Banding.** `bandRows = maxBandBytes / (maxWidth * components)` (≥ 1), overlap margin 16 rows, peak estimate = `bandBytes * bandPeakFactor`. Plans exceeding memory/temp-disk/page/file-count limits are errors.
* **Gates.** Output may not equal the snapshot or the original PDF (`dest.overwrites_source`, compared with `samePathCaseInsensitive` against both); path length > 259 UTF-16 units is a warning, > 32000 an error (Win32 file operations use the `\\?\` prefix).
* Plates without any `pageInks` report → error `ink.inventory_unavailable`.

## 5. Ink inventory and naming (`ExportInk.h`)

* Discovery is **document-wide** (all page reports); presence is computed over the **exported** pages. States: `Present`, `PresentZeroCoverage`, `Absent`, `Unavailable`. Ink identity is *(process channel, exact name)*; classification (process / spot / technical, `classifyInk`) is advisory and never changes identity.
* Zero coverage counts as present (a blank plate is real information). `Unavailable` is **never** skipped silently.
* `FilePerInk`: page correspondence is preserved with blank planes; under `SkipAbsent` a file is skipped only if the ink is absent on **all** selected pages. Explicit inks missing from the document are treated as absent with a warning.
* Name sanitiser: invalid characters → `_`; trailing dots/spaces stripped; reserved device names (CON, PRN, AUX, NUL, COM0–9, LPT0–9, CONIN$, CONOUT$, CLOCK$) get a `_` prefix (conservatively, including `COM0`); invalid UTF-8 → `_`; > 80 bytes truncated with an FNV hash suffix; case folding via `LCMapStringEx`.

## 6. Source snapshot (`ExportSource.h`)

`acquireSnapshot(ops, ref, tempRoot, generations, token, &out, &error)` copies the source into a private directory while hashing it (SHA-256, own implementation in `Sha256.h`, checked against the standard vectors including 1,000,000 × `a`), and returns one of `Ok / SourceMissing / Stale / ChecksumMismatch / SourceChanged / Cancelled / IoError`.

* Source change during the copy is detected by size + modification time before/after, an optional caller-supplied expected hash, and the document-generation counter checked before and after (cancellation too).
* `SourceIdentity` records kind (`OriginalPdf` or `AcceptedAfterPreview` with its preview revision), generation, size, SHA-256 and the **snapshot** path (never the original).
* After acquisition the job is independent of the viewer: the original may be deleted, replaced or re-edited and the generation may advance; staleness is checked **only at acquisition**. `verify()` re-hashes the snapshot before publishing, so tampering with the private copy is caught (`verify.source_changed`).

## 7. Output transaction (`ExportOutputTransaction.h`)

1. `begin` creates an owned temp directory **inside the destination folder** (same volume, so renames are cheap and cannot cross volumes): `.librexpress-export-<pid>-<tick>-<n>`, with an `owner.txt` marker (pid, process start time, purpose).
2. `stage(name)` returns a temp path for a validated final name (`isSafeFinalName`: no separators, no `..`, no reserved device names, no trailing dot/space, not the source file, case-insensitive duplicates refused). The writer fills it; `markWritten(name, size)` checks it exists, is non-empty and has the expected size.
3. `checkFreeSpace(bytes)` queries the destination volume (plus a 16 MiB reserve).
4. `commit(token)`: refuses unverified items; refuses if any final name already exists; then publishes **one file at a time with `MoveFileEx` without replace**. If the OS reports the target now exists, publication stops and everything is rolled back.

**Commit point and atomicity.** Publishing several files is **not atomic**. The commit point is the success of the **last** rename. Before it, any failure or cancellation rolls back; after it nothing published is ever deleted and a cancel gives `Completed` with `cancelTooLate`.

**Rollback** moves a published file back to the temp directory only if its size, volume serial and file index still match what we published (identity check). A file someone else replaced meanwhile is not ours: it is left alone and listed in `PublishOutcome::leftovers` (`RollbackIncomplete`). Files are **never deleted** from the destination. The temp directory only ever holds our own unpublished staged files and is removed in every state.

**Stale sweep.** `sweepStaleTempDirs` removes a leftover `.librexpress-export-*` directory only when (a) its `owner.txt` parses, (b) the recorded process is gone — liveness is pid **and** process start time, so a reused pid does not keep it alive — and (c) it contains only recognised files (`owner.txt`, `*.part`, `source.pdf`). Anything else (no marker, garbage marker, foreign content) is kept.

**Failure injection.** All file-system access goes through `IFileOps` (real implementation `makeWinFileOps()`); the tests wrap it to inject rename errors, access-denied, "disk full", foreign files appearing mid-publish and source changes mid-copy. These are **simulations**. A genuine full-volume test has not been run.

## 8. Job state machine (`ExportJob.h`)

```
Pending → Validating → PreparingSource → Planning → Exporting → Verifying → Publishing → Completed
              │              │              │           │           │            │
              └──────────────┴──────────────┴───────────┴───────────┴────────────┴──→ Cancelled | Failed
```

* Exactly **one** terminal state (`Completed`, `Cancelled`, `Failed`); it is published only after cleanup finished, so the observer never sees "done" while temp files are still being removed. `ExportResult::cleanupComplete` and `leftovers` say whether cleanup was complete (false when published files could not be rolled back or a temp file could not be deleted).
* `run()` executes synchronously on the caller's thread; `start()`/`wait()` run it on a worker thread. A job object runs once (`internal.reuse` on a second run). The destructor cancels and joins.
* Progress/state callbacks are serialised by a recursive mutex and exceptions thrown by an observer are swallowed. `detachCallbacks()` guarantees that no callback is invoked afterwards (a UI object that is going away calls it first).
* An exception from the backend becomes `Failed` with code `internal.exception`.
* Messages are structured (`ExportError{code, message, win32}`, `ExportIssue`); user-visible strings are produced by a later UI layer.

### Cancellation semantics

* Token-based only (`CancellationSource`/`CancellationToken` from `core/Cancellation.h`). **No `fz_cookie` is written from another thread** (a formal data race in MuPDF's API); the later rasteriser must poll the token at band boundaries (≈0.3–0.4 s latency at 64 MiB bands in the 8.0 measurement).
* The job checks the token on entry to every state; the backend receives it for in-state cancellation; the transaction checks it before and between renames.
* Cancelled before the commit point ⇒ `Cancelled`, destination and temp root clean. Cancelled after the last rename ⇒ `Completed` + `cancelTooLate = true`.

## 9. Dependency boundary (`ExportInterfaces.h`)

| Interface | Status | Implementation |
|---|---|---|
| `IExportBackend` (`inspect`, `exportFile`, `verifyFile`, `takeWarnings`) | used by `ExportJob` | `TiffExportBackend` (production, 8.2); test `FakeBackend` / `DamagingBackend` |
| `IExportRasterizer` (`open`, `facts`, `renderBand` into a `BandSink`, `close`) | **implemented (8.2)** | `MupdfRasterizer` (`ExportRasterizer.cpp`): owns its `fz_context` (`newMupdfContext`), never touches the viewer's context, cache or zoom |
| `ITiffWriter` (`TiffFileSpec`/`TiffPageSpec`, `writeRows`, `finish`, `pageSampleHashes`) | **implemented (8.2)** | `TiffWriter.cpp` over libtiff 4.7.2; libtiff headers never leak out of that file |
| `IGhostscriptRunner` (`ProcessResult`) | **declared only; track ON HOLD** | not implemented, not linked, not bundled |

New 8.2 units: `IccProfile` (pure C++ ICC validation, no CMM), `ExportRasterizer`, `TiffWriter`, `TiffExportBackend`; `ExportFileOps` gained the public
long-path/UTF-8 helpers. The core stays Qt-free; no Qt code was touched.

## 10. Composite TIFF backend (Phase 8.2)

```
ExportJob ─ inspect ─► TiffExportBackend::inspect  (capabilities gate → rasterizer.open → facts: boxes, rotation, UserUnit, inks)
          ─ plan   ─► ExportPlanner  (raster size, container, bands, memory/disk bounds)
          ─ exportFile ► [box-adjusted PDF copy] → MupdfRasterizer (own fz_context) → bands → mirror/invert → TiffWriter → finish()
          ─ verify ─► readTiffBack (re-decode every strip) → tags, geometry, ICC identity, SHA-256 of decoded samples == SHA-256 of written rows
          ─ publish ► OutputTransaction (CREATE_NEW, no overwrite, rollback)
```

* **Pixel formats.** Composite CMYK: 4×8-bit, `PHOTOMETRIC_SEPARATED`, `InkSet=1`, no alpha, paper = no ink. RGB: 3×8, white background. Gray: 1×8,
  explicit `MinIsBlack` (or `MinIsWhite` by inversion). Planar config always contiguous; `Orientation=1`.
* **Page geometry.** The selected box becomes the raster extent. MuPDF only renders against the page's CropBox, so when the chosen box is not the
  CropBox the backend writes a temporary copy of the PDF with `/CropBox := box` (reopened and size-verified; the snapshot/original is never modified)
  and renders that. Rotation and UserUnit are applied once, by MuPDF; the planner's raster size is cross-checked against MuPDF's box
  (`render.box_mismatch`). Missing boxes fall back with a reported warning (`geometry.*_absent`).
* **Adaptive rasterization & safe envelope (Phase 8.2A).** `RenderStrategy` provides `Automatic` (default), `FullPage`, and `VerifiedBanded`. `Automatic` selects `FullPage` (single-band render encoded through 256 KiB TIFF strips, 0/255 banding error) whenever `fullPageMemory.totalWorkingSetBytes <= maxMemoryBytes`. When `FullPage` exceeds the memory budget, `Automatic` falls back to `VerifiedBanded` (`overlapRows >= 16`) only if every page is within the demonstrated safe operating envelope (no stroked paths/text and no raster images, enforced by `ClassifyDevice` in `ExportRasterizer.cpp`); otherwise it refuses pre-publication with `render.banding_unsupported_content` or `plan.memory`. Unrestricted diagnostic banding (`allowDiagnosticBanding`) is development-only. See `PHASE8_2A_RENDERING_FIDELITY_REPORT.md`.
* **Colour.** Never silently substituted. DeviceCMYK is preserved unless `UseOutputIntentOrDefault` and the document has a *valid* CMYK OutputIntent
  profile; RGB/Gray use the device space or an explicitly supplied validated profile. Spots are folded (MuPDF overprint/spot separations) or
  omitted per `CompositeInkPolicy`; technical inks are omitted by default. Options that cannot be done correctly are refused with
  `unsupported.*` (explicit CMYK output profile, RGB proof from CMYK, rendering-intent override, plates, 1-bit, CCITT, negative composite).
* **ICC embedding.** Only a profile that describes the pixels actually written (document OutputIntent for CMYK; explicit validated RGB/Gray profile
  that MuPDF used for conversion). Otherwise the TIFF is untagged and `icc.embed_skipped_untagged` is raised. No Artifex/MuPDF built-in profile is
  bundled or embedded.
* **Verification.** Independent of the writer's own state: the staged file is reopened, every strip decoded, and a SHA-256 of the decoded samples
  must equal the SHA-256 of the rows that were handed to the writer. Corruption of sample data, tags or size fails the job with `verify.failed`
  before anything is published.
* **Test seams.** `TiffExportBackend::Options` (SIMULATED write/flush failures, band/overlap overrides, `afterBand` hook) are test-only and never
  set by production code.

