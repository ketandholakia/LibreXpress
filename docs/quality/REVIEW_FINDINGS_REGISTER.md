# QR-0 — Review findings register

**Current QR-1 additions:** see `QR1_REPRODUCTION_NOTES.md`,
`QUALITY_REGRESSION_MATRIX.md` and `QUALITY_RISK_REGISTER.md`.
`QR0_ERRATA.md` supersedes conflicting historical assessments below.

## QR-1 implementation ledger (fixed and verified)

Status for all seven QR-1 entries below: **Confirmed → fixed and verified**
at `f37f6fb` (local and clean fresh Release, 46/46 serial CTest each,
23/23 goldens each, repeated lifecycle/cache and isolated JPX gates).
See `QR1_COMPLETION_REPORT.md` for exact counts, hashes and remaining risks.

| Original ID / priority | Current file/function | Confirmation | Correction / dependencies | Regression / acceptance | Implementing commit | Remaining risk |
|---|---|---|---|---|---|---|
| C1 / Critical | `PageGeometry.cpp::nonNormalBlend`, `scanTransparency` | Baseline self-cycle stack overflow, `qr0/c1_reproduction.log`; fixture limits in errata | Bounded flat type validation; explicit incomplete metadata flag; no recursion | `quality_c1_blend_test`: all 12 timed children pass and incomplete state is asserted | `e75093d`, `dd94141`; preflight message in `b04f612` | General resource traversal budgets remain H7 |
| H8 / High | `MainWindow::~MainWindow`, `startDocumentCheck` | Ownership audit: unjoined future borrowing member pointers; unsafe worker QPointer read | Cancel then join before dependent destruction; shared atomic progress and GUI-owned timer | `quality_qr1_ui_test`: held-worker lifetime + real close/cancel/restart/widget-destruction cycles; no GUI callback needed for join | `b04f612` | Waits for current page; no bounded cancellation latency claim |
| H9 / High | `Preflight.cpp::preflightDocument`, `PdfSeparationEngine::{extractPage,sampleInk}`, `MainWindow::onHoverPoint` | `qr1/h9_baseline_reproduction.log`: C100/K0→C0/K100 at same display pixel | Noncaching background extraction preserves both caches; exact render/engine/document/region identity + dimensions/channels required; visible unavailable on mismatch | `quality_qr1_core_test`: actual preflight and stale/mismatched contexts; UI actual ink readout before/after preflight and Before/After transitions | `b04f612` | Superseded cache returns unavailable; mutex responsiveness remains H10 |
| Low region/numeric conversion / QR-1D | `PdfSeparationEngine::{extractPage,extractRegion}`, `Preflight::isDarkBackground`, `MainWindow::onHoverPoint` | Invalid old clamp interval at right/bottom edge; round/cast before clamping; epsilon does not advance very large float coordinates | Validate finite/order/dimensions and clamp before casts; reject clamped zero-area regions | `quality_qr1_core_test`: edge/reversed/NaN/Inf/huge scale/tall/wide PDFs; UI invalid hover | `b04f612`, `82f0ce2` | Memory/complexity policy remains QR-6 |
| Low bleed plan / QR-1D | `Bleed.cpp::writeBleedInternal` | Reopened count indexed unchecked caller vector | Validate exact count and indexed page identity before accessing; overwrite stale errors with current rejection | Empty/oversized/wrong-index real-PDF plans fail before output; error assertions retained | `4a55303`, `81f86e9`; regression in `b04f612` | All older-write-path publication findings still open |
| Low double start / QR-1D | `export/ExportJob::{start,run,wait}` | One-shot flag claimed inside spawned worker left joinable-overwrite window | Claim before launch; serialize creation/join; restore claim if launch throws | `export_job_test`: 20×8 simultaneous starts; one terminal/publication; post-completion reuse no-op | `4a55303` | Owner lifetime and no self-join contract unchanged |
| Low thread-construction failure / QR-1D | `PlateCompositor::compositeRgba`, internal `detail::runRowWorkers` | Joinable-thread destruction during constructor-failure unwind terminates | Catch launch failure, join already-started workers, return false | `quality_qr1_core_test`: injection at launch 0/1/3; all prior workers finish before return | `4a55303`; regression in `b04f612` | Injected failure, not OS resource exhaustion |

The original C/H/M assessments below remain historical baseline entries,
not claims that later milestones have been implemented. All QR-2+ work
still requires separate owner authorization.

