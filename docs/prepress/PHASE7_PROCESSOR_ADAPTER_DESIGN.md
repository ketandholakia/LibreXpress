# Phase 7 — Option A production processor adapter: design (Phase 7.1 deliverable, NOT implemented)

Status: **implemented in Phase 7.2** (`core/ImageIdentityAdapter.{h,cpp}`, `ObjectScanner` `ScanOptions::imageDetail`);
see `PHASE7_2_NOTES.md` for what was built, deviations and evidence. Implementation deviations from this design: frame
depth is the resource-stack depth *at* the push hook (MuPDF links the node first); the registry-miss fallback is taken
only from page runs (operator tables depend on the device); inline images in unscoped containers get no key.
Original status line: design for review; implementation was Phase 7.2
(see the roadmap in `PHASE7_IMAGE_INSPECTION_PLAN.md` §0B). Evidence: `spikes/evidence/phase7/results.md`,
`spikes/phase7_scanner_exp.cpp` (spike; it uses a `thread_local` state pointer as a simplification that this
design removes).

## 1. Purpose and boundary

Attribute each image paint that reaches the scanner's `fz_device` (`fill_image`, `fill_image_mask`,
`clip_image_mask`) to the content-stream operator that caused it (`Do` on an image XObject, or `BI`), so the
inventory can name the resource (`x<xref>` / `i:<container>:<ordinal>`), its form path and its dictionary
metadata. The adapter never changes *what* is painted or *what* the object scanner records:
`PageObjects` stay byte-identical to today (7.0 equivalence: 63 fixtures, 0 differences). Its output is a
side list of `ImageObservation`s (`core/ImageInspection.h`).

New translation unit `core/ImageIdentityAdapter.{h,cpp}` is the **only** code that writes `pdf_processor`
function pointers. `ObjectScanner.cpp` calls it only when the caller asks for identity
(`ScanOptions::imageDetail == Identity`); geometry-only scans keep today's code path exactly.

## 2. Hook ownership

| Hook (`pdf_processor` field) | Wrapped | Why |
|---|---|---|
| `op_Do_image` | yes | push a pending *image operator* frame (xref via `pdf_lookup_resource(rstack, XObject, name)`), call original, pop |
| `op_BI` | yes | pending *inline* frame with container + per-invocation ordinal |
| `op_Do_form` | yes | push a *container* frame (form xref, form path), call original, pop |
| `push_resources` | yes | lazily close container frames whose resource depth has been left (see §4) |
| `pop_resources` | **no** | the stack node is already popped when a hook would run, so `pdf_processor_pop_resources` would return the wrong dictionary (7.0 source reading) |
| `drop_processor` | yes | safety net: restores every hook and unregisters the adapter if MuPDF drops the processor while it is still attached |
| everything else | no | untouched |

The adapter attaches to a run processor it created itself (`pdf_new_run_processor` inside the scan) and that
nobody else references. It never patches a processor it did not create.

## 3. Original callback preservation and restoration

`attach()` copies the six original pointers into the adapter state **before** writing any of them, then
writes the wrappers. Each wrapper always calls the saved original (unconditionally, also when its own
bookkeeping failed). `detach()` writes the saved originals back, idempotently. Detach runs:

* from an RAII guard in the scan helper, on success and on every error path (C++ side);
* from the `drop_processor` wrapper if MuPDF releases the processor first;
* never from inside a `fz_try` frame that owns C++ objects (house rule: `fz_try` frames hold POD only; no
  `fz_context` is dropped inside `fz_try/fz_always/fz_catch`).

After detach the processor is indistinguishable from an unwrapped one (asserted by a unit test that compares
all function pointers before attach and after detach).

## 4. Processor-local identity state (no shared pending state)

All mutable state lives in one `AdapterState` object owned by the scan call: pending-operator stack,
container-frame stack, inline ordinal counters, observation list, diagnostics counters. There is **no global
and no `thread_local` pending state**.

Wrappers receive only `(fz_context*, pdf_processor*, ...)`, and `pdf_processor` has no user-data field, so
the wrapper finds its `AdapterState` through a **registry keyed by the processor pointer**:

* the registry is a small table `{pdf_processor*, AdapterState*}` holding no identity data, only the
  association; it is guarded by a mutex (lookups are a handful per image operator);
* `attach()` registers, `detach()` unregisters (RAII); a lookup miss means "not ours" and the wrapper simply
  calls the original (cannot happen for correctly attached processors, counted as a diagnostic);
* two scans on two threads use two processors and two states; they can share nothing but the registry lock.

