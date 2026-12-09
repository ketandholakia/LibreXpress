# Phase 7.0 Feasibility Report: Image Inspection (spikes S1, S2)

Branch `phase7-image-inspection` (worktree `D:\ketan\github\pdffix_phase7`), base `main` = `39ed588`.
MuPDF 1.28.7, Qt 6.8.3, MSVC 2022, Release, `-j 2`.
Scope: Phase 7.0 only. No production code, golden hash, renderer, ICC or spot-colour path was changed.
The only edits to tracked files are two spike targets in `CMakeLists.txt` and two lines in `.gitignore`.

Evidence files (all in `spikes/evidence/phase7/`): `identity_run.md`, `equivalence.md`, `numerics.md`, `performance.txt`,
`stress.txt`, `ctest_baseline.log`, `ctest_after.log`, `*.stderr`. The 1.4 MB 120-digit reference CSV is regenerable with
`spikes/phase7_ppi_reference.py` and is git-ignored.

---

## 1. Approved decisions D1–D6

| # | Decision | Status in 7.0 |
|---|---|---|
| D1 | Accept Option C if A and B fail | Not triggered. Option A passed every gate. |
| D2 | Worst-direction PPI after validation; no production rule change in 7.0 | Method validated (§9). Rules untouched. |
| D3 | New rules disabled by default | Applies to 7.1+. |
| D4 | Optional `image-mask-low-res` warning, off by default | Applies to 7.1+. |
| D5 | Fifth native dockable Images panel, shown in Inspect | Not started (7.0 forbids it). |
| D6 | Qt-free `image_inspection_test` | Not started. The spikes are the seed of it. |

## 2. Amended plan

`docs/prepress/PHASE7_IMAGE_INSPECTION_PLAN.md`, commit `a70430f` (original `2cb2872`). §0A records D1–D6 and the 15 amendments,
and wins over the body where they conflict. §5.5 holds the numerical method. §13 became "Decisions (resolved)".

## 3. S1 and S2 implementation summary

* **S1 – identity** (`spikes/phase7_scanner_exp.{h,cpp}`, about 1,300 lines). A copy of `core/ObjectScanner.cpp` with an
  *optional* wrapped run processor. In `Control` mode it is the production scan, unchanged. In `Wrapped` mode it patches the
  function pointers of the run processor for `Do_image`, `BI`, `Do_form` and the `q/Q/cm/gs/BMC/BDC/EMC/...` operators that
  affect scope. It keeps a *stack* of pending operators. Each `fill_image`, `fill_image_mask` and `clip_image_mask` device
  callback is attributed to the top pending operator by `fz_image*` pointer match, either to the operator's own image or to
  its `->mask`.
  Every callback is classified as recorded, dropped by the production scanner (with the drop reason), or unattributed. Each
  recorded identity carries: key, origin (XObject/Inline), resource name, container (page or form xref), form path, device
  kind, filter chain, encoding, mask kind, flags, pixel size, bpc, and the device CTM.
* **S2 – numerics** (`phase7_ppi_reference.py`, `phase7_ppi_spike.cpp`). A 120-digit Decimal reference for 4,110 matrices
  compared with the stable method, the naive double closed form from plan §5.2, and a naive float form.
* **Driver** `phase7_identity_spike.cpp`:
  * `identity`: fixture expectations, CTM check, marker-pixel orientation.
  * `equiv`: production vs experimental scanner on every `testdata/*.pdf`.
  * `perf`: timing and memory per mode.
  * `stress`: repeated scans and open/close cycles.
* **Fixtures** `testdata/generate_phase7_images.py` (stdlib only) writes `phase7_images.pdf` (20 pages, 76 expectation rows with
  analytically computed expectations) and a git-ignored 100-page performance file.

## 4. MuPDF API and source-level evidence

Read from `C:\src\mupdf` (1.28.7):

* `pdf_new_run_processor` returns a `pdf_processor` whose operator function pointers are public (`include/mupdf/pdf/interpret.h`).
  Patching them is supported by the struct layout but is not a documented extension point. It is version-pinned (§17).
* `pdf_run_xobject` calls `pdf_process_contents` *on the same run processor*. Nested forms, pattern tiles and annotation
  appearance streams therefore all pass through the patched pointers. **A chained or filter processor would be bypassed for
  nested forms. This is why Option A wraps the run processor itself.**
* The resource stack `proc->rstack` is public. `pdf_lookup_resource(ctx, rstack, XObject, name)` gives the correct object for
  form-local resource names, and `pdf_to_num` gives its xref.
