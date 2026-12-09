# Phase 7.2 — Production image identity adapter: notes and completion report

Branch `phase7-image-inspection` (worktree `pdffix_phase7`), from 7.1 `5ffe483` on `main` `39ed588`.
MuPDF 1.28.7, Qt 6.8.3. Scope per `PHASE7_IMAGE_INSPECTION_PLAN.md` §0B stage 7.2 and
`PHASE7_PROCESSOR_ADAPTER_DESIGN.md`. Nothing of 7.3+ was started.

| Stage | Commit | Content |
|---|---|---|
| A | `d84ec25` | Remaining 7.1 checks: PPI controls Light/Dark × 260/300/340/400 px, 16,438 vs 16,440 reconciled, §12 marked superseded |
| B | `69315e8` | Pre-adapter production-scanner baseline + `scanner_equivalence_test` |
| C/D | `1d66e99` | `ImageIdentityAdapter`: hooks, registry, page-run mirror, self-test, version guard, Option C, `image_identity_test` |
| E | `f096dd5` | `ObjectScanner` integration: `ScanOptions::imageDetail`, observations, resources; equivalence in all modes |
| F/G | `08b252e` | Fixture identity, failure injection, stress, concurrency, performance; registry-miss fallback fix |
| H | (this commit) | Full build, CTest, notes, roadmap |

## 1. Stage A — remaining 7.1 checks

Details: `spikes/evidence/phase7_2/stageA_verification.md`, screenshots in `spikes/evidence/phase7_2/screens/`.

* **PPI controls.** `panels_test` now asserts, in Light and Dark at 260/300/340/400 px: every spin box inside the panel and
  ≥ its minimum size hint, every label at full width and left of its field, no row overlap, ≥ 7 rows, no limit signal on
  theme/width changes, and the three independent values (350 / 250 / 800) preserved. **No layout defect found; no UI code
  changed; rule semantics untouched.**
* **16,438 vs 16,440.** Exactly one row differs: `phase7_images.pdf` 64 → 66 objects. 7.1 commit `768ed81` added malformed
  dictionaries to the `broken` page and MuPDF still paints two of them. Both reports were internally consistent. The 7.2
  gate uses the current input set (63 files, 261 pages, 16,440 objects) with per-file SHA-256 recorded.
* **Superseded tables.** Plan §12 is headed "SUPERSEDED (historical numbering, do not use)" with an old→new mapping.

## 2. Architecture

```
PdfSeparationEngine::scanObjects(page, out, err)                  -> ImageDetail::None (unchanged path)
PdfSeparationEngine::scanObjects(page, ScanOptions, out, images, err)
   None     : exactly the existing scan; no observation state, no hooks, fz_run_page
   Geometry : + ImageObservation per image paint (device callbacks only), fz_run_page
   Identity : imgid::ensureCapability (once per process)
              Available -> imgid::runPageWithIdentity (hooked run processors) + attribution
              Disabled  -> Option C: Geometry output, identity Disabled + reason
```

* `core/ImageIdentityAdapter.{h,cpp}` (Qt-free) is the only code that touches `pdf_processor` operator pointers.
  `ObjectScanner` extends the existing scanner (no competing scanner); the 7.0 experimental scanner is kept in `spikes/`.
* **Hooks** (per processor, installed on attach, restored on detach): `op_Do_image`, `op_BI`, `op_Do_form`,
  `push_resources`, `drop_processor`. Each wrapper calls the processor's saved original exactly once with the original
  arguments; MuPDF errors propagate unchanged (`fz_try` / `fz_always` / `fz_rethrow`).
* **Registry**: `{processor → (AdapterState*, saved originals)}` under a mutex. The entry is copied out (POD) and the lock
  released before any original runs — no lock is held across callbacks, so nested and reentrant runs are safe.
  Entries are removed on detach (`fz_always` of the page run) and, as a safety net, in the `drop_processor` wrapper.
