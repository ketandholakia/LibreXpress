# Phase 7.4 — Document-wide image inventory and asynchronous scanning: notes and completion report

Branch `phase7-image-inspection` (worktree `D:\ketan\github\pdffix_phase7`), from 7.3 `aad5f49` on `main` `39ed588`.
MuPDF 1.28.7 (`C:\src\mupdf`), Qt 6.8.3, MSVC 14.44, Release x64. No merge, rebase, push, tag or publish.
`main`, the other worktrees and the uncommitted barcode work in `pdffix_desktop` were not touched.

The mandatory engineering gate of this phase was the MuPDF JPX concurrency crash inherited from
Phase 7.3 (section 1 below). Everything else builds on its verified containment.

## 0. Commits (this phase)

| Stage | Content |
|---|---|
| A | JPX crash: isolated reproduction harness, debugger evidence, verified root cause, verified application-level containment, standing regression gate (the Phase 7.3 page exclusion removed) |
| B | Document inventory: `core/ImageInventory.{h,cpp}` (builder, job, session), `image_inventory_test` |
| C | Minimal MainWindow integration: `app/ImageInventoryController.{h,cpp}`, `DocumentGeneration` counter, cancel-on-close/teardown |
| D | Performance, final regression, notes, plan update, evidence |

Exact commit hashes are listed in the final completion report; this file is the design record.

## 1. The JPX concurrency gate (mandatory)

**Observed failure (inherited):** MuPDF 1.28.7 null-dereferences when several threads encounter a
broken JPX header at the same time — reproducing with plain `ImageDetail::None`, i.e. without any
Phase 7 code. The Phase 7.3 concurrent metadata test excluded the two placeholder-JPX pages of
`phase7_metadata.pdf` as a workaround, which is not acceptable for production background scanning.

**Reproduction (isolated processes, never the production GUI):** `spikes/phase7_4_jpx_repro.cpp`
+ driver `spikes/phase7_4_jpx_repro.py` run one scenario per child process with a 60 s timeout.
Pre-containment: every multi-context JPX scenario crashed (0xC0000005), including render-vs-scan,
a valid-JPX render alongside malformed scans, and a preflight-style scan alongside inventory scans.
Three controls (single engine, one shared engine, raw MuPDF with real shared locks) never crash.
Full matrix and generated fixtures: `spikes/evidence/phase7_4/jpx_repro.md`.

**Root cause (verified, source + debugger agree — not an upstream decoder defect):** OpenJPEG's and
HarfBuzz's MuPDF integration keep the allocation context in a **process-global** pointer
(`fz_opj_secret`, `fz_hb_secret`), guarded by `fz_ft_lock` — and `load-jpx.c` states the contract:
the lock handlers **must be shared between all contexts in use at one time**.
`fz_new_context(NULL, NULL, …)` installs `fz_locks_default`, whose lock/unlock are **empty
functions**; every context this app created (ten call sites) therefore had no locking, and two
threads inside OpenJPEG race the global: one thread's unlock sets it to NULL, the other's next
`opj_*` allocation dereferences the NULL context (cdb: `do_scavenging_malloc`, `mov rax,[rcx+40h]`
with rcx=0, stack `opj_create_decompress ← jpx_read_image ← fz_load_jpx_info ← pdf_load_image_imp
← pdf_process_Do ← runScan`). This is the handover's Option A — a threading-contract violation in
the application — and the same race class exists for HarfBuzz text shaping (window too narrow to
reproduce in the harness; covered by the same fix).