* `pop_resources` must not be patched. The stack node is already popped when the hook runs, so
  `pdf_processor_pop_resources` would return the wrong reference. The spike tracks container frames lazily by resource-stack depth.
* Image CTM convention: the device receives `image_ctm = pre_scale(pre_translate(ctm,0,1),1,-1)`. The unit square's (0,0) is the
  image's top-left corner. This was verified by rendering marker images (§7).
* The inline image dictionary is discarded by MuPDF before the device sees it, so inline filter chains are **Unavailable** by construction.
* An image with `image->mask` produces `clip_image_mask(mask)` and then `fill_image`. A stencil with a pattern or shading fill
  produces `clip_image_mask` only. A soft mask painted under an image runs nested `Do` operators, which is why the pending-operator
  state is a stack.
* Type 3 glyph procedures run on a separate processor and are not attributable to the page's wrapped processor.

## 5. Selected approach: **Option A** (wrapped run processor)

Options B (`pdf_load_image` pointer map) and C (no xref identity) were **not evaluated**, as instructed. A passed every gate:

| Gate | Result |
|---|---|
| G1 Operator-to-callback association, synchronous | 82/82 recorded image objects attributed, all pointer-matched, **0 unattributed** callbacks over all fixtures |
| G2 Nested form resource resolution, including form-local names | `scoped_names`, `nested_forms`, `annotations`: all keys correct |
| G3 Production-scanner equivalence | 63 fixtures, 261 pages, 16,438 objects: **0 mismatches**, max bounds delta 0.000000 pt |
| G4 CTM exactness | 63/63 placements: max abs delta 0 against generator matrix × MuPDF page transform |
| G5 Orientation and mirroring by pixels | 12/12 marker placements correct (rotation, mirror, shear, CropBox origin, `/Rotate 90`) |
| G6 Exception and lifetime safety | broken page (corrupt Flate, missing XObject, truncated inline) with 0 wrapper errors; stress §11 flat |
| G7 Overhead | §11: about 2.5 µs per image with metadata. Indistinguishable on real fixtures. |

## 6. Scanner equivalence (`equivalence.md`)

Production `scanObjects` vs experimental Control vs experimental Wrapped, compared on object count, id, kind, bounds (0.01 pt),
fill and stroke colour, alpha, overprint, stroke width, font size, polygons, and all image metadata and PPI (1e-3).
All three agree on all 63 fixtures (`phase7_perf_images.pdf` is excluded here and covered in §11). Wrapped totals: 117 wrapped image
operators, 82 recorded image objects = 82 identities (77 XObject, 5 Inline, 0 Unknown), 9 callbacks not recorded by the scanner,
3 `clip_image_mask` uses, 1 operator with no callback (hidden marked content), 0 operators with more than one image callback
(nested soft-mask painting is attributed to the nested operator, so it does not count as a second callback of the outer one).

**Device-callback accounting (instrumented, not assumed):** one operator yields 0 callbacks (hidden OCG/marked content, a
stencil with a pattern fill gives a clip only), 1 callback (the normal case), or *several* callbacks in total: when a soft mask
is active, the soft-mask definition's nested `Do` is painted *before* the masked image (callback order is the reverse of operator order,
observed on page 16), and an image carrying a mask gives a clip then a fill.

## 7. Resource identity and placement (`identity_run.md`)

Key scheme: `x<xref>` for XObjects, `i:<container>:<ordinal>` for inline images, with the ordinal counted per container-frame invocation.
Strict rows (callbacks = 1, 59 rows) all pass: key, origin, filters, mask, pixels, per-axis PPI, worst-direction PPI.

| Case | Observed |
|---|---|
| Same image reused (`a-upright`, `a-reused-bigger`) | one key `x4`, two placements, different PPI. Reuse is countable per page. |
| Same image on pages 0, 17, 18 | key `x3` on three pages: document-scope reuse is derivable from the xref. |
| Distinct XObjects with identical pixels | keys `x19`, `x19`, `x20`: identity is the xref, not the pixels. |
| Form-local names | `Im1` resolves to `x14` / `x15` / `x14` depending on the form's own `/Resources`. Inherited resources resolve correctly. |
| Nested forms 47>46 | form path recorded. The same image is reused through 4 placements. |
| Inline images | key per container: `i:p3:0`, `i:f12:0` (repeated across form invocations, which is the intended "reusable form" semantics). |
| Annotations | stamp and widget appearance streams are attributed, with the form as container (`f53`, `f54`). |
| OCG | hidden XObject: no callback. Visible marked content: attributed. Hidden marked content: 0 callbacks. |
| Pattern tiles | callbacks are identified (`x49`, `i:?:0`) but the **production scanner drops them** (clipped-away), so no object exists. |
| Soft-mask definition | image identified and dropped by the scanner (`inside-soft-mask-definition`). |
| UserUnit 2 | MuPDF honours it: PPI matches the generator's value that includes UserUnit. |
| Non-zero CropBox origin | CTM matches. The partly-outside image is recorded and the fully-outside one dropped. |