* **No global pending state.** All identity state (frames, pending operators, diagnostics) lives in an `AdapterState`
  owned by the scan call and reached only through the registry entry of that scan's processors. The only process-wide
  data are the registry, the capability cache, a registry-miss epoch counter and test controls.
* **Page run.** `runPageWithIdentity` mirrors MuPDF 1.28.7 `fz_run_page` for PDF pages — contents (default colour spaces,
  page transform, page transparency group with the same colour-space fallback, `StructParents`, CropBox clip), annotations
  and widgets (`pdf_update_page`, `pdf_annot_push_local_xref`, widget `/FT` + `/T` rule, page resources pushed, `StructParent`)
  — with the same per-part error policy (abort swallowed, all else rethrown, `close_device` cleared). Equivalence is proved
  by the gate (§6), not assumed.
* **Resource-stack tracking.** `pdf_processor_push_resources` links the new node *before* calling the hook, so the frame
  depth is the stack depth at hook time. A `Do` on a form announces `Form(xref)`; the page run announces `Page`; a push
  that nobody announced (pattern cell, soft-mask group, Type 3 resources) is `Unscoped`. Frames deeper than the current
  depth are trimmed on every operator and when the form's `Do` returns (fixes the 7.0 spike's trim bug after a form).
* **Attribution.** Image operators push a pending frame (image pointer, its `mask` pointer, key, xref, form path); the
  frame is popped in `fz_always`. A device callback is attributed only to the innermost pending frame and only by
  pointer equality: image → that operator; its mask in `clip_image_mask` → counted as part of the masked paint; anything
  else → *unattributed* (never "nearest operator"). Callback counts per operator (0, 1, several) are recorded.

## 3. Identity rules (implemented and tested)

