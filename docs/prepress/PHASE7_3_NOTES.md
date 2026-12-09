# Phase 7.3 — Production image resource metadata: notes and completion report

Branch `phase7-image-inspection` (worktree `pdffix_phase7`), from 7.2 `944f2ba`. MuPDF 1.28.7, Qt 6.8.3, MSVC 14.44.
Nothing of 7.4 (document-wide inventory, async worker, Images dock) was started. No UI, preflight rule, threshold,
rendering, ICC/colour-management or barcode code was touched.

## 1. Architecture

```
scanObjects(page, ScanOptions{ImageDetail::Metadata}, ...)
   Identity path as in 7.2 (adapter, observations, resources with keys x<xref> / i:p<page>:<n> / i:f<form>:<n>)
   identity Verified  -> imgmeta::completeResources():  for each XObject resource, one dictionary read per document
                          (MetadataCache, keyed by object number, owned C++ data only) -> metadata = Read
   identity Disabled / Degraded (Option C) -> geometry observations kept, no resources, metadata = Unavailable
   inline resources: metadata comes from the fz_image the device already received (see section 3)
PdfSeparationEngine::describeImageObject(xref, &res, &err)   same reader, one object, no painting, never cached
```

* `core/ImageMetadataReader.{h,cpp}` (Qt-free). One `fz_try` reads the whole dictionary into POD (`RawImageDict`); all
  `std::string`/`vector` work happens after the frame. No context is dropped inside a frame; `fz_var` is not needed
  because every local touched after a throw is POD that is only written before the throwing call.
* **Reads dictionaries only.** No stream is opened, decoded or measured, so the cost is independent of image size.
  Declared `/Length` is reported as declared and is never checked against the file.
* Per-document cache, owned by the engine (`std::unique_ptr<MetadataCache>`), cleared in `closeDocumentLocked` (so on
  every load and close). Entries are plain copies; no MuPDF pointer or `pdf_obj` is ever stored. Identical pixels in
  different XObjects are different entries, as are different object numbers under the same resource name.
* Masks are read **one hop** from the base image (`kMaxMaskHops = 1`). `/SMask` or `/Mask` that refers to the image
  itself or back to the image that referred to it is reported `Malformed("circular")`, never followed. The mask's own
  `/SMask` is not read. Colour-space structure recursion is bounded at depth 4, filter chains at 16, `/Decode` at 32.

## 2. Fields and states

`Meta<T>` keeps the 7.1 states: **Known**, **ConfirmedAbsent**, **Unavailable(reason)**, **Unsupported(detail)**,
**Malformed(detail)**. They are never interchangeable: a `/Filter` of the wrong type is Malformed, not "no
compression"; a missing `/SMask` is ConfirmedAbsent; a mask size for a colour-key mask is Unavailable(NotApplicable),
not 0. An unreadable object is Unavailable(ResourceUnresolved) in every field. No object number is ever invented.

| Field | Source | Notes |
|---|---|---|
| `generation` | xref table | Known for XObjects; Unavailable(NotApplicable) inline |
| `widthPx`, `heightPx`, `bitsPerComponent` | dictionary | Malformed for non-integers, ≤ 0, bpc ∉ {1,2,4,8,16}; stencils imply bpc 1 |
| `components`, `colorSpaceDetail` | `/ColorSpace` | Device*, Cal*, Lab, ICCBased(N, Alternate), Indexed(base, hival), Separation, DeviceN; invalid ICC N, hival > 255, unresolved names, Pattern → Malformed; JPX without `/ColorSpace` → Unsupported |
| `filterChain` / `filterChainAsWritten` | `/Filter` | canonical full names / names verbatim; ConfirmedAbsent when no `/Filter`; Malformed for wrong types, > 16 entries |
| `filterParms` | `/DecodeParms` | one string per filter (whitelisted keys only); array-with-null supported; dict for a multi-filter chain, non-dict/array → Malformed |
| `encoding` | filter classes | raw / jpeg / jpx / ccitt / jbig2; Crypt and unknown filters → Unsupported (never "raw") |
| `encodedBytes` | `/Length` | declared stream length, **not** decoded size |
| `decodedBytes` | w·h·bpc·n | overflow-checked, row padded to bytes; Malformed on overflow; Unavailable if an input is unknown |
| `mask`, `maskWidthPx/HeightPx/BitsPerComponent`, `maskDetail`, `matte` | `/SMask`, `/Mask`, `/ImageMask`, `/SMaskInData` | SoftMask / ExplicitMask / ColorKey / Stencil / SoftMaskInData / ConfirmedAbsent; mask size only for mask *images*; `/Matte` present → `matte` Unsupported (not interpreted) |
| `interpolate`, `decodeArray`, `decodeValues`, `renderingIntent` | dictionary | wrong types → Malformed |