**Containment (unmodified MuPDF):** `core/MupdfContext.{h,cpp}` — `pdffix::newMupdfContext(storeBytes)`
creates every `fz_context` with **one process-wide `fz_locks_context`** backed by real
`std::mutex`es. All ten `core/` sites plus three direct test sites now use it. This is exactly
MuPDF's documented multi-context model (the arrangement `fz_clone_context` insists on), and it
serialises the decoder/shaper sections that carry the process-global secret across all engines.
No application lock is taken across UI work and none nests with the engine mutex (the shared locks
are taken only inside MuPDF calls, in MuPDF's own order). MuPDF was not patched, rebuilt or
upgraded.

**Acceptance (§8.4):** all six crashing scenarios re-run clean post-fix (41/41 child runs on the
shipped binaries; `jpx_repro_post_containment_final.txt`); the Phase 7.3 exclusion is REMOVED —
`image_metadata_test`'s concurrency section now scans pages 7/8 on 8 threads as the standing gate;
the new `image_inventory_test` runs 8 engines × whole-document inventories of the malformed-JPX
fixture concurrently with a rendering thread and a preflight-style scanning thread.

**Debug builds** were not tested (no Debug MuPDF build exists here; building one is not
authorised). Expected Debug behaviour is an assert-abort in the shim instead of the silent AV.

## 2. Inventory architecture

```
MainWindow (owner)
  GenerationCounter inventoryGeneration_   bumped on openPath() success (= open/reload/replace)
  ImageInventoryController (app/, QObject)  QtConcurrent::run + QFutureWatcher, per-request filters
     worker thread: runInventoryJob(engine, pages, ScanOptions{Metadata}, generation, requestId, token)
        runPagedJob (core/Cancellation.h)   checkpoint before every page; per-page states
           page step: engine.scanObjects(page, Metadata, …) under the engine mutex
                      InventoryBuilder.addPage(scan)  — resources merged by key, observations kept
        finalizeInventory                    report states copied; non-Scanned pages dropped
     acceptance boundary: ImageInventorySession::accept(result) on the UI thread
        accepted only when requestId == current AND generation == current
```

* **Qt-free core** (`core/ImageInventory.h`): `InventoryBuilder` (aggregation), `runInventoryJob`
  (the job, runs on the calling thread), `ImageInventorySession` (request ids + generation-stamped
  acceptance + cancellation source). Independently testable without Qt.
* **Reuse aggregation** reuses the approved model: one `ImageResource` per key (`x<xref>` /
  `i:<container>:<ordinal>`), every paint an `ImageObservation`, counts derived from observations
  via `reuseCount()` with `documentCountComplete`/`pageScanned` scope flags. Distinct XObjects
  with identical pixels stay distinct; identically named resources in different scopes cannot
  collide (keys are xref-based); unknown identities are never merged (no key, explicit
  `identityReason`); repeated jobs never inflate (fresh builder per job, wholesale acceptance);
  metadata cache counters are carried separately and never become placement counts.
* **Selection identity** stays separate: `objectId` only for `Selectable` observations, never
  fabricated (enforced by `validateInventory`, checked in the tests).
* **Statuses** come from `runPagedJob`: `Complete`, `CompleteWithFailures`, `Cancelled` (any
  NotScanned/Cancelled page); a partial inventory is never reported complete; failed pages keep
  their error strings and contribute no observations.
* **Error handling** preserves the five metadata states and the Phase 7.3 limitations (§17 of the
  handover): dictionaries only, no decoding, inline images without filter chains, LZW/JPX/CCITT/
  JBIG2 dictionary-level only. A scan failure is never converted to a zero-image result: it marks
  the page `Failed` (`CompleteWithFailures` overall). If the adapter degrades a page (Option C or
  fault), the page still completes with geometry-only observations carrying explicit reasons —
  this is the approved honest-coverage policy, not a silent zero.

## 3. Cancellation, generation safety, progress

* Page-granular cooperative cancellation via the Phase 7.1 foundation. The step checks the token
  after each page and discards a page that observed a request (nothing of an interrupted page is
  published); the runner's checkpoint prevents any further page from starting — the Phase 7.1
  invariant "at most one page step in flight after requestCancel()" holds (tested deterministically
  through the `inventory_testing::setPageStepHook` seam, not with sleeps).
* **Measured cancellation latency** (9 repetitions, two runs): `preflight_big.pdf` cancel inside
  page 45 → **3.8–4.2 ms**; image-dense fixture cancel inside image-heavy page 30 → **9.9 ms**.
  Latency is bounded by the in-flight page (a page with 51 images takes ~10 ms) — cancellation is
  NOT promised instantaneous, exactly as documented in Phase 7.1.
* **Stale protection:** a result is accepted only at the acceptance boundary and only when its
  request id is the current one AND its `DocumentGeneration` is current. Close/replace/reopen
  bump the generation (`MainWindow::openPath` success covers open, reload and replace-by-reopen —
  every document change in the app funnels through it); superseded requests are rejected there,
  and their progress never reaches the UI (the controller filters by `isCurrent(requestId)` on
  the worker side). A cancel arriving between job completion and delivery still accepts the
  result when it is factually complete (documented decision; the flag is visible to the receiver).
* **Close/replace/shutdown:** the controller's `cancelAndWait()` runs FIRST in `~MainWindow`
  (the worker uses `engine_`), and is the required call before any engine teardown; bounded by
  one page of MuPDF work (measured worst **15–17 ms** including closeDocument). Results are plain
  data and remain valid after `closeDocument()` (tested).
* **Progress** (per job): total/scope, pages started/scanned/failed, in-flight page, observation
  and resource counts, metadata cache hits/misses, status, cancellation flag. Monotonic within a
  job (tested); at most two callbacks per page plus start/end — per-page granularity, never per
  operator; a cancelled job never announces `Complete` in any snapshot (tested); superseded jobs
  never send accepted updates (tested).

## 4. Threading and MuPDF ownership

* One worker thread per inventory job (QtConcurrent::run in the app; plain `std::thread` in the
  Qt-free tests). Pages of a job are sequential — page-granular cancellation, documented.
* The engine mutex serialises scan with rendering per page (the 7.4 roadmap arrangement). All
  contexts share the process-wide lock set (section 1), which is what makes concurrent
  render/scan/preflight across engines safe — verified by the concurrent sections of both test
  targets and the harness.
* No `QWidget` access from workers; results are immutable plain data moved to the UI thread; the
  raw engine pointer is captured exactly like the existing render/preflight jobs do; no worker
  outlives its owner (`cancelAndWait()` before teardown; tested by the close/replace/shutdown
  scenarios). No lock is held while UI callbacks run (the worker's progress lambda only checks an
  atomic request id and emits; the acceptance runs in the watcher's `finished` on the UI thread).
* No recursive event-loop processing anywhere in the new code.

## 5. MainWindow minimal integration (no production panel)

`app/ImageInventoryController.{h,cpp}` is the Phase 7.6-ready wiring: `startDocumentScan()`,
`startPageScan(page)`, `cancel()`, `cancelAndWait()`, signals `progressUpdated` / `scanFinished`.
No UI calls it yet (the Images dock is 7.6); it exists so the lifecycle and thread-ownership
pattern is in place and reviewable, and so the destructor path is exercised. The `DocumentGeneration`
counter now lives in `MainWindow` and is bumped where the document changes.

## 6. Tests (`image_inventory_test`, new CTest target #19; 183 checks, 5 consecutive runs clean)

| Section | Coverage |
|---|---|
| builder | scope enforcement, resource merge by key, observations kept, `validateInventory` |
| aggregation | reuse within page / across pages; distinct-identical-pixels; keyless observations; repeated jobs; `reuseCount` document counts complete |
| job | whole-document vs per-page reference equality; single-page scope; empty scope; injected page failure (`CompleteWithFailures`, no observations from the failed page, error kept); no-image document (150-page `preflight_big.pdf`, zero observations, complete); metadata cache cold vs warm with identical placement counts |
| cancel | all twelve lifecycle scenarios of the handover §14, deterministically (hook seam): cancel before start / during first page / mid document; restart after cancel; cancel at last page; close during scan (join before teardown, plain data after close); replace during scan (generation bump → rejection); scope change mid-scan; new request while cancelling; shutdown while active; measured latency |
| session | request ids; acceptance boundary (request + generation); stale-request, stale-generation and duplicate-delivery rejection; late old result cannot replace a newer one; reset |
| progress | monotonic counters; in-flight page; final `Complete` announced once; cancelled job never announces Complete; superseded request filtered by `isCurrent` |
| concurrency | **JPX acceptance gate:** 8 engines × 2 whole-document Metadata inventories of the 58-page malformed-JPX fixture (pages 7/8 included) equal to the single-thread reference while a rendering thread and a preflight-style scanning thread run on further engines; 10 repeated scans of the malformed-JPX page reproduce the reference |

Plus the standing gates: `image_metadata_test` concurrency now includes pages 7/8 (exclusion
removed), `scanner_equivalence_test` unchanged, `render_golden_test` unchanged.

## 7. Performance (9 interleaved repetitions × 2 complete runs, warm file cache)

`spikes/phase7_4_perf.cpp`, logs `spikes/evidence/phase7_4/perf_run{1,2}.txt` (medians):

| Fixture | pages | paints | None ms | Bare Meta ms | Job ms | job vs bare |
|---|---:|---:|---:|---:|---:|---:|
| clean.pdf | 1 | 0 | 0.71 | 0.71 | 0.72 | noise |
| preflight_big.pdf | 150 | 0 | 8.3 | 8.5 | 8.5 | noise |
| phase7_images.pdf | 20 | 76 | 2.6 | 3.1 | 3.5 | +1.2 µs/paint |
| phase7_metadata.pdf | 58 | 50 | 8.8 | 9.1 | 10.1 | +19 µs/paint (few, mixed pages) |
| phase7_perf_images.pdf | 100 | 5,100 | 11.5 | 24.7 | 31.7 | +1.4 µs/paint |
| high_reuse (4 resources) | 100 | 5,000 | 12.1 | 18.7 | 26.0 | +1.5 µs/paint |
| many_distinct (5,000 resources) | 100 | 5,000 | 104.7 | 134.3 | 191.7 | +11.5 µs/paint (staging 5,000 distinct resources) |
| no_images | 100 | 0 | 2.4 | 2.4 | 2.5 | noise |

* **Job/aggregation overhead** ≈ 1.4–1.5 µs per paint on image-dense documents (copies through the
  builder into the plain-data inventory) and ≈ 11.5 µs per DISTINCT resource on the pathological
  5,000-distinct document (each `ImageResource` is a ~20-field Meta struct). A document-wide
  inventory of a realistic page count costs single-digit milliseconds — well under one frame.
* **Containment cost:** None-mode passes regress ~10–15 % wall time vs the 7.2 record
  (e.g. `preflight_big` 7.44 → 8.3 ms; perf fixture 9.94 → 11.5 ms). Direction and magnitude are
  expected: FZ_LOCK_ALLOC/FZ_LOCK_FREETYPE are real mutexes now, where they were no-ops before;
  every `fz_keep`/`fz_drop` and every decoder section takes them. Part of the delta may be
  machine-state drift (the 7.2 numbers were recorded on 2026-12-08); both explanations are
  documented and no optimisation was attempted at the cost of safety. Single-context rendering
  remains raster-bound; the lock is uncontended in the foreground-only case.
* **Foreground-render impact (engine-level proxy for GUI responsiveness):** a 20-page/15k-object
  render pass measured while an inventory runs on a second engine gave +25 % (run 1) and −29 %
  (run 2) — i.e. within run-to-run machine variance; no consistent regression was measurable at
  engine level. True GUI event-loop responsiveness is pending manual QA with the Images dock
  (Phase 7.6) — not claimed from synthetic fixtures.
* **Memory:** a 5,000-distinct-resource job stages ≈ 32 MB of plain inventory data, stable across
  5 repeated jobs on one engine (68.7 → 70.2 → 69.4 MB, no growth); 60 open/job/close rounds
  oscillate 36.8 → 58.6 MB (allocator retention, the pattern Phase 7.3 already recorded), no
  monotonic growth; released on close.
* **Cancellation** 3.8–4.2 ms / 9.9 ms; **close during scan** (cancel+join+close) worst 15–17 ms
  over 5 runs; cancellation is page-granular and never claimed otherwise.

## 8. Regression verification

* Full build (all targets incl. `LibreXpress.exe`, `-j 2`): success.
* CTest **19/19** (18 existing + `image_inventory_test`), log `spikes/evidence/phase7_4/ctest_final.log` (the earlier `ctest_stage1.log` ran while the app target was still being repaired; the final log is the verification record).
* `render_hashes.txt` unchanged and identical to `main` (23/23 via `render_golden_test`; file SHA
  verified at handover and re-checked at commit time).
* 63-file scanner baseline, 261 pages, 16,440 PageObjects, 37,584 hit-test probes per mode:
  unchanged (`scanner_equivalence_test`).
* New metadata fixture and `phase7_fixtures.sha256` (5 entries): valid at handover; fixture
  manifest re-verified (`sha256sum -c` from `testdata/`).
* Identity fallback: Option C and injected-fault paths re-tested unchanged (`image_identity_test`,
  `image_metadata_test`).
* Known environment note: `ctest` must run with a **user-writable TMP and TEMP** (the sandbox pins
  TMP to a restricted directory; `testFixups` then aborts 0xc0000409 — pre-existing DEVSETUP
  issue, unrelated to this phase's code).

## 9. Limitations and remaining risks

* Cancellation is page-granular; an indefinitely long single page (the MuPDF form-resource-push
  hang risk from 7.2/7.3 under memory exhaustion) is NOT interruptible — unchanged risk,
  documented there, not worsened by this phase (the inventory runs the same per-page scans).
* Mid-page checkpoints would need `fz_cookie`; not implemented (same decision basis as 7.1).
* The form-resource-push hang remains a residual MuPDF dependency risk under memory exhaustion
  (7.3 §9); the inventory adds no new trigger (it uses `scanObjects` only).
* HarfBuzz shaping is serialised process-wide by the same shared locks; a text-rendering workload
  across two engines would interleave at shaping-call granularity (never observed as a bottleneck;
  measured render impact within noise).
* The GUI-responsiveness claim awaits manual QA with the actual UI (7.6).
* Debug-build behaviour of the JPX shim is expected to assert instead of crash; untested (no
  Debug MuPDF build authorised).
* Performance numbers are from synthetic fixtures; no customer-workload claims.

## 10. Reproduction

```powershell
cmake --build build -j 2                                # full build
ctest --test-dir build                                  # 19 targets (TMP/TEMP must be user-writable)
python -I spikes/phase7_4_jpx_repro.py build/phase7_4_jpx_repro.exe testdata 5   # JPX gate (child processes)
build/phase7_4_perf.exe testdata build/perf73 9 > perf.txt               # performance
python -I spikes/phase7_3_perf_fixtures.py build/perf73                  # perf fixtures (if missing)
```

Evidence: `spikes/evidence/phase7_4/` — `jpx_repro.md` (reproduction matrix, debugger stack, root
cause), `jpx_crash_stack_symbols.txt`, `jpx_repro_post_containment_final.txt`,
`image_inventory_test_output.txt`, `perf_run1.txt`, `perf_run2.txt`, `ctest_stage1.log`.
