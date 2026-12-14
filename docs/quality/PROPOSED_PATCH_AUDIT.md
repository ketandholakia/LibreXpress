# QR-0 — Proposed patch audit (`librexpress-review-fixes.txt` / `FIXES.md`)

**Correction notice:** `QR0_ERRATA.md` withdraws unsupported snapshot-age
and patch-applicability claims below. The patch was reviewed hunk-by-hunk,
not applied wholesale; no dry-run applicability result was captured.

The proposed patch is an **uncompiled proposal** written against the
reviewer's ZIP snapshot, which predates OE-3A/OE-3B. It was **not** applied
with `git apply`; each hunk was read against `b2bb143` and classified. Verdict
summary: the C1 and H8 hunks are close to adoptable with small corrections;
the H1 hunk is directionally right but under-specified; the H6 hunk is a
global behavior change requiring the QR-4 gate; the H5 hunk is incomplete
as a publication fix; the H9 hunk fixes the reported case but leaves the
`sampleInk` identity hole open.

Note: `FIXES.md` calls the text-to-outlines item "H2"; the authoritative
`review.md` ID is **H5**. This audit uses review.md's IDs.

| Hunk | Verdict | Detail |
| --- | --- | --- |
| `PageGeometry.cpp` (C1) | **Adopt in QR-1 with corrections** | Removes recursion and iterates the flat array — correct core idea. Gaps: no array-length cap (a giant array still walks far, though linearly); a non-name element falls through `nonNormalBlendName` ⇒ `false` ⇒ "Normal", i.e. malformed metadata is silently interpreted as verified Normal blending — the remediation requirement is the opposite (fail closed to non-Normal/unknown). Must also confirm `pdf_array_get` on a non-array element cannot loop (it can't; it's a single pass). |
| `MainWindow.cpp` dtor (H8) | **Adopt in QR-1 with corrections** | `docCancel_ = true; docWatcher_.waitForFinished();` placed with the other joins is the right minimal fix. Gaps: ordering must precede every member the worker touches (`engine_` is a member destroyed after the dtor body — joining inside the dtor body is fine, but the join must come *before* the settings write and, more importantly, before the `QProgressDialog` guard dies; the progress dialog is parented to `this`, destroyed with the widget tree after the dtor body, so joining in the body is safe). The worker's `guard` (QPointer) is *read from the worker thread* — QPointer is not thread-safe to read cross-thread; the QR-1 fix replaces that with a GUI-thread-safe progress shim. Also `docCancel_` is `std::atomic<bool>` — assignment `= true` is fine. |
| `MainWindow.cpp` outline dialog (H5 UI half) | **Adopt in QR-2 with corrections** | `DontConfirmOverwrite` + existence check + case-insensitive compare is a real improvement but only the UI half; case-insensitive compare still misses hard links, 8.3 and UNC aliases. The core-side `OutputTransaction` migration (below) is the actual gate. |
| `Fixups.cpp` / `Preflight.cpp` (H1) | **Adopt direction in QR-3, not QR-1; extend** | Adding `/OPM 1` to gsOn, tracking OPM, 8 restore dicts, and making preview/preflight require `overprint && opm==1` matches ISO 32000-1 §8.6.7 and the existing `opmKnown/opm` scanner fields. Gaps the review itself flags: gsOn also sets stroke `/OP` (mode 2/6 stroke overprint unasked — M6); H3 (unknown inherited state in Forms) makes the restore wrong inside forms; verification must become an authored-plate oracle (underlying C/M/Y retained), else `overprintPlatesIntact` still passes trivially. One unused-variable wart in the hunk (`textOpm` written but the new index uses it — fine — while the *preview* hunk reads `object.opmKnown` — the scanner must actually populate it for text; it does). |
| `TextOutline.cpp` (H5 core half) | **Reject as-is for QR-2; use as skeleton** | Correctly stages through `OutputTransaction` and refuses existing destinations. Fatal gap (also called out by the program): after the verification loop the patch unconditionally `markWritten` + `commit` — a page whose plate comparison failed is still published, and `outlineTextInFile` still returns true. H5's acceptance requires verification to be a *publication gate* (refuse or owner-confirm on any `verifyFailures`), cancellation hooks, and the dialog guards. Also verify: `runOutline` writes to the staged path — fine; both verification engines are scoped-closed before commit — good; `CancellationToken notCancelled` local — acceptable. |
| `PrintRun.h` + five call sites + `ImageIdentityAdapter` (H6) | **Do not apply in QR-1/QR-2; QR-4 gate** | Mechanically the `runPageForPrint` wrapper is sound (matches `fz_run_page` error policy, falls back for non-PDF pages; `ImageIdentityAdapter` already mirrors `pdf_run_page_with_usage` internals, so switching its usage string to "Print" is consistent). But it is a cross-cutting rendering change: plates, scanner, hover, preflight and TIFF all change content (non-printing annotations drop; print-only OC appears), the golden set is View-intent, and the fix silently changes the *viewer* too. Requires the QR-4 policy decision and per-plane difference evidence with owner approval before any golden-adjacent change. Also note the adapter comment rewrite is accurate for 1.28.7. |
| `PdfSeparationEngine` `cacheForSampling` (H9) | **Adopt in QR-1 with corrections** | Default-true parameter + preflight passing false is the smallest safe change and preserves all existing callers. Gaps: `sampleInk` still trusts page index alone — after *any* future width-changing caller the hover readout is wrong again; QR-1 additionally validates raster identity (width/height/components and, where available, region geometry) and returns unavailable on mismatch. The hunk's comment block is accurate. |

## Cross-cutting patch facts

- Applies cleanly to neither `b2bb143` nor the snapshot lineage blindly:
  several hunks touch files OE-3A/B also modified (`PdfSeparationEngine.h`
  doc comment region, `ObjectScanner.cpp` includes); each adoption will be
  hand-applied hunk-by-hunk with its own regression test, per the commit
  strategy.
- The patch author's own "Still open" note (H3) is confirmed and folded
  into QR-3.
- Nothing in the patch addresses H2, H4, H7, H10–H12 or any M/Low item —
  consistent with `FIXES.md`'s six-item scope.