Orientation: all 12 marker placements (upright, rot90, rot30, mirror-x, mirror-y, rot+mirror, shear, non-uniform, combined, CropBox
origin, `/Rotate 90` plain and mirrored) render the red/green/blue/yellow quadrants at the positions predicted from the
reported CTM. Placement geometry (the CTM) is kept distinct from clipped bounds (`PageObject` bounds).

## 8. Compression and mask metadata coverage

| Aspect | Result |
|---|---|
| Filter chain for XObjects | exact: none, Flate, `ASCIIHex|Flate`, `ASCII85|Flate`, RunLength, DCT, Flate+predictor |
| Encoding class | raw / flate / rld / jpeg (from `fz_image_type_name` of the compressed buffer; `Unavailable(NoCompressedBuffer)` otherwise) |
| Inline images | filters **Unavailable(InlineDictionaryDiscarded)**: explicit, never "none" |
| Masks | SoftMask, ExplicitMask, ColorKey, Stencil, None. XObject masks derived from the dictionary. Inline masks `None(derived)`, from `fz_image` fields. |
| Flags | `interpolate`, `decode`, `intent` detected |
| Colour spaces and depths | Gray, CMYK, Indexed, Lab, Separation, 1/8/16 bpc all recorded |
| Missing metadata | represented as Unavailable, **not** as confirmed absence (amendment honoured). The corrupt-Flate image is still recorded with its dictionary metadata. |

Not covered: JPX, CCITT and JBIG2 filter fixtures were not generated, so those encodings are **unverified**. They are derived from the
same `fz_compressed_image` path and expected to map, but no claim is made.

## 9. Numerical reference calculations (`numerics.md`)

Reference: 120-digit Decimal singular values of `J = [[a/w, c/h], [b/w, d/h]]` (points per pixel), 4,110 cases covering uniform,
non-uniform, rotation, reflection, shear, combined, exact singular, near-singular (including linearly dependent columns), random,
random near-singular, magnitude extremes, and invalid (non-finite, w/h ≤ 0).

| Method | worst rel. error ppiMin | worst rel. error ppiMax | class correct |
|---|---:|---:|---:|
| **Stable (selected)** | **4.3e-16** | 4.4e-16 | **4110/4110** |
| Naive double (plan §5.2 closed form) | 4.9e-9 | inf | 3890/4110 |
| Naive float | 9.9e-7 | inf | 3282/4110 |

**Selected method:** double throughout. `σ1 = hypot(E,H) + hypot(F,G)` (with `E,F,G,H` the Frobenius decomposition of J).
`σ2 = |det| / σ1` with the determinant computed from the *exact float inputs* by an FMA difference-of-products, divided
by `w·h`. There is an orthogonal fast path (column dot product ≤ 1e-15 relative) in which singular values are the column norms,
so `ppiMin == min(ppiU, ppiV)` bit-for-bit as production rules compute today. `ppiMin = 72/σ1`, `ppiMax = 72/σ2`.
Classes by σ2/σ1: Collapsed < 1e-9, NearSingular < 1e-4, else Normal; Invalid for non-finite values or w/h ≤ 0.
`axisRatio` (ratio of PPI along the axes) is distinct from `distortionRatio` (σ1/σ2). The naive closed form loses the small
singular value to cancellation, which is the failure the plan's amendments warned about.

On the real fixture CTMs, stable ppiMin matches the generator reference within 1.4e-8 (single-precision CTM inputs).

**Why D2 matters (current rule vs worst direction), from `identity_run.md`:**
shear: per-axis min 2.22 vs worst-direction **1.95** (production overstates by 14%). Combined: 2.4 vs 2.39. A rotation or
non-uniform scale gives equal values, as expected. Production uses `min(imagePpiX, imagePpiY)` (`core/Preflight.cpp:252`).

## 10. Edge-case results

