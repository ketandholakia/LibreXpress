# Phase 7.4 — JPX concurrency crash: reproduction and root cause (evidence)

Date: 2026-12-09. Worktree `D:\ketan\github\pdffix_phase7`, branch `phase7-image-inspection`,
baseline `aad5f49`. MuPDF 1.28.7 (`C:\src\mupdf`), Release x64, MSVC 14.44.
Harness: `spikes/phase7_4_jpx_repro.cpp` + driver `spikes/phase7_4_jpx_repro.py`
(one scenario per child process, 60 s timeout each). Logs in this directory:
`jpx_repro_pre_containment.txt`, `jpx_crash_stack_wide.txt` (raw),
`jpx_crash_stack_symbols.txt` (named via `build/phase7_4_jpx_repro.map`, built with `/MAP`).

## 1. Observed failure (inherited from Phase 7.3)

Two or more threads encountering a broken JPX header at the same time crash MuPDF 1.28.7 with a
null dereference — reproducing **without any Phase 7 code** (`ImageDetail::None`). The Phase 7.3
concurrent metadata test therefore excluded the two placeholder-JPX pages (7 and 8) of
`phase7_metadata.pdf` — an unacceptable production solution, hence this mandatory gate.

## 2. Reproduction (pre-containment, `aad5f49` code)

Scenarios (threads × reps in brackets; every child process fresh; exit code 3221225477 =
0xC0000005 access violation):

| Scenario | What it does | Result |
|---|---|---|
| `single` [4×40] | 1 engine, scan JPX pages 7/8 | ok — 80 scans, 0 failures |
| `shared-engine` [4×40] | 4 threads, ONE engine (engine mutex serialises) | ok — 320 scans, 0 failures |
| `cloned-raw` [4×40] | raw MuPDF, one context with REAL mutex locks, 4 clones run JPX pages | ok — 320 runs, 0 failures |
| `same-engines` [8×25] ×3 | 8 engines/threads, same PDF, None-mode scans of pages 7/8 | **CRASH ×3** |
| `wide-engines` [8×25] ×3 | 8 engines/threads, generated wide malformed JPX page | **CRASH ×3** |
| `diff-engines` [8×25] ×3 | 4 threads file A + 4 threads file B | **CRASH ×3** |
| `render-vs-scan` [8×25] ×3 | engine A renders the malformed page, engines B.. scan it | **CRASH ×3** |
| `valid-vs-broken` [8×25] ×3 | engine A renders a VALID JPX (hand-built minimal J2K codestream), engines B.. scan malformed JPX | **CRASH ×3** |
| `preflight-vs-scan` [8×25] ×3 | engine A preflight-style None scans all pages, engines B.. scan malformed JPX | **CRASH ×3** |
| `text-engines` [8×25] ×3 | 8 engines render `text_embedded.pdf` concurrently (harfbuzz exposure) | ok ×3 (0/3) |

18 of 21 child runs crashed (all six multi-context JPX scenarios, 100%). The `text-engines`
scenario did **not** reproduce in this budget — the harfbuzz race window (shaping calls only) is
far narrower than the JPX one; the mechanism is identical (see below) and the containment covers it.

Generated fixtures (in-memory, written to %TEMP% by the harness, deleted with it):
`phase7_4_jpx_wide_a/b.pdf` — one page painting a JPX XObject whose payload is a JP2 container
(signature + ftyp + jp2h/ihdr + jp2c with SOC/SIZ declaring 4096 components, truncated before any
SOT) so every `opj_read_header` attempt allocates and frees a 4096-component image before failing;
`phase7_4_jpx_valid.pdf` — a 64×64 single-component J2K codestream (SOC/SIZ/COD/QCD/SOT/SOD with an
empty packet/EOC) that OpenJPEG parses and fully decodes successfully. The pinned regression fixture
`testdata/phase7_metadata.pdf` was not modified.

## 3. Debugger evidence

cdb (Windows Kits 10 debuggers), second-chance AV, module+RVA frames resolved through the
`/MAP` file (Release links carry no PDB):

```
(…): Access violation - code c0000005
phase7_4_jpx_repro+0x8b22c:
mov rax, qword ptr [rcx+40h]   ds:00000000`00000040   ; rcx == 0

stack (innermost first, map-resolved):
  do_scavenging_malloc            <- fz_malloc_no_throw(ctx=NULL, ...) dereferences the NULL context
  fz_opj_thread_pool_create       <- OpenJPEG allocating during codec creation
  fz_opj_j2k_create_decompress
  fz_opj_jp2_create
  fz_opj_create_decompress        <- opj_create_decompress shim (load-jpx.c)
  jpx_read_image
  fz_load_jpx_info                <- the only-meta JPX header parse
  pdf_load_jpx_as_compressed_image
  pdf_load_image_imp              <- plain Do-operator image load during fz_run_page
  pdf_process_Do
  … pdffix::runScan (ObjectScanner) → std::thread