No JPEG quality is ever estimated. No ICC profile is parsed; ICC colour management is untouched (the engine still runs with
ICC disabled, and MuPDF's own failing profile load shows up only as a stderr message from MuPDF).

## 3. Compression and mask support matrix

| Case | Dictionary metadata | Decoding tested | Fixture |
|---|---|---|---|
| none, Flate, RunLength, ASCIIHex, ASCII85 and chains (3 deep) | exact order, short and full names, parms | yes (MuPDF paints them) | `phase7_images.pdf`, `phase7_metadata.pdf` |
| DCT (alone, behind ASCIIHex) | yes | yes | both |
| LZW | name table only | **not tested** (no deterministic fixture written) | — |
| JPX | filter, encoding, size; components/depth Unsupported | **no** (placeholder bytes; MuPDF reports a JPX header error) | `jpx-*` rows |
| CCITT, JBIG2 (with `/JBIG2Globals`) | filter, parms, encoding | **no** (placeholder bytes) | `ccitt-*`, `jbig2-*` rows |
| soft mask (own size), explicit mask, colour key, stencil, SMaskInData | yes | yes (except SMaskInData: JPX) | metadata fixture |
| inline images | size, bpc, components, imagemask, interpolate **from the fz_image MuPDF built**; filter chain, parms, encoded size, Decode, generation Unavailable(InlineDictionaryDiscarded / NotApplicable) | yes | `phase7_images.pdf` |

Inline filters are never guessed: the 7.2 adapter sees the decoded `fz_image`, not the dictionary.

## 4. Fixtures (provenance, commands, determinism)

* `testdata/generate_phase7_metadata.py` → `phase7_metadata.pdf` (58 pages, 63,668 bytes) and
  `phase7_metadata_expected.csv` (60 rows). Standard library only; fixed zlib level, no timestamps; two runs are
  byte-identical (checked with `cmp`). Pixel data are gradients; the 8×8 JPEG is the one already embedded in the 7.1
  generator. No external files. Expected values are written by hand in the generator from the dictionaries it emits.
  Command: `python -I testdata/generate_phase7_metadata.py [--out DIR]`.
* Both files are pinned in `phase7_fixtures.sha256` (now five entries; the `n == 3` check in `image_inspection_test` was
  changed to `n == 5` deliberately) and `.gitattributes` forces LF for the CSV.
* The new PDF is deliberately **not** in the 63-file scanner baseline (that comparison stays byte-for-byte as in 7.2);
  `scanner_equivalence_test` compares it separately, mode against mode.
* Cases: three-filter chains in abbreviations, parms array with null, DCT + Interpolate + Intent, soft mask larger than
  the image, explicit mask, colour key (RGB and gray), stencil with Decode and Interpolate, generation 2, ICCBased
  (N=1/3, junk profile), DeviceN, Decode arrays; malformed `/Filter` (non-name entry, wrong type, 17 entries), `/DecodeParms`
  of wrong shape, self- and mutually-circular masks, non-reference and direct-dictionary masks, wrong colour-key length
  and type, missing/negative/real width, missing/wrong/invalid bpc, missing and unresolvable colour spaces, ICC without N
  or with N=2, Indexed hival 300, a self-referencing Indexed base, an ICC `/Alternate` pointing at itself, bad `/Length`,
  bad `/Decode`, wrong `/Interpolate` and `/Intent` types, int32-max squared sizes, a 10-gigabyte declaration over 16
  bytes of data, `/Length` = int64 max, a form object and a non-stream dictionary (describe only).
* **Observation (not assertion):** MuPDF 1.28.7 does not paint 8 of the malformed images (e.g. JPX without colour
  space, ICC N=2, the Indexed self-reference). Those rows assert the declared metadata through `describeImageObject`;
  `painted` is `?` for them on purpose.
* Performance fixtures (generated, git-ignored): `spikes/phase7_3_perf_fixtures.py` writes a high-reuse document (5000
  paints, 4 resources), a many-distinct document (5000 paints, 5000 resources) and a 100-page document without images.

## 5. Tests and verification

* `image_metadata_test` (new CTest target 6): **2158 executed checks, 0 failures** — pure helpers, 381 field assertions
  over 60 fixture rows (all five states occur: Known 536, ConfirmedAbsent 389, Unavailable 276, Unsupported 10,
  Malformed 49), page path equals describe path, the 57 identity-CSV rows checked field by field (filter chain,
  mask kind, size), inline limits, reuse across pages (one dictionary read per XObject: 37 reads, 6 hits), identical
  pixels in distinct resources, cache cleared on load/close, no cross-document collision, 40 open/scan/close rounds, Option C
  with a forced self-test failure, three injected adapter faults, 8 threads × 4 scans racing the first self-test, 4 threads
  on one shared engine, the UserUnit regression.
* `scanner_equivalence_test`: **10565 checks, 0 failures.** The 63 files / 261 pages / 16,440 objects are identical to the
  pre-adapter baseline in None, Geometry, Identity and **Metadata** modes (each reports 37,584 hit probes; Metadata:
  261 pages verified, 0 degraded, 0 unattributed callbacks). Separately, the Phase 7.3 fixture's 58 pages are identical in
  every mode (25,056 probes). Observations never become PageObjects.
* Full CTest: **18/18** (`spikes/evidence/phase7_3/ctest_stage1.log`); `render_hashes.txt` unchanged and equal to main.

## 6. Malformed-input findings

* MuPDF's `exception stack overflow! / limit error` messages appear for cyclic colour spaces; MuPDF handles them as
  errors, the scan continues, and the reader's own recursion is bounded (depth 4) so it does not depend on that.
* **MuPDF 1.28.7 crashes (null dereference) when several threads fail a JPX header at the same time** — reproduces with
  `ImageDetail::None`, i.e. with none of the adapter or metadata code. The concurrent test therefore skips the two
  placeholder JPX pages (7 and 8) and says so in its source. Real JPX files are not affected by this test; the
  dependency risk is recorded in section 10. Single-threaded scans of those pages are fine.
* Declared `/Length` can disagree with the data (the 10-gigabyte case, 17 vs 300 bytes in the 7.1 fixture): reported
  as declared.

## 7. Performance (`spikes/evidence/phase7_3/perf_run1.txt`, 8 interleaved repetitions, median wall time)

Per-paint cost in µs of each step over the previous one (all paints of the document / its time difference):

| Fixture | paints | None→Geometry | Geometry→Identity | Identity→**Metadata** | cache hits / misses |
|---|---|---|---|---|---|
| `phase7_perf_images.pdf` (100 pages) | 5100 | 0.45 | 0.75 | **0.19** | 1980 / 20 (+100 inline) |
| high-reuse (4 resources) | 5000 | 0.43 | 0.44 | **0.07** | 396 / 4 |
| many-distinct (5000 resources) | 5000 | 0.55 | 2.10 | **2.62** | 0 / 5000 |
| `phase7_images.pdf` | 76 | 1.7 | 0.45 | 1.5 | 6 / 37 |
| `phase7_metadata.pdf` | 50 | 1.4 | 3.7 | 4.5 | 0 / 50 |
| no-image documents | 0 | no change (within noise) | | | |

* Identity budget (5 µs per image) holds in every case (the 7.2 reference was ≈ 1.1 µs on the perf fixture; this run
  0.75). The many-distinct document costs more because each paint also creates a unique image object in MuPDF
  (None alone is 1.0 ms per page there); the same row in 7.2 terms is within the budget.
* **Metadata overhead:** 0.07–0.19 µs per paint with reuse, 2.6 µs per *distinct* resource (one dictionary read plus
  string building); dominant cost in `many_distinct` (+11 % over Identity). It is paid once per resource per document.
* Memory: 5000 cached entries ≈ 10–20 MB at the process level, constant across five consecutive full scans of one engine
  (no growth), released on close (cache entries 0); 120 open/scan/close rounds oscillate between ≈ 37 and ≈ 58 MB (heap
  retention), with no monotonic growth (`leak_check.txt`). Registry entries 0 afterwards. Numbers carry run-to-run noise
  of a few percent; a second complete run gave the same picture. No customer documents were used.

## 8. UserUnit (7.2 risk C) — resolved, no defect

The 7.2 PPI assertions skipped the row because the shared test multiplies the stream matrix by the page UserUnit before
the geometry call. **MuPDF already applies UserUnit to the CTM it delivers to the device**: page 13 reports ctm
`[200 0 0 200 20 180]` for the stream matrix `[100 0 0 100 10 10]` and a 400 × 400 pt page (200 user units × 2). The
image is therefore 200 px over 200 pt, i.e. exactly **72 ppi**, which is what the generator's CSV states ("expected ppi 72
if UserUnit is honoured"). `image_metadata_test` now asserts ctm = 200, ppiU = ppiV = ppiMin = 72 for that page
independently. The 7.2 note "PPI ignores UserUnit" described only the harness; scanner PPI honours UserUnit through the CTM.
No preflight rule or calculation changed. Nothing remains to resolve before 7.5.

## 9. MuPDF form-resource-push hang (7.2 risk B)

* **Mechanism (source, `pdf-interpret.c`, `pdf-op-run.c`).** `pdf_process_contents` calls `pdf_processor_push_resources`
  *outside* its `fz_try`. `pdf_run_xobject` raises `pr->gbot` before calling it and restores `gbot` only on the success
  path. If push throws, the error propagates with `gbot` raised; the page-level cleanup then runs
  `while (pr->gtop) pdf_grestore()` in `pdf_close_run_processor`, and `pdf_grestore` returns early (without lowering
  `gtop`) while `gtop <= gbot` — an endless loop.
* **What can throw there in stock MuPDF:** the run processor's own push (`pdf_default_push_resources`, no chain) throws
  nothing; only the `fz_malloc_struct` of the stack node can fail, i.e. **out of memory**. The claim "only OOM" is
  supported for the stock processor; filter processors (`pdf-op-filter.c`, `-color.c`, `-vectorize.c`) are not used by
  the scanner.
* **Does this phase add a trigger?** No. The adapter's wrapper (`wPush`) copies bookkeeping into a `noexcept` helper and
  the only `fz_throw` calls in the adapter are the test-injected faults. The metadata reader runs after the page has been
  run, outside any processor.
* **Empirical check without the adapter** (`spikes/phase7_3_oom_probe.cpp`, `spikes/phase7_3_oom_sweep.py`): plain MuPDF,
  allocator failing allocation *N* of a page render, one child process per *N* with a 10 s timeout. Pages 0, 3, 4, 5, 9
  and 12 of `phase7_images.pdf` (the form pages included), 577 distinct failure points: **0 hangs**; in 4 runs the
  process crashed with an access violation (MuPDF itself, not adapter code), all others finished or reported an error.
  This shows the hang does not appear for a single failing allocation on these pages; it does not prove absence (the
  failing allocation would have to be exactly the node allocation in a form push). Output: `oom_sweep.txt`.
* The 7.2 failure-path tests (injected push failure) are unchanged and still run isolated. MuPDF was not patched.
  Conclusion: **a residual dependency risk under memory exhaustion only; 7.3 adds no trigger.**

## 10. Limitations and remaining risks

* LZW, JPX, CCITT and JBIG2 are dictionary-level only (no fixture decodes them); JPX components and depth stay Unsupported.
* Inline images: no filter chain, parms, encoded size or Decode (the dictionary is discarded by MuPDF before the device).
* Two threads failing a JPX header crash MuPDF 1.28.7 (also without our code); production use of concurrent scans on
  documents with broken JPX streams carries that dependency risk until MuPDF is updated or patched (needs approval).
* Declared values are not validated against the stream (`/Length`, dimensions vs. data).
* The OOM sweep covers six pages of one fixture; it is a probe, not a proof.
* Page-level and describe-level colour-space names come from different sources (loaded `fz_colorspace` vs. dictionary);
  the comparison test deliberately uses the dictionary fields only.

## 11. Reproduction

```powershell
cmake --build build --target image_metadata_test scanner_equivalence_test -j 2
ctest --test-dir build                                    # 18 targets
python -I testdata/generate_phase7_metadata.py            # regenerate (byte-identical)
python -I spikes/phase7_3_perf_fixtures.py build/perf73
build/phase7_3_perf.exe testdata build/perf73 8           # performance
python -I spikes/phase7_3_oom_sweep.py build/phase7_3_oom_probe.exe testdata/phase7_images.pdf 3 10
```
Evidence: `spikes/evidence/phase7_3/`.