Device-side attribution (in the scanner's device callbacks) reaches the same `AdapterState` through the
`ScanState` the device already carries (`stateOf(dev)`), not through the registry.

## 5. Nested invocation handling

Established in 7.0 by instrumentation, not assumed:

* nested forms, tiling-pattern cells and annotation appearance streams run on the **same** run processor
  (`pdf_run_xobject` → `pdf_process_contents(proc)`), so the wrappers see them; a chained/filter processor
  would be bypassed and is therefore not used;
* one operator may produce 0, 1 or several device callbacks; a soft mask makes MuPDF run the mask's content
  *during* the masked image's paint, so pending frames form a **stack** and a callback is matched against the
  innermost frame by `fz_image*` pointer (image or its `->mask`);
* container frames are pushed by `op_Do_form` and also inferred lazily from resource-stack depth on the next
  `push_resources` or operator, because `pop_resources` is not hookable (§2);
* Type 3 glyph procedures run on a **separate** processor created by MuPDF: their images are not attributable
  and are documented as such (no fabricated identity).

## 6. Exception safety

* Every wrapper is a C function body: `fz_try { bookkeeping (POD) ; original(...) } fz_always { pop frame }
  fz_catch { fz_rethrow }`. MuPDF errors from the original propagate unchanged, so MuPDF's own recovery
  (it logs and continues per operator) is not altered — 7.0 broken-input page: same behaviour as production.
* C++ work (strings, vectors) happens outside `fz_try` frames, in helpers that catch `std::bad_alloc` and set
  `AdapterState::failed`; a failed adapter stops attributing (all later observations get
  `MetaReason::IdentityDisabled`) but never stops the scan.
* Frame push/pop is balanced by `fz_always`, so an exception thrown inside a nested form cannot leave a stale
  pending frame that would mis-attribute later callbacks.

## 7. Context and thread safety

Each worker uses its own cloned `fz_context` (or the engine's context under the engine mutex, as today) and its
own processor + `AdapterState`. No MuPDF object (`fz_image*`, `pdf_obj*`) is stored in observations; pointers
held in pending frames are borrowed for the duration of one operator only and are cleared on pop. Results are
plain data (`ImageObservation`), so they survive document close safely (amendment 8).

## 8. Bounded capability self-test and Option C fallback

On first use per process (and again after any MuPDF version change), the adapter scans a tiny built-in PDF held
in memory (one page: an image XObject drawn twice, the same image through a form with local resources, one inline
image, one soft-masked image; < 2 KB) and checks: every image callback attributed; keys `x<n>`, form path and
inline key exactly as expected; 0 unattributed callbacks; hooks restored afterwards. Bounded: one page, fixed
operator count, no file I/O, measured cost to be reported in 7.2.

* Pass → identity mode available.
* Fail (or any exception) → **Option C**: identity is disabled for the process, every observation carries
  `resourceKey = nullopt`, `origin = Unknown`, metadata `Unavailable(IdentityDisabled)`; geometry and PPI keep
  working because they come from the device CTM. One diagnostic line records which check failed.

## 9. MuPDF version compatibility

* Compile time: `static_assert` on `FZ_VERSION_MAJOR/MINOR` (1.28); a different version fails the build of this
  one translation unit with a message pointing to this document, rather than running unverified.
* Run time: the self-test (§8) is the behavioural check.
* Upgrade procedure: rerun `phase7_identity_spike equiv` and `identity` (kept in `spikes/`), then the self-test.

## 10. Unattributed callbacks

A device callback with no matching pending frame (Type 3 glyphs, a MuPDF path not seen in 7.0) produces an
observation with `origin = Unknown`, no key, `MetaReason::NoOperatorContext`, geometry from the CTM. It is
counted, never dropped, never assigned to the nearest operator.

## 11. Failure-mode diagnostics

Per scan, `AdapterDiagnostics { operatorsWrapped, callbacks, pointerMatched, unattributed, operatorsWithoutCallback,
operatorsWithSeveralCallbacks, registryMisses, adapterFailed, selfTestResult }`, exposed to tests and to a
debug log line; no UI in 7.2. The equivalence harness (production scanner with and without the adapter) is the
regression gate for every stage.

## 12. Testability

The adapter is testable without the scanner: a minimal recording `fz_device` + adapter on in-memory PDFs (the
7.1 fixtures) checks attribution, frame balance, hook restoration and fallback; the scanner-level equivalence
test checks that `PageObjects` do not change when the adapter is attached.

## Phase 7.3 addendum

Resource metadata (`ImageDetail::Metadata`) is built on top of the verified identity keys and adds no hook: it reads image
dictionaries after the page run, outside any processor, so the adapter's propagation of MuPDF errors (including the
form-resource-push `gbot` hang characterised in `PHASE7_3_NOTES.md` section 9) is unchanged. Inline images keep no dictionary.