| Case | Result |
|---|---|
| Near-singular / collapsed / zero matrix / one zero column | classified correctly in numerics (6/6 and 42/42 near-singular). On the page, **the production scanner drops 4 of 6** (empty clipped bounds), so these never reach an inventory unless 7.1 records them. |
| Invalid dimensions, NaN, Inf | Invalid class, no crash, no output value |
| Missing XObject name, corrupt Flate data, truncated inline image | MuPDF warns on stderr, scan completes, 0 wrapper errors, corrupt image still recorded |
| Hidden OCG content | 0 callbacks, nothing recorded |
| Type 3 glyph images | **0 device callbacks, nothing attributable** (separate processor) |
| Stencil with pattern fill | clip callback only. Attributed via `clip_image_mask` use, not recorded by the production scanner |

## 11. Performance (`performance.txt`, `stress.txt`)

Process-per-mode, 7 repetitions, median ms. "Open" is open only. All timings are wall-clock on the development machine, one run each.

| Fixture | Pages | Images | production engine | exp Control | Wrapped (no meta) | Wrapped (meta) |
|---|---:|---:|---:|---:|---:|---:|
| `phase7_perf_images.pdf` | 100 | 5,100 | 7.3 ms | 7.5 ms | 14.4 ms | 20.3 ms |
| `preflight_big.pdf` | 150 | 0 | 4.1 ms | 4.2 ms | 4.4 ms | 4.3 ms |
| `phase5_barcodes.pdf` | 20 | 7 (15,405 objects) | 26.4 ms | 26.5 ms | 26.6 ms | 26.6 ms |
| `phase7_images.pdf` | 20 | 63 | 0.7 ms | 0.7 ms | 0.9 ms | 0.9 ms |
| `image_icc.pdf` | 1 | 5 | ~0 ms | ~0 ms | ~0 ms | ~0 ms |

The worst case is the synthetic image-dense file: **+12.8 ms over 5,100 images (about 2.5 µs per image) with full metadata**,
about 1.4 µs for the wrapper alone. Working-set peak is the same within 0.2 MB in every mode (7.0 vs 7.1 MB on the dense file).
Image pixel data is never decoded, because only `fz_image` metadata is read.
**Stress:** 300 full-document wrapped scans (20 pages) and 100 (100 pages), plus 50 open/scan/close cycles each: working set
7.3 → 7.5 MB and 7.0 → 7.9 MB, flat after warm-up, 0 failures, 0 wrapper errors.

**Not measured and not claimed:** cancellation. No cancellation hook exists in the spike. Background scheduling and responsiveness are
untested, and a real-world large scanned-image PDF (hundreds of MB) is not in the repository.

## 12. Fixture inventory

`testdata/phase7_images.pdf`: 20 pages, 76 expectation rows in `phase7_images_expected.csv`:
0 basic (reuse, gray, CMYK) · 1 markers_ctm (9 matrices) · 2 singular (6) · 3 inline (page and form) · 4 scoped_names ·
5 identical_pixels · 6 filters (7) · 7 masks_cs (12) · 8 nested_forms · 9 pattern · 10 annotations · 11 ocg · 12 type3 ·
13 userunit · 14 cropbox_origin · 15 rotate90 · 16 clip_softmask · 17/18 reuse_a/b (cross-page reuse) · 19 broken.
`phase7_perf_images.pdf` (100 pages × 51 placements, git-ignored, regenerated by the script).
Rows with `callbacks = ?` are observational: they record what MuPDF does rather than assert it.

## 13. Existing PPI-control bug investigation

**Finding: confirmed.** In `app/MainWindow.cpp:896–907` the Preflight panel's `limitsChanged` handler fires for *any* panel limit
(TAC, line width, bleed, RGB flag, and PPI). It then writes the panel's single `minImagePpi` into **both**
`minColorImagePpi` and `minGrayImagePpi` (lines 902–904) and the legacy `minImagePpi`.
`minBitmapImagePpi` is not written, and the panel is populated from the colour value only (line 1756).
Consequences:

1. A profile with independent limits (for example colour 300, gray 200, 1-bit 600; the profile loader accepts and saves them:
   `PreflightProfile.cpp:341–343`) is **silently flattened**: editing, say, the TAC limit in the panel rewrites the gray limit to the colour value.
2. The Limits dialog (lines 2081–2139) exposes all three separately, so the two UI paths disagree about what a limit is.
3. The rule engine (`Preflight.cpp:256–257`) already uses three thresholds, so the data model is correct and only the UI path is lossy.