```

## 4. Root cause (verified — source + dynamic evidence agree)

`C:\src\mupdf\source\fitz\load-jpx.c` (lines 81–126; `harfbuzz.c` lines 122–151 are the same
pattern):

* OpenJPEG's `opj_malloc/calloc/realloc/free` are shimmed to `fz_malloc_no_throw(ctx, …)` etc.,
  where `ctx` is the **process-global** `static fz_context *fz_opj_secret`.
* `fz_opj_lock(ctx)` sets the secret under `fz_ft_lock(ctx)` — MuPDF's FZ_LOCK_FREETYPE — and
  `fz_opj_unlock` clears it. The source states: *"It is therefore vital that any fz_lock/fz_unlock
  handlers are shared between all the fz_contexts in use at a time."*
* `fz_new_context(NULL, NULL, …)` installs `fz_locks_default` (`memory.c:312`), whose
  `lock`/`unlock` are **empty functions**. Every `PdfSeparationEngine` (and every fix-up/bleed/
  colour-replace/text-outline helper context) was created exactly that way: ten call sites, no
  locking, ten independent contexts.
* Two threads in OpenJPEG at once therefore race the secret: thread B overwrites it mid-decode of
  thread A; A's unlock sets it back to NULL; B's next `opj_*` allocation gets `ctx == NULL`.
  Release builds compile the shim's `assert(ctx != NULL)` out (`NDEBUG`) and dereference the NULL
  context — exactly the observed `do_scavenging_malloc` crash at `[rcx+40h]`, `rcx == 0`.

Verified root cause, not hypothesis: the crashing frame, the NULL pointer, the no-op locks, and the
source-level contract are all confirmed, and the clone control (`cloned-raw`, real shared locks)
completes cleanly under the same concurrency. This is an application-side MuPDF threading-contract
violation (the handover's Option A), not a defect inside OpenJPEG: OpenJPEG itself never runs
concurrently once the locks are real. The environment builds Release only; Debug behaviour
(assert-abort instead of AV) is expected but was not tested — no Debug MuPDF build exists here, and
building one is not authorised.

## 5. Containment (implemented in this phase, unmodified MuPDF)

`core/MupdfContext.{h,cpp}`: `pdffix::newMupdfContext(storeBytes)` creates every `fz_context` with
one **process-wide `fz_locks_context`** backed by real `std::mutex`es (FZ_LOCK_MAX entries,
function-local static, constructed before the first context and destroyed after main). All ten
`core/` call sites plus the three direct test sites (`core_test`, `image_identity_test`'s
`newCtx`, `fixup_probe`) now go through it. That is precisely MuPDF's documented multi-context
model — the same arrangement `fz_clone_context` insists on — and it serialises the decoder/shaper
sections across all contexts of the process, which is what the global-secret protocol requires.

Consequences, documented deliberately:
* JPX header/decode sections and HarfBuzz shaping are serialised **process-wide** (they already are
  within one context; this extends it across contexts). Parallel rendering of JPX- or text-heavy
  documents on two engines interleaves at section granularity instead of byte level. Measured in
  Stage I; budgets re-checked.
* No application lock is held across UI work and no lock nests with the engine mutex: the shared
  locks are taken only inside MuPDF calls, in MuPDF's own order (FZ_LOCK_FREETYPE ⊃ FZ_LOCK_ALLOC
  as in `fz_ft_lock`), and no MuPDF code path ever takes an application mutex.
* `spikes/phase7_3_oom_probe.cpp` keeps a raw single-threaded context by design (dependency-behaviour
  probe); it is not part of any concurrent path.

## 6. Post-containment verification

1. **Harness scenarios.** All six crashing scenarios re-run on a containment binary (the same
   driver, same thread/rep counts): 30/30 child runs completed normally, zero abnormal
   terminations (`jpx_repro_post_containment_first.txt`; a final confirmation run on the shipped
   binaries is `jpx_repro_post_containment_final.txt`). The three controls still pass.
2. **Standing regression gate.** `image_metadata_test` no longer excludes pages 7/8: its
   concurrency section now compares full 58-page signatures (including the malformed-JPX pages)
   across 8 threads × 4 scans on separate engines plus 4 threads on one shared engine. The test
   was updated deliberately as part of the containment; skipping the pages was the Phase 7.3
   workaround this phase replaces.
3. **Inventory-level gate.** The new `image_inventory_test` runs 8 engines × 2 whole-document
   Metadata inventories of `phase7_metadata.pdf` (pages 7/8 included) against a single-thread
   reference **while a rendering thread and a preflight-style scanning thread run on further
   engines** — 183 checks, 0 failures, verified over 5 consecutive runs. This is the §8.4
   "rendering and scanning can coexist safely" acceptance.