Authoritative index: `docs/quality/review.md` (IDs and priorities below are
its own). Status vocabulary per the remediation program: Confirmed /
Already fixed / Partially fixed / Not reproduced / Incorrect-or-obsolete /
Requires investigation / Deferred. "Line" values are the review's
approximate locations on its ZIP snapshot; "Now" is the verified location at
`b2bb143`.

## Critical

| ID | Priority | Where (review → now) | Status | Evidence / analysis | Smallest safe correction | Acceptance criteria |
| --- | --- | --- | --- | --- | --- | --- |
| C1 | Critical | `PageGeometry.cpp:167` `nonNormalBlend` → same function at `b2bb143:167-177` | **Confirmed, reproduced** | Reproduced in a child process: `5 0 obj [5 0 R]` as `/BM` stack-overflows (0xC00000FD); `pdf_is_array` resolves indirect refs, recursion has no cycle guard or depth/size bound. Reached from page render, preflight, hover. `nonNormalBlend` runs inside `fz_try`, which cannot catch stack overflow. | Single-pass flat iteration: `/BM` is a name or flat array of names (ISO 32000-1 §8.4.5). Check each element with `pdf_is_name`; cap array length; non-name element ⇒ report non-Normal (fail closed) rather than silently Normal. Bounded, no recursion. | Child-process fixtures: self-ref, mutual pair, nested malformed, large flat arrays, missing/invalid types — no crash/hang; Normal and valid non-Normal names still classified correctly; existing transparency tests unchanged. |

## High