| Case | Key | Notes |
|---|---|---|
| XObject resolved through the resource stack (`pdf_lookup_resource`, the interpreter's own lookup) | `x<xref>` | Distinct XObjects with identical bytes stay distinct; a reused XObject keeps one key (also across pages) |
| Same name in different resource dictionaries | different `x<xref>` | Form without `/Resources` resolves in the page's (verified: `form-inherits-Im1` → `x14`) |
| Direct (non-indirect) or unresolvable XObject | none, `ResourceUnresolved` | `unresolvedXObjects` counter |
| Inline image in a page / Do-invoked form | `i:p<page>:<n>` / `i:f<xref>:<n>` | Container + per-container ordinal: an inline image in a form used three times is **one resource, three placements** |
| Inline image in an unscoped container (pattern cell, soft mask) | none, `ResourceUnresolved` | No key that could collide across containers (`unscopedInline`) |
| Type 3 glyph images | none | Glyph procedures run on their own (unhooked) processor; nothing is fabricated |
| Unattributed callback | none, `NoOperatorContext` | Never guessed, never inferred from pixels |
| Geometry mode | none, `NotReadYet` | `formPath` `Unavailable(NotReadYet)`, status `NotRequested` |
| Option C | none, `IdentityDisabled` | Status `Disabled` + reason; `formPath` `Unavailable(IdentityDisabled)` |
| Adapter failure during a page | **all keys of the page withdrawn** | Status `Degraded`; no partially trusted identity |

`formPath` = xrefs of the Do-invoked forms enclosing the paint, outermost first (annotation appearance streams included,
because `pdf_process_annot` invokes them through `op_Do_form`).

## 4. Observations (`PageImageScan`)

Separate from `PageObjects` (which are unchanged in every mode). One `ImageObservation` per observed image paint, dense
`paintOrdinal`, `objectId` only when the scanner recorded an object (never fabricated), geometry from `ImageGeometry`
(`computePlacementGeometry`) — independent of clipped bounds; `clippedBounds` only for recorded objects.

| Disposition | Rule |
|---|---|
| `Selectable` | the scanner recorded a PageObject for this paint |
| `InsideSoftMask` | painted while a soft mask's own artwork runs |
| `Unrecorded` | scan already stopped (object limit / internal error) |
| `Degenerate` | the unclipped placement is empty |
| `InsidePatternTile` | inside a tile on the device container stack, or attributed to an unscoped container |
| `ClippedAway` | otherwise not recorded (outside the clip / crop box) |
| `StencilClipOnly` | Identity only: an image mask used as a clip (stencil with pattern/shading fill), attributed to its own operator |

* **Optional content hidden** — honest coverage: an XObject hidden by `/OC` never reaches `op_Do_image` → no observation
  (MuPDF behaviour); an image hidden by marked content reaches the operator but produces no callback → counted in
  `operatorsWithoutCallback`, no observation. Neither is reported as an image.
* **Type 3** — no image callback reaches the scanner device for the fixture's Type 3 glyph image (0 observations);
  identity would be unavailable anyway.
* **Worst-direction PPI** is computed in the observations; **preflight is unchanged** (§0B 7.5).
* `ImageResource` per distinct key, first observation: origin, xref, pixel size, bpc, colour-space name/kind
  (`absent` for stencil masks), inline filter chain `Unavailable(InlineDictionaryDiscarded)`. Every other field stays
  `Unavailable(NotReadYet)` — dictionary metadata is 7.3.

## 5. Capability self-test, version guard, Option C

* **Self-test**: an in-memory 9-object PDF built with computed xref offsets (no file I/O): page `/Im1` twice, a form whose
  own `/Im1` is another xref and whose `/X` is the page's image, an inline image after the form, and an image with an
  `/SMask`. Required: the exact attribution sequence `x4 [] · x4 [] · x9 [5] · x4 [5] · i:p0:0 [] · x6 []` (identity,
  scoped names, nested form path, inline after form = frame trimming, original operators effective, mask not a paint),
  6 pointer matches, 0 unattributed, attach = detach, registry back to its size, and the lifecycle probe (exact hook
  pointers installed, every original restored, idempotent detach, drop-while-attached cleans up, registry-miss fallback
  equals real originals).
* Runs **once per process** (cached under a mutex; 8 concurrent first users → exactly 1 run, tested), on the first
  Identity request — never at startup. Cost **0.3–0.4 ms** (cold first Identity pass incl. self-test 2.8–4.7 ms).
* **Version guard** (compile time, never fails the build):

| Category | MuPDF | Behaviour |
|---|---|---|
| Verified | 1.28.7 | hooks compiled; self-test gate; status `Verified` |
| Source-compatible, unqualified | other 1.28.x | hooks compiled; self-test gate; identity works if it passes, a one-time stderr note and `identityNote` say "not a qualified release" |
| Geometry-only fallback | any other series | hooks not compiled; capability `Disabled`; Option C always |

  **Upgrade rule:** any MuPDF upgrade must rerun `scanner_equivalence_test` (all three modes) and `image_identity_test`,
  re-check `runPageWithIdentity` against the new `fz_run_page` / `pdf_run_annot_with_usage` source, and only then move the
  `Verified` patch number.
* **Option C**: geometry and PageObjects kept, every page `Disabled` with the reason; logged once per process (not per
  image); `testing::setSelfTestForcedFailure` provides test control (tested).

## 6. Equivalence gate

`testdata/phase7_scanner_baseline.txt` was written by the **pre-adapter** scanner (`d84ec25`, scanner sources
byte-identical to `main`). `scanner_equivalence_test` compares every mode against it, field by field (SHA-256 of an explicit
serialization of every PageObject field, every polyline point, `%.9g` floats):

| Mode | Files | Pages | Objects | Result |
|---|---:|---:|---:|---|
| None | 63 | 261 | 16,440 | identical |
| Geometry | 63 | 261 | 16,440 | identical |
| Identity | 63 | 261 | 16,440 | identical; 261/261 pages `Verified`, 0 degraded, **0 unattributed callbacks** |

Plus per page in the image modes: a 12×12 `hitTestAll` grid equal to the default scan (37,584 probes per mode), every image
PageObject claimed by exactly one `Selectable` observation, no observation pointing at a non-image object, missing keys
always carry a reason. Corpus dispositions: Selectable 84, Degenerate 5, ClippedAway 2, InsidePatternTile 2,
InsideSoftMask 1, StencilClipOnly 1 (Identity). New fields are documented here (§3–4), not folded into the baseline;
golden hashes were not regenerated.

## 7. Tests

New CTest target `image_identity_test` (Qt-free, justified: adapter + scanner identity need their own failure controls);
`scanner_equivalence_test` from stage B extended. **825 checks** in `image_identity_test`, **6,076** in the equivalence test.

* version · lifecycle ×200 · self-test ×50 (identical output) · capability caching, concurrent first use, forced failure.
* Fixture identity: all **57** recorded rows of `phase7_images_expected.csv` by key and origin, 56 by PPI U/V/min/max
  (UserUnit row excluded), resource pixel sizes; reuse, identical pixels, scoped names (with form paths), inline on page,
  inline in reused form, nested forms `[47,46]`, annotation/widget appearances `[53]`/`[54]`, OC-hidden, marked-content
  hidden, pattern XObject + unkeyed inline, Type 3, stencil clip, clip/soft-mask dispositions, crop box, singular
  placements, cross-page reuse; Geometry vs Identity geometry fields bit-equal.
* Option C on the whole fixture. Failure injection (pages 0, 3, 8, 10): bookkeeping failure, registry miss, attach failure
  → `Degraded`, keys withdrawn, PageObjects unchanged; MuPDF error inside the image wrapper → MuPDF's own policy (the
  interpreter swallows the operator error), frames balanced; MuPDF error inside the page's `push_resources` → page scan
  fails exactly as `fz_run_page` would; after every case the registry is empty and the next scan equals the reference.
