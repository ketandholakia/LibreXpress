# QR-1 reproduction and correction notes

## C1

Baseline OS-level stack overflow is retained in
`spikes/evidence/quality/qr0/c1_reproduction.log`, with fixture limitations
corrected in `QR0_ERRATA.md`. Independent timed child cases are permanent
in `quality_c1_blend_test` (initial implementation commit `e75093d`).
Inspection is bounded to 64 flat name entries. Malformed/empty/oversized
arrays or non-name scalars conservatively set transparency-used and an
explicit `blendInspectionIncomplete` flag, surfaced as unknown/incomplete
in preflight rather than a claim of verified Normal.

## H8

Confirmed by ownership audit: the original destructor never signalled
`docCancel_` or waited on `docWatcher_`, although that future captured both
member addresses and the engine. The original progress callback read a
QPointer on the worker thread. No baseline UAF crash is claimed.

Permanent `quality_qr1_ui_test` supplies a deterministic held future:
after entering, it cannot return until destructor cancellation, and then
must use the still-live engine. It also repeatedly runs the real
production all-pages code, destroys the progress dialog independently,
cancels/restarts, closes during work, and dispatches stale GUI events after
window destruction. All worker progress is now atomic state only; the
GUI-owned timer touches the widget on the GUI thread. The destructor join
does not require GUI event processing. This changes neither MuPDF/JPX
locking nor page-level cancellation granularity.

## H9

Baseline runtime reproduction against the untouched, previously qualified
`b2bb143` header/core library is in `h9_baseline_reproduction.log`: a cyan
pixel in the 1200-pixel displayed raster becomes reported as black after
actual reverse-text all-pages preflight replaces the cache at 600 pixels.
The standalone baseline-only source is
`spikes/quality/qr1_baseline_cache_probe.cpp`; it intentionally uses the
old API and is not a new production build target.

The production correction has two independent safeguards:

1. Background preflight passes `cacheForSampling=false`, preserving BOTH
   the displayed base and detail caches.
2. Sampling requires the displayed PageSeparation, not just a page index.
   A process-wide opaque render identity distinguishes engines, document
   reloads, same-size rerenders and same-size regions at different origins.
   Dimensions/channel count are also validated. Mismatches return unavailable.

Identity is in-memory only; wire-format bytes and plate pixels are unchanged.
Permanent regressions exercise actual preflight, base/region transitions,
Before/After engine identity and stale document/render contexts.
The UI regression also verifies actual status-bar ink text, and that an
injected stale identity says unavailable rather than leaving old numbers.

## QR-1D (narrow guards, not hostile-PDF hardening)

| Defect | Confirmation / regression |
|---|---|
| Region clamp precondition | Old x0=pageWidth gives lower=pageWidth+.001 > upper=pageWidth. Runtime guard rejects right/bottom-edge and reversed regions before that clamp. |
| Nonfinite/overflowing conversion | Old NaN bounds pass sign tests; lround/cast occur before integer clamping. New finite checks precede rendering and floating-point clamp precedes region/preflight casts. A tall real PDF exercises unrepresentable page-height rejection. UI hover rejects NaN/Inf/out-of-range points before conversion. |
| Bleed plan indexing | Old reopened page count directly indexes caller's vector. Real PDF tests supply empty, oversized and wrong-page-index plans; failure occurs before writes/index use. |
| ExportJob start race | Old one-shot flag was claimed inside the newly spawned worker. Two starts before that claim can assign over a joinable thread. Flag is now claimed before launch; creation/join is serialized. Twenty rounds of eight simultaneous starts assert one execution and terminal event, plus safe repeated starts after completion. |
| Compositor thread creation | C++ destruction of a joinable thread during unwinding calls terminate. Production row scheduling now catches launch failure, joins existing workers and returns false. Injected launch failures at 0/1/3 verify the failure path without exhausting machine resources. |

The last two defects are structurally confirmed by C++ thread ownership
rules; tests use scheduling stress and injected construction failure,
not a claim of a deterministic baseline OS-resource-exhaustion crash.

Global raster memory/complexity budgets, interrupting a page mid-render,
publication migration, print intent, overprint algorithms and TIFF bit
semantics remain outside QR-1.

## Full-suite correction (assertion preserved)

The initial full Release build passed, but full serial CTest was 45/46.
The new bleed-plan guard rejected invalid input correctly; the caller's
error string still contained the earlier tall-raster failure because the
old writer only filled an empty error string. `81f86e9` makes the writer
return its current error (and clear it on success). The original assertion
requiring a page-count/page-index error and no output is unchanged.
The failed complete-suite log is retained in
`spikes/evidence/quality/qr1/pre_final_review/`.