| ID | Priority | Where (review → now) | Status | Analysis | Phase |
| --- | --- | --- | --- | --- | --- |
| H1 | High | `Fixups.cpp`, `Preflight.cpp`, `PdfSeparationEngine.cpp`, `ExportRasterizer.cpp` | **Fixed and verified (QR-3 / QR-3A)** | `gsFillOn` sets `/op true /OPM 1` without `/OP`; `op_gs_OPM` + `gsRestore[8]` restore exact state; Preflight & preview require `opm==1`; `PdfSeparationEngine` and `ExportRasterizer` (CMYK/Plates) enable separation overprint simulation for `/op`-only pages. | QR-3 (`b4a682b`, `9ee188b`), QR-3A (`545afd8`) |
| H2 | High | `Fixups.cpp::paint` | **Fixed and verified (QR-3 / QR-3A)** | Path ops & `W`/`W*` buffered; non-clip paths wrapped in `q..Q`; clipping paths emit `w`/`gs` before path and restore after paint without `q/Q`; mid-path `cm` sets `pathDirty` so dirty paths are skipped rather than reordered. | QR-3 (`b4a682b`, `9ee188b`), QR-3A (`545afd8`) |
| H3 | High | `Fixups.cpp` Form handling | **Fixed and verified (QR-3 / QR-3A)** | `options.recurse=0` + document-wide bounded Form pre-pass (`scanPageForms`); uniform-state Forms filtered with exact inherited state; conflicting shared Forms, `/Annots /AP`, `/ExtGState /SMask`, `/Pattern` Forms, and incomplete scans skipped safely and surfaced in Preview/Apply. | QR-3 (`b4a682b`, `9ee188b`), QR-3A (`545afd8`) |
| H4 | High | `Bleed.cpp:408-424` `allContents` → now `Bleed.cpp:408-421` | **Confirmed** | `fz_append_buffer` concatenation with no separator; `Q`+`q` ⇒ `Qq`, `ET`+`BT` ⇒ `ETBT`. One-line fix, but lives on the unsafe write path ⇒ bundle with publication migration. | QR-2 |
| H5 | High | `TextOutline.cpp:276-313`, `MainWindow.cpp:3635-3646` → migrated to `PdfPublication` | **Fixed and verified (QR-2)** | Staged via `OutputTransaction`, `FileStat` alias/mutation checks, verification-gated publication, `DontConfirmOverwrite` UI guard, `quality_qr2_core_test`. | QR-2 (`0767363`, `a0c0bea`) |
| H6 | High | `PdfSeparationEngine.cpp`, `ObjectScanner.cpp`, `ImageIdentityAdapter.cpp`, `Preflight.cpp`, `ExportRasterizer.cpp`, `MainWindow.cpp` | **Fixed and verified (QR-4 / QR-4A)** | Added explicit `RenderUsage::View` / `RenderUsage::Print`; Print TIFF export & Print preflight default to `Print` and fail closed (`render.unsupported_visibility` / `unsupported-print-visibility` Error) on MuPDF 1.28.7 `/D /OFF + /PrintState /ON`, `/D /AS /Event /Print`, and `/OCMD /VE` constructs across pages, nested Forms, Images, and `/Annots`; viewer provides `View \| Print` control with usage-keyed caches. | QR-4 (`5214e5a`), QR-4A (`8f8c42f`) |
| H7 | High | `PageGeometry.cpp`, `PdfSeparationEngine.cpp`, `Preflight.cpp` | **Fixed and verified (QR-6)** | Bounded `TraversalGuard` (`depth<=16`, `visited<=2048`, `fonts<=256`, `spots<=256`) separating active cycles from shared DAG resources; `PdfSeparationEngine` `64M` px / `256 MiB` raster budgets; O(n) `std::unordered_set<int>` preflight rules; `incomplete-scan` propagation. | QR-6 (`118dfb9`) |
| H8 | High | `MainWindow.cpp:195-213` dtor, `2700-2737` worker → now dtor `195-230`, worker `2700-2737` | **Confirmed** | Destructor joins 5 watchers but not `docWatcher_`; never sets `docCancel_`. Worker captures raw `engine_`, raw `docCancel_`, and reads `guard` (QProgressDialog QPointer) from the worker thread — the QPointer read itself is also a latent cross-thread hazard the proposed patch keeps. | QR-1 |
| H9 | High | `Preflight.cpp:856` `extractPage(600)` → now `Preflight.cpp:856` (unchanged); cache replace at `PdfSeparationEngine.cpp:552-568`; `sampleInk:804` matches page index only | **Confirmed** | All-pages preflight replaces `baseRaster_`; hover then samples a 600 px raster with display-resolution coordinates. `sampleInk` also has no width/dimension check, so it silently returns wrong values instead of unavailable. | QR-1 |
| H10 | High | engine mutex on GUI thread | **Confirmed (design-level)** | Multiple GUI-thread calls block behind the engine mutex. Not a crash; architectural. | QR-7/QR-8 |
| H11 | High | `PageGeometry.h`, `PageGeometry.cpp` | **Fixed and verified (QR-6)** | Complete bounded font traversal across Page/inherited/Form/Pattern/Type3/Annot `/AP` resources, `pdf_is_stream` before `pdf_resolve_indirect` validation, and `FontStatus` classification (`Embedded`, `NotEmbedded`, `NotApplicable`, `Unknown`, `Malformed`, `InspectionIncomplete`). | QR-6 (`118dfb9`) |
| H12 | High | `TiffExportBackend.cpp:529-545` (`writeBlankPage`) | **Fixed and verified (QR-5)** | 1-bit blank path now applies `outputCoverageIsInk(outputCoverageFor(0, polarity), threshold)` and masks unused trailing padding bits on odd-width rows. | QR-5 (`e6adf28`) |

## Medium — reconciliation status