* Stress: 100 × open/scan/close of the 20-page fixture, identical identity output, registry empty.
* Concurrency: 6 threads × 8 full-document scans on separate engines/contexts, Geometry and Identity interleaved,
  0 mismatches vs the single-thread reference, registry empty.

**Defect found and fixed in stage F/G:** the registry-miss fallback originals were captured from the first attached
processor, assuming one static operator table. `pdf_new_run_processor` installs `op_BI`/`op_Do_image` only for devices
with image callbacks, so a probe on a bare device captured no-op defaults (a miss then dropped a paint). Fix: capture only
from page runs, give the probe a scanning-capable device, and require the fallback to equal real originals in the
self-test.

**MuPDF finding (not adapter-caused, documented, not worked around):** if an error escapes `pdf_process_contents`' resource
push *inside a form*, `pdf_run_xobject` (1.28.7) does not restore `gbot`, and `pdf_close_run_processor`
(`while (gtop) pdf_grestore`) then loops forever because `pdf_grestore` returns early on underflow. In production this is
reachable only by an allocation failure in `fz_malloc_struct`, with or without the adapter; the adapter's push wrapper
never raises an error. Form-level push failures are therefore not injected; the page-level case is.

## 8. Performance (`spikes/phase7_2_perf.cpp`, `spikes/evidence/phase7_2/perf_run{1,2}.txt`)

Single process, modes interleaved and rotated per repetition, median of a full-document pass, file cache warm.
Run 2 (15 repetitions; run 1 with 9 agrees within noise):

| Fixture | Pages | Image paints | None ms | Geometry ms | Identity ms | Geometry Δ | Identity Δ |
|---|---:|---:|---:|---:|---:|---:|---:|
| `clean.pdf` | 1 | 0 | 0.70 | 0.69 | 0.70 | noise | noise |
| `text_embedded.pdf` | 2 | 0 | 0.85 | 0.87 | 0.86 | noise | noise |
| `image_icc.pdf` | 1 | 5 | 1.77 | 1.79 | 1.80 | +1 % | +1 % |
| `phase5_barcodes.pdf` | 20 | 7 (15,405 objects) | 21.92 | 22.36 | 22.00 | noise | noise |
| `preflight_big.pdf` | 150 | 0 | 7.44 | 7.42 | 7.64 | noise | +3 % (1.3 µs/page) |
| `phase7_images.pdf` | 20 | 76 | 2.19 | 2.29 | 2.38 | +4 % | +9 % |
| `phase7_perf_images.pdf` | 100 | 5,100 | 9.94 | 12.19 | 15.36 | +23 % | +55 % |