I have **not changed it** (7.0 forbids production changes). Recommended 7.1 fix, to avoid overwriting independent thresholds: make the
panel write only the field the user actually edited (dirty-field tracking, or one signal per spinner); display the colour value only
as a summary when the three differ (for example a "mixed" state), and never write back an untouched control. Optionally expose the three
spinners. A regression test belongs in the Qt-free profile layer or `ui_smoke_test`. 7.0 adds no UI.

## 14. Automated test results

| Suite | Result |
|---|---|
| Baseline CTest (clean worktree, before any spike target), `ctest_baseline.log` | **14/14 passed** |
| CTest after adding spike targets and fixtures, `ctest_after.log` | **14/14 passed** |
| Spike checks | `phase7_ppi_spike` exit 0 (0 class mismatches); `phase7_identity_spike identity`: 0 hard failures; `equiv`: exit 0 |

The two spike executables are build targets, not CTest targets. Folding them into the Qt-free `image_inspection_test` is 7.1 work (D6).

## 15. Golden rendering regression

`render_golden_test` passed in both runs. `testdata/golden/render_hashes.txt` is byte-identical to `main` (git shows no change).
It holds **23 hashes**, none regenerated. `core/`, `app/` and `testdata/golden/` have no diff. The renderer, ICC and spot processing are untouched.

## 16. Unsupported cases and known limitations

1. Inline images have no filter chain (the dictionary is gone). Only fields derived from `fz_image` are available.
2. Type 3 glyph images are neither seen nor attributable.
3. Pattern-tile images, soft-mask-definition images and fully clipped images are identified, but the production scanner drops them, so they are
   absent from `PageObjects`. An inventory that must show them needs a scanner change in 7.1 (a separate "seen but not recorded" list).
   Collapsed or zero-matrix placements are in the same position.
4. Stencils with pattern or shading fill have no `fill_image_mask` callback, only a clip.
5. JPX, CCITT and JBIG2 filters were not fixture-tested.
6. A soft mask causes extra callbacks per operator: attribution handles it (pending-operator *stack*), but exotic nesting beyond the fixtures (soft mask inside a pattern inside a form) is untested.
7. Cancellation and large-file behaviour: not implemented, not measured.
8. Incomplete-document reuse counts (only scanned pages) must be labelled "partial" in the UI. The data model supports it, since keys are document-global.
9. `phase7_scanner_exp.cpp` is a copy of the production scanner, intentionally. 7.1 must fold the wrapper into `ObjectScanner.cpp` rather than keep two copies.

## 17. Updated implementation risks

| Risk | Level | Mitigation |
|---|---|---|
| Patching `pdf_processor` pointers is not a documented extension point | **Medium** | Isolate in one translation unit. Add a startup self-test that scans a built-in mini PDF and asserts identity attribution. On failure fall back to Option C (no xref identity, bounds/PPI only). MuPDF is pinned to 1.28.7, and any bump re-runs the spike. |
| Wrapper fires on an operator MuPDF reorders in a future release | Low–Med | The equivalence harness in this report is the regression test. Keep it. |
| Two scanners diverge | Medium | Single implementation in 7.1, the spike driver compares against the retired copy during review. |
| Panel PPI bug re-introduced | Low | Dirty-field writes and test (§13). |
| Metadata cost on very large image counts | Low | 2.5 µs per image. Measure on a real large file in 7.1 before enabling by default. |
| Dropped-by-scanner objects missing from inventory | Medium | Explicit "seen but not recorded" category, agreed with the reviewer before 7.1 starts. |
| Cancellation unproven | Medium | Must be implemented and tested in 7.1. Not asserted here. |

## 18. Recommendation for Phase 7.1: **GO**, with conditions

Option A is feasible and exact on every measurement taken. Equivalence is perfect on 63 fixtures, attribution is complete,
numerics are validated to machine precision, overhead is small, and the regression suite is untouched.

Conditions for the 7.1 plan, for review before any production work:

1. Approve Option A with the Option C fallback and the startup self-test (§17).
2. Decide how "seen but not recorded" images (pattern tiles, soft-mask definitions, clipped) are surfaced (§16.3).
3. Fix the panel PPI flattening (§13) as part of 7.1, with a test.
4. Accept that inline-image filters, and JPX/CCITT/JBIG2 encodings, are reported as Unavailable or unverified.
5. Cancellation to be implemented and verified in 7.1, not assumed.

**Stopped after Phase 7.0.** No production implementation has begun.