| ID | Status at `b2bb143` | Phase |
| --- | --- | --- |
| M1 (Gray+1-bit accepted, backend writes 8-bit) | **Fixed and verified (QR-5)** (`exportComposite` implements 1-bit threshold+pack for Gray; UI exposes depth/G4 for Gray and resets Bits1 for RGB/CMYK). | QR-5 (`e6adf28`) |
| M2 (G4 FillOrder) | **Fixed and verified (QR-5)** (`libtiff 4.7.2` `_PutBits` emits MSB-first natively; `TiffWriter` & `verifyFile` use `FILLORDER_MSB2LSB` (1), verified with libtiff, MuPDF `fz_open_faxd`, and Pillow 13.0.0). | QR-5 (`e6adf28`) |
| M3 (cancel latency, single-band FullPage) | **Fixed and verified (QR-5 / QR-5A)** (`CancelCheckDevice` sets `fz_cookie::abort = 1` on worker thread during `h_loadPage` & `h_renderBand`; deterministic mid-draw sync & mutation verified). | QR-5 (`e6adf28`), QR-5A (`e7c2059`) |
| M4 (technical-ink folding scan only for Plates) | **Fixed and verified (QR-5 / QR-5A)** (composite `inspectDocument` runs `h_scanPageInks` + `h_measurePage`; plan-bound `acknowledgedTechnicalFoldKey` enforced in planner, backend & UI). | QR-5 (`e6adf28`), QR-5A (`e7c2059`) |
| M5, M6, M8 | **Fixed and verified (QR-3 / QR-3A)** (`op_G`/`op_RG`/pattern/shade transitions, `/DeviceCMYK cs sc` & `/op`-only `gsFillOn`, `checkSpotMappingConflicts` with malformed/DeviceN/1 MiB bounds) | QR-3 (`b4a682b`, `9ee188b`), QR-3A (`545afd8`) |
| M7 (bleed corner squares) | Confirmed by reading `Bleed.cpp` extend-edges. | QR-3 |
| M9 (`/All`,`/None` in legacy convert-all) | **Partially fixed/changed**: OE-3A/OE-3B admit only qualified ordinary Separations with DeviceCMYK alternates and explicitly reject `/All`/`None`; the *legacy* recursive path (`ColorReplace.cpp` `anySpot`) still matches them. | QR-3 |
| M10 (hairline width = geometric mean) | **Fixed and verified (QR-6)** (`ObjectScanner.cpp` `computeStrokeWidthBounds` uses exact 2×2 singular values $\sigma_{\min}, \sigma_{\max}$; `0 w` hairline distinguished from finite thin strokes). | QR-6 (`118dfb9`) |
| M11 (TAC vector-only) | **Fixed and verified (QR-6)** (`Preflight.cpp` `measureRenderedProcessTac` samples bounded C+M+Y+K separation plates separately from nominal single-object component sum). | QR-6 (`118dfb9`) |
| M12–M17, M20 | Confirmed by reading the app-layer code (inventory stale-result, cancelled-as-complete, wrong-version findings, failed-open, GUI-thread work, preview close, ICC order). | QR-7 |
| M18, M19 | **Fixed and verified (QR-6)** (`PreflightProfile.cpp` `1 MiB` JSON cap, `NaN`/`Inf` rejection, transactional schema validation; `ExportValidation.cpp` finiteness checks; `PageGeometry.cpp`/`PageBoxes.cpp` raw page-box/UserUnit/Rotate metadata & validation). | QR-6 (`118dfb9`) |

## Low — audited subset

Confirmed by reading (no reproduction yet, consistent with review): the
check-then-rename overwrite hazards (`Fixups.cpp:1045`, `Bleed.cpp:1020` —
`std::filesystem::rename` on MSVC replaces); uncompressed rewrites (three
sites); `TextOutline` depth-4 form scan while header claims Form checking;
`Bleed.cpp:454` `plan.pages[i]` indexing; `PdfSeparationEngine.cpp:663`
clamp with lo>hi (called with rx1 ≥ rx0+1e-3 so currently safe, but NaN
inputs pass to `fz_run_page`); TAC header/comment mismatch; CmykDisplay
83k conversions; `PlateCompositor.cpp:150-156` `std::thread` ctor throw ⇒
`std::terminate`; `ExportJob.cpp:75-80` double-`start()` assigns a joinable
`std::thread` (guarded only by `started_` flag set *after* the thread
starts — race window confirmed); the Preflight message nits. These map to
QR-2/QR-5/QR-6; the four crash-shaped ones (clamp/NaN, bleed indexing,
ExportJob::start, thread-ctor) are in scope for QR-1D.

## Documentation discrepancies

- **FIXES.md mislabels the text-to-outlines fix as "H2"**; review.md (the
  authority) numbers it **H5**. Corrected in all remediation documents.
- All "docs vs code" items in review.md §"Where the docs and the code
  disagree" remain relevant; correction is bundled with the owning QR phase
  (e.g. README font-claim wording with H11, `Bleed.h` claim with QR-2).
- review.md's "qualified checkpoint de78aae/7aaeacb" is stale; actual is
  `b2bb143` (43-test baseline, not 42).

## Owner decisions required

1. QR-4 print-intent policy (viewer View vs Print toggle) and whether the
   golden baseline may ever change after per-plane evidence.
2. QR-5 M1: implement Gray+1-bit or disable it consistently.
3. QR-6: whether preflight sampling-resolution caps may change approved
   rule behavior (requires a difference report). **Decided 2026-12-24:** the owner asked for small
   overlaps to be caught; see `TAC_SAMPLING_DIFFERENCE_REPORT.md`.
4. QR-8: appetite for the engine split vs targeted fixes.