* Worst case (synthetic, 51 images per page): **≈ 0.45 µs per image paint for Geometry, ≈ 1.1 µs for Identity**
  (+5.4 ms over 5,100 paints) — below the 7.0 spike's ≈ 2.5 µs. Ordinary documents: within run-to-run noise.
* Self-test: 0.3–0.4 ms once per process. Memory: private bytes +0.5 MB after the self-test, +1.0–1.6 MB after all
  runs (allocator retention; registry 0 entries); peak working set 11 MB.
* Fix-up, bleed, preflight, rendering and the UI all call the 3-argument `scanObjects` (= `None`) or `fz_run_page`
  directly: **no hook and no observation overhead** for them (verified by `grep`; none uses the new overload).
* Proposed acceptance targets for 7.4 (§9 of the plan: "measured, then fixed"): Identity ≤ 2 µs per image paint and
  ≤ 5 % on documents with no images; None mode unchanged. 7.3 metadata work is **not** included in these numbers.
  Not measured / not claimed: cancellation, UI responsiveness, large real-world scanned PDFs.

## 9. Exception and lifetime safety

* Functions containing `fz_try` hold only POD locals; C++ work is in `noexcept` helpers that catch everything and mark the
  state failed; no C++ exception crosses a MuPDF callback; no reliance on destructors across `longjmp`.
* No context is created or dropped by the adapter; contexts are dropped only outside any `fz_try` frame.
* Hooks are restored and registry entries removed in `fz_always` (detach is idempotent) and in the drop safety net.
* No MuPDF pointer escapes: observations and resources contain only values; pending frames hold borrowed pointers for
  the duration of one operator.
* Registry-miss handling is conservative: a process-wide epoch makes *every* Identity scan running at that moment
  `Degraded` (never trusts a page that might have lost attributions). Misses do not occur outside fault injection.

## 10. Known limitations (carried forward)

* Type 3 glyph images and images in unscoped containers have no identity by design.
* Hidden optional content is not inventoried (MuPDF does not paint it); a 7.4+ "hidden images" view would need a
  dictionary walk.
* The `UserUnit` row is observational (PPI ignores `UserUnit`, as before).
* Test controls (`imgid::testing`) are compiled into `pdffix_core`; they are inert unless called.
* `LibreXpress.exe` was running from the worktree build during stage C/D; that build was finished by building the test
  targets individually; the final stage-H build is a full build.

## 11. Verification summary

* Full build: success (§12). CTest: **17/17** (15 existing + `scanner_equivalence_test` + `image_identity_test`).
* Golden render hashes: **23/23**, `testdata/golden/render_hashes.txt` unchanged (SHA-256 `d4eeab9f…3854`, LF), not
  regenerated.
* Not modified: rendering, ICC, separations, spots, coverage, fix-up and bleed algorithms, preflight rules and
  semantics, UI. Main, other worktrees and the uncommitted barcode work in `pdffix_desktop` untouched. No merge, rebase,
  push, tag or publish.

## 12. Build and CTest log

Full build (all targets, `-j 2`, including `LibreXpress.exe`): success. CTest: **17/17 passed** (111 s), log
`spikes/evidence/phase7_2/ctest_final.log`. Earlier stage logs: `ctest_stageB.log` (16/16), `ctest_stageCD.log` (17/17).

## 13. GO / NO-GO for 7.3

**GO.** The adapter is in production behind an explicit option, equivalent to the pre-change scanner in every mode on the
full corpus, self-tested once per process with a working Option C, safe under failure injection, stress and concurrent
engines, and cheap (≈ 1 µs per image paint). 7.3 can read resource dictionaries per key (`x<xref>` → object number;
inline → the observation's operator) to fill the `NotReadYet` fields. Preconditions for 7.3: keep `ImageDetail::None` the
default for all existing callers; keep metadata reads out of `fz_try` frames with C++ locals; rerun both gates.
