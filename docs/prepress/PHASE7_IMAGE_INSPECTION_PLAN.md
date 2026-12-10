# Phase 7 — Production image inspection and effective resolution (PLAN, for review)

Status: **approved with amendments (2026-12-09). Phase 7.0 (feasibility) is complete and approved;
Phase 7.1 (foundation) is implemented — see `PHASE7_1_NOTES.md`. Nothing beyond 7.1 is authorized.**
Branch `phase7-image-inspection`, created from the stable baseline `main` = `39ed588`; original plan
commit `2cb2872`. Where §0A or §0B conflicts with a later section, **§0A/§0B win**; the stage table in
§12 is superseded by the roadmap in §0B.

This plan follows the conventions of `docs/ui-modernization/` (one notes file per phase,
verified facts kept apart from assumptions, every stage gated on the full CTest suite and the
23 rendering golden hashes).

> **Phase numbering.** "Phase 7" follows the post-modernization prepress roadmap (Phase 7 image
> inspection, Phase 8 barcode inspection, …). An older untracked planning file
> (`DEVELOPMENT_PLAN.md` in the `pdffix_desktop` worktree, not in Git) numbers its phases
> differently ("Phase 5 – v0.13: Images and barcodes"); the branch name
> `phase5-images-barcodes` comes from that older scheme. They describe overlapping scope, not
> the same phase number.

---

## 0. Baseline this plan starts from

| Item | Verified value |
|---|---|
| Stable `main` | `39ed588` (fast-forwarded from `2780378`; the only difference was `DEVSETUP.md` + `INTEGRATION_REPORT.md`) |
| CTest targets | 14 (list in `docs/DEVELOPER_UI_ARCHITECTURE.md`) |
| Golden hashes | 23, file SHA pinned in `render_golden_test.cpp` |
| MuPDF | 1.28.7 at `C:\src\mupdf` (headers checked for every API named in §3) |
| C++ standard | C++17 (`CMAKE_CXX_STANDARD 17`) |

No full rebuild was run for this plan: the promotion was documentation-only, and the plan adds
documentation only.


---

## 0A. Approved decisions and required amendments (normative)

### Approved decisions

| Id | Decision | Approved | Conditions |
|---|---|---|---|
| D1 | Accept Option C if A and B both fail | **Yes** | Unavailable identity capabilities must be documented explicitly |
| D2 | Low-res rules use worst-direction PPI | **Yes** | Only after numerical correctness, scanner equivalence and regression impact are validated; **no production rule is changed in the 7.0 spike** |
| D3 | New rules enabled in built-in profiles | **No** | New rules stay disabled by default |
| D4 | `image-mask-low-res` optional warning | **Yes** | Disabled by default |
| D5 | Fifth native dockable Images panel, shown in Inspect | **Yes** | — |
| D6 | Dedicated Qt-free `image_inspection_test` CTest target | **Yes** | — |

### Amendments

1. **Singular and near-singular transforms.** Includes two *non-zero but linearly dependent*
   columns (`U ∥ V`). Classified, never silently averaged (§5.5).
2. **Double precision.** All placement geometry is computed in `double` from the `float`
   matrix (the conversion is exact). No `float` intermediate, no `S² − 4D²` closed form (§5.5).
3. **Two different ratios, never conflated.**
   `axisRatio = max(ppiU, ppiV) / min(ppiU, ppiV)` (ratio of image-axis densities) versus
   `distortionRatio = σ₁ / σ₂` (principal, from singular values). They are equal for
   orthogonal placements and differ for sheared ones. Both stored; UI/rules say which one.
4. **Explicit Unknown/Unavailable states.** `ImageOrigin ∈ {XObject, Inline, Unknown}`;
   `MaskKind ∈ {None, Stencil, ExplicitMask, ColorKey, SoftMask, SoftMaskInData, Unknown}`.
   Every metadata field is `Known value | Unavailable(reason)`. Reasons are an enum
   (`NotInFile`, `InlineDictionaryDiscarded`, `ResourceUnresolved`, `DecoderDeferred`,
   `ParseError`, `NotApplicable`).
5. **Missing metadata ≠ confirmed absence.** `MaskKind::None` is only stored when the
   image dictionary was actually read and has no mask entries. If the dictionary could not be
   read the value is `Unknown`, and the UI prints "Unknown", not "None".
6. **Three reuse counts** per resource, always shown with their scope:
   `placementsOnCurrentPage`, `placementsInDocument`, and `placementsInDocumentIsComplete`
   (false whenever any page is in `incompletePages`, was cancelled, or was not scanned). A
   document total from an incomplete inventory is labelled "at least N".
7. **Generation validation.** Every inventory/scan job carries a `DocumentGeneration` token
   (monotonic counter owned by `MainWindow`, bumped on open, close, reload, replace and
   before/after-preview document swaps). A result whose token differs from the current one is
   discarded and never applied to the UI.
8. **No stale MuPDF references.** Inventory results are plain data (no `fz_image*`,
   `pdf_obj*`, `fz_page*` escapes the scan). Anything holding a MuPDF reference during a scan
   (kept images, resource dictionaries) is dropped inside the same job before the engine mutex
   is released. A job must not touch the engine after its generation is superseded; the engine
   mutex plus a cancel flag ensure close/replace waits for or cancels an in-flight job.
9. **Profile compatibility.** Existing profile files (`minImagePpi`, `minColorImagePpi`,
   `minGrayImagePpi`, `minBitmapImagePpi`) load and save exactly as before. Phase 7 *investigates*
   (7.0 report item 13) exposing separate colour / gray / 1-bit limits in the Preflight panel.
10. **No silent overwrite of independent thresholds.** A single-value control must never
    rewrite limits the user configured separately. If the single control stays, it changes only
    limits equal to its previous value, or it is replaced by three controls; chosen in 7.5.
    *(Resolved in 7.1: replaced by three controls, commit `fc3c425`.)*
11. **Extra fixtures** (§8 additions): page `/UserUnit`; non-zero CropBox origin; near-singular
    transforms; locally scoped resource names (same name, different XObject in page vs. form);
    distinct XObjects with identical pixels; repeated inline images inside reusable forms.
12. **Identity validated** inside nested forms, annotation appearances, tiling patterns, Type 3
    glyph procedures, and optional-content layers (visible and hidden).
13. **The full placement CTM is validated independently** — including orientation and
    mirroring — by rendering marker-coloured corner pixels and checking where each marker
    lands against the geometry predicted from the CTM, not by trusting the CTM's sign.
14. **Placement geometry ≠ clipped visible bounds.** The placement parallelogram (from the CTM)
    and the scanner's clipped AABB (`PageObject::x0..y1`) are separate fields and are never
    substituted for one another. PPI uses placement geometry only.
15. **23/23 golden hashes preserved**, as before.

### §5.5 Numerical method (amended; supersedes the closed form in §5.2)

All in `double`. Pixel→page Jacobian `J = [[p, q], [r, s]] = [[a/w, c/h], [b/w, d/h]]`.

- Column norms `|U| = hypot(a,b)`, `|V| = hypot(c,d)` give `ppiU`, `ppiV` (unchanged semantics).
- Singular values by the **stable form**:
  `E=(p+s)/2, F=(p−s)/2, G=(r+q)/2, H=(r−q)/2, Q=hypot(E,H), R=hypot(F,G)`;
  `σ₁ = Q + R` (no cancellation);
  `σ₂ = |det J| / σ₁` with `det J = p·s − q·r` evaluated with an FMA-based
  difference-of-products (`std::fma`) so near-singular `σ₂` keeps its relative accuracy.
  (`Q − R` is **not** used: it cancels.)
- `ppiMin = 72 / σ₁` (worst direction), `ppiMax = 72 / σ₂`.
- Classification: `Invalid` (non-finite entry, `w`/`h` ≤ 0, or any column with `|·| = 0` and
  area 0), `Collapsed` (`σ₂/σ₁ < 1e-9`: columns linearly dependent, image placed onto a
  line — `ppiMin` is still valid, `ppiMax`/`distortionRatio` are reported as infinite/Unavailable,
  placement has zero area), `NearSingular` (`σ₂/σ₁ < 1e-4`), `Normal`. Collapsed and Invalid
  placements are listed but never raise low-resolution findings (they paint nothing visible).
- Orthogonal fast path: when `|U·V| ≤ 1e-12·|U||V|`, `σ₁ = max(|U|/w, |V|/h)` and `σ₂ = min(|U|/w, |V|/h)` are taken from the
  column norms directly so `ppiMin = min(ppiU, ppiV)` reproduces today's values bit-for-bit
  at threshold boundaries.
- Orientation/mirroring: `det(CTM)` sign in the scanner's y-down page space. Convention
  (confirmed by 7.0 evidence): an unmirrored image has `det > 0` in the device CTM that reaches
  `fill_image`, and the image's pixel (0,0) corner maps to `ctm·(0,0)` (MuPDF flips the PDF
  matrix before calling the device; see the 7.0 report).

**Sections superseded in part:** §5.2 formulas for `σ±`; §4 `MaskKind`/`ImageOrigin`
(extended by amendment 4); §4 `Maybe<>` (becomes the three-state `Known/Unavailable(reason)`);
§7 low-res messages (use worst-direction PPI only once D2's validation passes).

### Phase 7.0 scope (authorized)

Standalone experimental spikes S1 and S2, a numerical spike, scanner-equivalence and performance
measurements, evidence under `spikes/evidence/phase7/`. **Not authorized yet:** production
scanner/inventory changes, preflight rule changes, the Images panel, packaging changes.
7.1 starts only after the 7.0 feasibility report is reviewed.

---

## 0B. Post-7.0 decisions and roadmap (normative; added in Phase 7.1)

### Decisions recorded at the 7.0 review

| Id | Decision |
|---|---|
| R1 | **Option A approved**, with a bounded capability self-test and a fail-safe **Option C** fallback (`PHASE7_PROCESSOR_ADAPTER_DESIGN.md` §8). |
| R2 | **Image observations are distinct from selectable `PageObject`s.** An observation may have no PageObject id (clipped-away, pattern tile, soft-mask definition, stencil clip, degenerate); ids are never fabricated. |
| R3 | The existing **PPI-control flattening defect** is fixed in its own focused commit (7.1). |
| R4 | **Accepted limitations:** inline-image filter chains are Unavailable; JPX, CCITT and JBIG2 are untested. |
| R5 | **Cancellation** is designed, implemented and verified before any document-wide inventory is production-ready. |

D1–D6 and the 15 amendments of §0A remain valid.

### Data-model changes to §4 (implemented in 7.1, `core/ImageInspection.h`)

* `Maybe<T>` → `Meta<T>` with five states: **Known, ConfirmedAbsent, Unavailable, Unsupported, Malformed**, plus
  an explicit reason. "No mask" is `ConfirmedAbsent`, only after the dictionary was read.
* Four concepts: `ImageResource`, `ImagePlacement` (geometry only), **`ImageObservation`** (one observed paint:
  placement + optional identity + disposition + *optional* `objectId`), `ImageInventory` (with per-page
  `PageScanState` and `InventoryStatus`; `isComplete()` only when every requested page was scanned).
* Keys: `x<xref>`; inline `i:<container>:<ordinal>` with container `p<page>`, `f<formXref>` or `?`
  (replaces `inline:p3:n2`). Unknown identity = no key.
* Geometry in `double` (`core/ImageGeometry.h`), orthogonal tolerance 1e-15 (7.0 evidence; tighter than the
  1e-12 first proposed in §5.5). A zero-length image axis is `Invalid` (no resolution of any kind);
  `Collapsed` reports `ppiMin` only.

### Roadmap (supersedes §12; every stage: separate reviewable commits, full CTest, 23/23 golden hashes)

| Stage | Content | Status |
|---|---|---|
| 7.0 | Feasibility spikes S1/S2, numerics, equivalence, performance | **done** (`99b09ee`) |
| 7.1 | Fixture infrastructure; image model; stable geometry; `image_inspection_test`; cancellation foundation; PPI-control fix; adapter design | **done** (`5ffe483`; `PHASE7_1_NOTES.md`) |
| 7.2 | Production processor adapter (`ImageIdentityAdapter`) per the design document: hooks, registry, self-test, Option C fallback; scanner `ScanOptions::imageDetail`; observations for recorded and unrecorded paints; equivalence gate (PageObjects byte-identical with the adapter attached) | **done** (`d84ec25`…`08b252e` + notes; `PHASE7_2_NOTES.md`; GO for 7.3) |
| 7.3 | Resource metadata from dictionaries (filters, encoding, masks, flags, sizes) with `Meta` states; malformed-input handling; per-page observation list | **done** (`ImageDetail::Metadata`, `core/ImageMetadataReader`, `PHASE7_3_NOTES.md`; UserUnit resolved; MuPDF hang risk characterised; 7.4 not started) |
| 7.4 | Document-wide inventory job on `runPagedJob` + `DocumentGeneration` + engine mutex per page; cancellation integrated and **measured** (latency on `preflight_big.pdf` and the image-dense fixture); stale-result rejection; close/replace during a scan; **JPX concurrency gate solved first** (verified root cause: process-global OpenJPEG/HarfBuzz allocator shims guarded by locks that `fz_new_context(NULL, …)` does not share; containment = process-wide shared `fz_locks_context` via `pdffix::newMupdfContext`, MuPDF unmodified; the 7.3 JPX page exclusion removed) | **done** (`core/ImageInventory`, `core/MupdfContext`, `image_inventory_test` #19, `app/ImageInventoryController`; `PHASE7_4_NOTES.md`; 19/19 CTest; GO for 7.5) |
| 7.5 | Preflight: worst-direction PPI (D2) implemented behind the default-off `preflight_testing::setWorstDirectionPpi` seam — **APPROVED 2026-12-10 and ACTIVE in production** (owner sign-off; `finding_difference_report.md` matches the approved outcomes; `baseline_after.csv` verifies exactly those rows changed); optional rules `image-nonuniform-scale`/`image-16bit`/`image-mask-low-res` implemented, seeded disabled (D3/D4); five-state metadata truth tables; scan-mode selection (None/Geometry/Metadata per active rules) | **implemented and ACTIVATED** (`image_preflight_test` #20, 90 checks; `PHASE7_5_NOTES.md`)  |
| 7.6 | Images panel + fifth dock + action + workspace presets (D5): `ImagesInventoryModel`/`ImagesProxyModel`/`ImagesPanel`, `dockImages` (`panels.images`, Ctrl+Shift+5), Inspect preset includes Images tabified with Objects/Preflight, stateV3-compatible (no schema bump), lifecycle through the 7.4 controller | **implemented** (`images_panel_test` #21, 57 checks; `PHASE7_6_NOTES.md`; screenshots `testdata/ui_baseline/phase7_6/`) |
| 7.7 | `MainWindow` wiring: `PlacementLocator` identity contract, panel ↔ canvas sync, cross-page & resource-reuse navigation, 4-corner placement-parallelogram highlight, reveal/zoom (`1%–6400%`), Before/After & Live Preview inventory routing with bounded cache, Light/Dark evidence | **implemented** (`phase7_7_integration_test` #22, 57 checks; `PHASE7_7_NOTES.md`; screenshots `testdata/ui_baseline/phase7_7/`) |
| 7.8 | Notes, guides, QA checklist, final report | **implemented** (`phase7_8_acceptance_test` #23, 30 checks; `PHASE7_8_NOTES.md`, `PHASE7_NOTES.md`, `PHASE7_ACCEPTANCE_REPORT.md`, `PHASE7_INTEGRATION_PLAN.md`; clean-checkout 23/23 CTest; screenshots `testdata/ui_baseline/phase7_8/`) |

Dependency notes: 7.2 needs the 7.1 model and fixtures; 7.4 needs 7.2/7.3 and the 7.1 cancellation
primitives; the UI stages (7.6/7.7) consume only plain inventory data and never a MuPDF object.

---

## 1. Source-code audit: what already exists

Image support is **already present in the core** — Phase 7 extends it; it does not start
from zero.

### 1.1 Core (`core/`, Qt-free)

| Location | What it does today |
|---|---|
| `ObjectScanner.cpp` (`cbFillImage`, `cbFillImageMask`) | An `fz_device` sees every painted image during `fz_run_page`. Each becomes a `PageObject` of kind `Image` or `ImageMask`. |
| `ObjectScanner.cpp` (`fetchImageInfo`) | Records pixel `w × h`, `bpc`, colour-space type/name, ICC flag, Indexed flag and **effective PPI per image axis**: `ppiX = 72·w / hypot(a,b)`, `ppiY = 72·h / hypot(c,d)` from the placement CTM. |
| `ObjectScanner.cpp` (`cbBeginMask`/`cbEndMask`) | Artwork inside a soft-mask *definition* is skipped (`maskDepth`), and the mask then acts as a bounding-box clip. |
| `ObjectScanner.cpp` (`commit`) | Bounds are the **axis-aligned box of the transformed unit square, intersected with the clip box**. Objects fully clipped away are dropped. Scan stops at `kMaxObjects = 250000` (`truncated`). |
| `ObjectModel.h` (`PageObject`) | Image fields: `imageColorspace`, `imageWidthPx`, `imageHeightPx`, `imagePpiX`, `imagePpiY`, `imageBitsPerComponent`, `imageColorSpaceKind`, `imageIccBased`, `imageIndexed`; plus `alpha`, `overprint`, clipped AABB. |
| `ObjectModel.cpp` (`describeObject`) | Text summary, e.g. `Image DeviceRGB 1200x800 px, 300 ppi` using `min(ppiX, ppiY)`. |
| `Preflight.cpp` | Rules `low-res-image` (colour), `low-res-image-gray`, `low-res-image-bitmap` (1 bpc), `rgb-image`, `image-colorspace` (Indexed / ICC RGB / ICC Lab). Uses `min(ppiX, ppiY)`. A Separation/DeviceN image disables raster-based ink attribution (`imageSpotSpace`). |
| `Preflight.cpp` (safe margin) | Treats an image with aspect > 2.5 as a probable barcode for the safe-zone check. |
| `Preflight.h` / `PreflightProfile.cpp` | Limits `minImagePpi` (legacy), `minColorImagePpi`, `minGrayImagePpi`, `minBitmapImagePpi`; profile JSON round-trips all four; built-in profiles set them (Label flexo / Offset bitmap = 600). |
| `Preflight.h` (`preflightDocument`) | Whole-document run with a cancel flag and a progress callback — the pattern to reuse for a document-wide image inventory. |
| `Bleed.cpp` | Handles a single background image for bleed generation (fixture `bleed_fix_single_bg_image.pdf`). Not affected by Phase 7. |

### 1.2 App (`app/`)

| Location | What it does today |
|---|---|
| `MainWindow.cpp` | Scans the current page in a `QtConcurrent` job alongside rendering; owns `objects_`, selection and overlays. Wireframe view **skips** images. |
| `ObjectsPanel` | Shows hover/selection text from `describeObject` — the only place image metadata is visible today. No image list. |
| `PreflightPanel` | One "min image PPI" spin box. **Observation (pre-existing, not a Phase 7 change):** `MainWindow.cpp:902–904` copies it into the colour, gray and legacy limits but **not** `minBitmapImagePpi`; the full limits dialog (`MainWindow.cpp:2081–2139`) sets all three separately. |
| `PageView` | Overlays and `Outline { QPainterPath, QColor }` are drawn above the raster, never baked into it — highlighting a parallelogram needs no rendering change. |
| `OverlayColors.h` | `kSelectionOutline`, `kSelectionFill`, `kHoverOutline` — reuse, do not add theme-dependent colours. |

### 1.3 Tests

- `core_test` covers image **rules** with synthetic `PageObject`s (Indexed, 1-bit, gray PPI
  thresholds) and loads `image_icc.pdf` / `image_indexed_icc.pdf` for colour-space capture.
- **Gap:** no test checks effective PPI against a real PDF with rotation, non-uniform scale,
  shear, mirroring, form nesting or reuse.

### 1.4 Parallel barcode work

`spikes/phase5_barcode_spike.cpp` renders pages and decodes with ZXing; it does not use the
object scanner. Phase 7 does not depend on it. Phase 8 (barcodes) will reuse the Phase 7
placement geometry for its "not scaled asymmetrically" check.

The `pdffix_desktop` worktree holds **uncommitted** edits to the spike, its fixture generator,
`phase5_barcodes.pdf`/`_placement.csv`, and untracked evidence (`spikes/evidence/phase5/`,
`spikes/phase5_options.py`, `spikes/phase5_table.py`). They are newer than the integrated
`c6b3765` and are left untouched; Phase 7 does not need them.

### 1.5 Capability inventory (summary)

| Capability asked for | Today | Phase 7 |
|---|---|---|
| Detect XObject and inline images | Yes, both reach `fill_image`, but **not distinguished** | Distinguish |
| Image object vs. image instance | No — every paint is an independent `PageObject` | Add resource identity + instance id |
| Pixel dimensions | Yes | Keep |
| Placed dimensions | Only the clipped AABB | Parallelogram edges, area, corners |
| Effective PPI per axis | Yes (column-norm method, correct for rotation and non-uniform scale) | Keep, add worst-direction PPI for shear |
| Rotation, mirroring, skew, anisotropy | No | Add |
| Colour space, bpc | Yes | Add component count, ICC description, Indexed base |
| Compression / filter chain | No | Add |
| Stencil masks | Yes (`ImageMask`) | Keep |
| `/Mask`, colour-key, `/SMask` | No | Add |
| Reuse across pages | No | Add (document inventory) |
| Stable instance id | No (`PageObject::id` is a per-scan index) | Add |
| Selection + page highlight | AABB selection via Objects | Image list → page + parallelogram highlight |
| Preflight low-res | Yes (3 rules) | Keep codes, richer messages, optional new rules |

---

## 2. Scope

**In scope:** read-only inspection of raster images in PDF page content (including Form
XObjects, and annotation appearances as far as `fz_run_page` already runs them), a
document-wide image inventory, effective-resolution geometry, metadata as declared in the PDF,
an Images panel, page highlighting, and preflight integration.

**Out of scope for Phase 7:** any image modification (resampling, colour conversion,
recompression, mask removal); JPEG quality estimation; upsampling/"fake resolution" detection;
OPI replacement; PDF/X conformance rules (Phase 11); barcodes (Phase 8); ICC-aware display
(Phase 9).

**Rendering is not touched.** The scanner is not part of the raster path; Phase 7 must not
change `PdfSeparationEngine` rendering, `PlateCompositor`, ICC, overprint or Before/After.
23/23 golden hashes must stay unchanged at every stage.

---

## 3. MuPDF API feasibility (1.28.7, headers verified)

| Need | API (present in `C:\src\mupdf\include`) | Confidence |
|---|---|---|
| Pixel size, bpc, stencil flag, interpolate, decode array, colour key | `fz_image` fields `w`, `h`, `bpc`, `imagemask`, `interpolate`, `use_decode`/`decode`, `use_colorkey`/`colorkey` | High |
| Attached mask image | `fz_image::mask` | High — but MuPDF puts both `/SMask` and a `/Mask` stream there, so the **dictionary** decides which |
| Final encoding | `fz_compressed_image_type`, `fz_compressed_image_buffer`, `fz_image_type_name` (`FZ_IMAGE_JPEG`, `JPX`, `FLATE`, `FAX`, `JBIG2`, `LZW`, `RLD`, `RAW`, …) | High for XObjects; may be **unavailable** for images MuPDF decoded eagerly |
| Full filter chain, `/Intent`, `/SMask`, `/Mask`, `/OPI`, `/Alternates`, `/SMaskInData` | Direct dictionary reads (`pdf_dict_get`) once the xref is known | High, **if** the xref is known |
| Embedded file resolution (JPEG JFIF etc.) | `fz_image_resolution`, `xres`/`yres` | High — informational only; never used for effective PPI |
| Hook image paint by name with resources | `pdf_processor::op_Do_image(name, image)`, `op_BI(image, csname)`, `op_Do_form`, `push_resources`/`pop_resources`, `rstack`, `pdf_lookup_resource`, `pdf_new_run_processor`, `pdf_process_contents` | **Medium — APIs exist; the wiring needs a spike (S1)** |
| Colour space details | `fz_colorspace_type`, `fz_colorspace_n`, `fz_colorspace_name`, `fz_colorspace_is_icc`, `fz_colorspace_is_indexed` | High |

**The one hard problem is resource identity.** `fz_device::fill_image` receives an `fz_image*`
with no link back to its PDF object, so the current scanner cannot tell an XObject from an
inline image or count reuse.

### Spike S1 — image identity (first task of Phase 7, timeboxed)

Option A (preferred): run each page through a **run processor whose `op_Do_image`, `op_BI`
and `op_Do_form` are wrapped**. The wrapper looks up the XObject name in the current resource
dictionary to get the xref (or assigns an inline ordinal), stores it as "pending identity" in
the scan state, then calls the original operator. The original synchronously calls the
device's `fill_image`, which takes the pending identity. To verify:

1. `op_Do_image` reaches `fill_image` synchronously, exactly once per call.
2. The current resource dictionary is reachable from the wrapper for nested forms with their
   own `/Resources`. The building blocks are public in 1.28.7: `struct pdf_resource_stack`
   (`interpret.h:43`), the processor's `rstack` member, and
   `pdf_lookup_resource(ctx, stack, type, name)` (`interpret.h:49`).
3. Running page contents + annotations this way produces **the same `PageObject` list
   (count, kinds, bounds within 0.01 pt) as today's `fz_run_page`** on every existing fixture.
   This is the go/no-go gate.

Option B (fallback): before scanning a page, load each image XObject reachable from its
resources and map `fz_image*` → xref. Risk: the MuPDF store can evict and reload an image,
giving a different pointer. Acceptable only if S1 shows it is reliable in practice, and then
documented as a known limitation.

Option C (last resort): no xrefs. Instances keep stable ids; reuse, filter chain and mask kind
are shown as **Unavailable**. Phase 7 still ships PPI geometry.

Spike S2 — coverage questions to answer by fixture, not by assumption: images inside tiling
patterns (drawn once or per tile by the scanner device?), annotation appearances, hidden
optional-content layers (`fz_run_page` uses the "View" usage), Type 3 glyph images.

Spike output goes to `spikes/phase7_image_identity_spike.cpp` and
`spikes/evidence/phase7/`, following the existing spike conventions (standalone executable,
not a CTest target, not packaged).

---

## 4. Data model (core, Qt-free)

New header `core/ImageInspection.h`. Unknown values are explicit, never zero-filled guesses.

```cpp
namespace pdffix {

template <class T> using Maybe = std::optional<T>;   // empty = "not available from this file"

enum class ImageOrigin { XObject, Inline };
enum class MaskKind { None, Stencil /*ImageMask true*/, ExplicitMask /*/Mask stream*/,
                      ColorKey /*/Mask array*/, SoftMask /*/SMask*/, SoftMaskInData /*JPX*/ };

/** One image resource (an XObject, or one inline image). */
struct ImageResource {
    std::string key;            // "x123" (xref 123) or "inline:p3:n2" (page 3, 2nd inline image)
    ImageOrigin origin = ImageOrigin::XObject;
    int xref = 0;               // 0 for inline images
    int widthPx = 0, heightPx = 0, bitsPerComponent = 0;
    ColorSpaceKind colorSpaceKind = ColorSpaceKind::Other;
    std::string colorSpaceName; // as MuPDF reports it (ICC description for ICCBased)
    int components = 0;
    bool iccBased = false, indexed = false;
    std::string indexedBase;
    std::vector<std::string> colorants;    // Separation / DeviceN
    Maybe<std::string> encoding;           // final image codec: "JPEG", "JPX", "Flate", ...
    Maybe<std::vector<std::string>> filterChain;  // from /Filter, outermost first
    Maybe<long long> encodedBytes;
    MaskKind mask = MaskKind::None;
    Maybe<int> maskWidthPx, maskHeightPx, maskBitsPerComponent;
    bool interpolate = false, hasDecodeArray = false;
    Maybe<std::string> renderingIntent;
    bool hasOpi = false, hasAlternates = false;
    Maybe<int> embeddedXRes, embeddedYRes;   // from the encoded file; informational only
};

/** One painted occurrence of a resource. */
struct ImagePlacement {
    std::string instanceId;     // "p3#5": page index 3, 5th image paint on that page (0-based)
    int pageIndex = -1;
    int ordinal = -1;           // image-paint order on the page
    int objectId = -1;          // PageObject::id on that page (links to selection/preflight)
    std::string resourceKey;    // ImageResource::key, or empty when identity is unavailable
    std::vector<int> formPath;  // xrefs of enclosing Form XObjects, outermost first
    float ctm[6] = {};          // unit square -> page points (top-left origin, y down)
    PointF corners[4];          // ctm applied to (0,0) (1,0) (1,1) (0,1)
    float edgeUPt = 0, edgeVPt = 0, areaPt2 = 0;
    float ppiU = 0, ppiV = 0;   // per image axis (the existing method)
    float ppiMin = 0, ppiMax = 0;  // worst / best direction (singular values, §5)
    float rotationDeg = 0, skewDeg = 0, anisotropy = 1;
    bool mirrored = false;
    bool clippedPartly = false; // clip box cuts the placement (box-level approximation)
    float alpha = 1;
    bool overprint = false;
};

struct ImageInventory {
    std::vector<ImageResource> resources;   // sorted by key
    std::vector<ImagePlacement> placements; // by page, then ordinal
    std::vector<int> incompletePages;       // scan failed or truncated
    bool cancelled = false;
    int placementCount(const std::string& resourceKey) const;
};

}  // namespace pdffix
```

Integration with the existing model (no duplicated scanning): `PageObject` gains only the
fields the scanner can fill cheaply during the existing pass — `imageCtm[6]`, `imageOrdinal`,
`imageResourceKey`, `imageInline`, and the derived geometry — and `ImageInspection.cpp` builds
`ImageResource` entries from the xref dictionaries. Existing fields and their meaning stay
unchanged so current preflight, Objects and tests keep working.

**Stable identity rules.** A resource key is stable for the same file bytes (xref numbers do
not change unless the file is rewritten). An instance id is stable for the same file and the
same optional-content state, because paint order is deterministic. Neither survives a
Save As that renumbers objects; the UI never persists them across sessions.

---

## 5. Coordinates, transformation and effective-PPI specification

### 5.1 Conventions

- **Page space** = the scanner's existing space: PDF points, origin at the top-left of the page
  bounds as returned by `fz_bound_page` (crop box with `/Rotate` applied), y pointing down. This
  is what `PageObject` bounds already use and what `PageView` maps to pixels.
- **Image space** = MuPDF's unit square. The CTM `[a b c d e f]` maps image point `(s, t)`
  to `(a·s + c·t + e, b·s + d·t + f)`. Column vector `U = (a, b)` is the image's pixel-row
  (width) direction, `V = (c, d)` its column (height) direction. Pixel `(0,0)` lies at the
  CTM image of `(0,0)` — **to be confirmed by fixture** (upright and mirrored cases, §8).
- The CTM already includes every enclosing `cm`, Form `/Matrix`, page `/Rotate` and
  `/UserUnit` handling that MuPDF applies, because it is the CTM passed to `fill_image`.

### 5.2 Formulas

Pixel-to-page Jacobian (points per pixel): `J = [[a/w, c/h], [b/w, d/h]]`.

| Quantity | Definition |
|---|---|
| `edgeUPt`, `edgeVPt` | `|U| = hypot(a,b)`, `|V| = hypot(c,d)` |
| `areaPt2` | `|a·d − b·c|` |
| `ppiU`, `ppiV` | `72·w / |U|`, `72·h / |V|` — identical to today's `imagePpiX/Y` |
| singular values of `J` | `S = (a/w)²+(b/w)²+(c/h)²+(d/h)²`, `D = |det J| = areaPt2/(w·h)`; `σ± = sqrt((S ± sqrt(S² − 4D²)) / 2)` |
| `ppiMin` | `72 / σ+` — the lowest sampling density in **any** direction (the conservative value) |
| `ppiMax` | `72 / σ−` |
| `rotationDeg` | `atan2(b, a)` in degrees, normalised to (−180, 180]; clockwise-positive on screen (y down) |
| `mirrored` | `a·d − b·c < 0` (sign convention to be confirmed by fixture) |
| `skewDeg` | `90° − angle(U, V)`; 0 for rotation + scale only |
| `anisotropy` | `max(ppiU, ppiV) / min(ppiU, ppiV)` |

Facts that make this safe for the existing rules:

- When `U ⟂ V` (rotation, mirroring and non-uniform scale — every non-sheared placement),
  `JᵀJ` is diagonal, so `{σ+, σ−}` are exactly the column norms and
  `ppiMin = min(ppiU, ppiV)` — **today's preflight value**.
- To keep that equality bit-exact at threshold boundaries, the implementation uses the column
  norms directly when `|cos angle(U,V)| < 1e-6`, and the singular-value formula otherwise.
- Only sheared placements change: `ppiMin` there is lower than `min(ppiU, ppiV)`. Using
  `ppiMin` for the low-res rules is a **behaviour change for sheared images only** and is a
  review decision (D2).

Never used for effective PPI: the axis-aligned bounding box (wrong under rotation), the
embedded file DPI (`xres`/`yres`), or the clipped area (clipping hides pixels; it does not
change their density).

### 5.3 Degenerate input

`|U|` or `|V|` < 1e-6 pt, `w` or `h` = 0, or non-finite CTM → PPI fields are reported as
"Unavailable", the placement is listed with a `degenerate` reason, and no low-res finding is
raised for it (matching today's `ppi > 0` guard).

### 5.4 Masks

A `/SMask` or `/Mask` image is drawn with the base image's CTM, so its effective PPI is
`72·maskWidthPx / |U|` and `72·maskHeightPx / |V|`. Reported on the placement; a separate
low-res rule for masks is optional (D4).

---

## 6. UI design proposal

### 6.1 Images panel (new dock)

`app/ui/panels/ImagesPanel.{h,cpp}`, a presentation component like the other four panels:
receives typed rows, emits intent signals, owns no document or engine.

- Hosted in a fifth `QDockWidget` `dockImages` with its own visibility action registered in
  `ActionRegistry` (proposed `Ctrl+Shift+5`; `conflictingShortcuts()` must stay empty).
- Scope switch (`SegmentedControl`): **This page | All pages**. "All pages" runs the
  document inventory in the background with progress and Cancel (§9).
- Table (`QTreeView` + model), one row per placement, grouped optionally by resource:

  | Column | Example |
  |---|---|
  | Page | 3 |
  | Kind | XObject / Inline / Stencil |
  | Pixels | 2400 × 1600 |
  | Placed | 101.6 × 67.7 mm |
  | Effective PPI | **150** (min) — tooltip shows U/V/min/max |
  | Rotation / skew | 90° / 0° · mirrored |
  | Colour | DeviceCMYK 8-bit · ICC "Coated FOGRA39" |
  | Compression | JPEG / Flate / — |
  | Mask | SMask 600 × 400 |
  | Used | 4× on 2 pages |
  | Status | below 300 ppi (icon + text, never colour alone) |

- "Below threshold only" filter using the active profile's limits.
- Detail area for the selected row: every field, with "Not available from this file" for
  empty `Maybe` values.
- Theme: tokens and QSS only (no `setStyleSheet`); new icon (Lucide `image`, pinned 0.469.0)
  added through the documented IconProvider procedure.
- Accessibility: accessible names on table, filter and scope controls; row accessible text
  summarises page, size and PPI; keyboard navigation; `ui_smoke_test` stays at 0 unlabelled.

### 6.2 Selection and page highlighting

- Activating a row: `MainWindow` navigates to the page (if needed), sets the selection to the
  row's `objectId`, and draws the **placement parallelogram** (`corners`) as a
  `PageView::Outline` in `kSelectionOutline`; the clipped AABB stays as today's selection box.
- Clicking an image on the page selects its row (reverse link via `objectId`).
- Highlights are overlays only — never part of the composited raster, Before/After or Live
  Preview.
- The Objects panel keeps working; `describeObject` gains rotation and U/V PPI for images.

### 6.3 Workspaces

- Inspect preset shows Images (tabbed with Objects); Default and Fix-ups keep it hidden;
  Focus hides it. (D5)
- A `stateV3` saved before Phase 7 has no `dockImages` entry. Expected: Qt restores the four
  known docks and leaves the new one at its initial placement. `workspace_layout_test` must
  prove this before deciding whether a schema bump is needed.

---

## 7. Preflight integration

- Keep rule codes `low-res-image`, `low-res-image-gray`, `low-res-image-bitmap`, `rgb-image`,
  `image-colorspace` and all profile parameters unchanged; old profile JSON must load as before.
- Messages gain the worst instance: `3 color images are below 300 ppi (lowest 142 ppi, p3#5)`.
- Findings keep `objectIds`, so clicking a finding selects the image and the Images panel row.
- Candidate new rules (all **disabled** in built-in profiles unless D3 decides otherwise):
  - `image-nonuniform-scale` (Info): anisotropy > 1.02 or |skew| > 0.5°.
  - `image-mask-low-res` (Warning): a mask below the image's threshold (D4).
  - `image-16bit` (Info): bpc = 16.
- Deferred to Phase 11 (PDF/X): JPX/JBIG2/LZW restrictions, OPI, Alternates, intent rules.

---

## 8. Test fixture strategy

Following the house convention: a stdlib-only Python generator writing raw PDF
(`testdata/generate_phase7_images.py`), committed outputs `testdata/phase7_images.pdf` and
`testdata/phase7_images_expected.csv` whose expected values are computed analytically
(`ppi = 72·w / edge`), not read back from the app.

| # | Case | Checks |
|---|---|---|
| 1 | Upright 300 ppi RGB (Flate) | ppiU = ppiV = ppiMin = 300, rotation 0 |
| 2 | Rotated 90° | PPI unchanged, rotation 90, AABB swapped |
| 3 | Rotated 30° | PPI unchanged; AABB-based PPI would be wrong |
| 4 | Mirrored (negative x scale) | `mirrored` true; confirms sign convention |
| 5 | Non-uniform 2:1 scale | ppiU ≠ ppiV, anisotropy 2 |
| 6 | Sheared 20° | ppiMin < min(ppiU, ppiV), skew 20 |
| 7 | Same XObject on page 1 (×2) and page 2 (×1), different scales | one resource, three placements, distinct PPI |
| 8 | Inline image (`BI … ID … EI`) | origin Inline, no xref |
| 9 | Stencil `/ImageMask true` 1-bit | Stencil, bitmap threshold |
| 10 | `/Mask` stream, `/Mask` colour-key array, `/SMask` at half resolution | mask kinds and mask PPI |
| 11 | Indexed, ICCBased RGB/CMYK, Lab, Separation, DeviceN | colour fields |
| 12 | 16 bpc, `/Decode [1 0]`, `/Interpolate true`, `/Intent`, `/OPI` | flags |
| 13 | Image in Form XObject with `/Matrix`, nested two levels | CTM composition, `formPath` |
| 14 | Image in a tiling pattern; image in an annotation appearance; image in a hidden OCG | S2 coverage answers |
| 15 | Fully clipped; half clipped | dropped vs `clippedPartly` |
| 16 | Degenerate (zero-width CTM) | Unavailable PPI, no finding, no crash |
| 17 | Page with `/Rotate 90` | page-space convention |

Encodings Python's stdlib cannot produce (DCT, JPX, JBIG2, CCITT): tiny self-made samples
generated once with MuPDF's own writers where available and committed with provenance; any
encoding with no available encoder is listed as **untested** rather than faked. No third-party
images.

Tests:
- New CTest target `image_inspection_test` (core, Qt-free): geometry unit tests on
  hand-built CTMs (including the orthogonal/sheared equality rule), fixture expectations from
  the CSV, inventory/reuse, degenerate input, MuPDF exception paths.
- `core_test`: existing image-rule tests unchanged; new message format and any new rules.
- UI: extend `panels_test` (ImagesPanel rows, filter, empty/unavailable states),
  `workspace_layout_test` (fifth dock, old stateV3), `accessibility_test`, `icons_test`;
  `LX_PHASE7_GRAB_DIR` screenshot harness for Light/Dark evidence.
- `render_golden_test` untouched and must pass unchanged.

---

## 9. Performance strategy

- Metadata only: never call `fz_get_pixmap_from_image` or decode image data for inspection.
  (MuPDF already decodes inline images while parsing; that cost exists today.)
- Current page: piggy-back on the existing per-page scan job — no extra page run.
- All pages: background job modelled on `preflightDocument` (cancel flag, progress callback);
  the engine mutex is taken per page so rendering interleaves; results cached per document
  load and dropped on reload/close.
- Resource dictionaries are read once per xref and cached for the inventory's lifetime.
- Budgets are **measured in S1** on `preflight_big.pdf` (150 pages) and on the Phase 7 fixture,
  then fixed as acceptance numbers — not invented in advance.

## 10. Error handling

- Same MuPDF discipline as `ObjectScanner.cpp`: MuPDF calls in functions with POD locals only,
  `fz_try` frames never containing C++ objects with destructors, and the context-lifetime rule
  recorded after the fixture-generator use-after-free (never drop a context inside an active
  `fz_try`/`fz_always`/`fz_catch`).
- A broken image dictionary → that resource's fields are `Unavailable`, a reason string is
  kept, the scan continues.
- A failed or truncated page → listed in `incompletePages`; the panel shows
  "Inventory incomplete" with the page numbers. Never a silent partial result.
- Cancel → `cancelled = true`, partial results discarded (same as document preflight).

---

## 11. Acceptance criteria

1. All existing 14 CTest targets pass; new targets pass; **23/23 golden hashes unchanged**.
2. Every row of `phase7_images_expected.csv` matches within 0.5 % PPI / 0.01° / 0.01 pt.
3. For every existing fixture, the extended scanner yields the same object count, kinds and
   bounds as before (no regression in Objects, preflight, fix-ups, bleed).
4. Existing preflight findings on all existing fixtures are unchanged (byte-compare of the
   text report), except where D2 is approved and a fixture contains a sheared image.
5. Reuse: a resource placed N times appears once with N placements.
6. No field is ever shown with a made-up value; every unknown is "Unavailable" with a reason.
7. Images panel: 0 unlabelled widgets, no `setStyleSheet`, no shortcut conflicts, Light/Dark
   screenshots recorded.
8. Old `window/stateV3` restores without losing the four existing docks.
9. "All pages" on `preflight_big.pdf` is cancellable and keeps the viewer responsive.
10. Packaging unchanged: no spike or test executables, no ICC fixtures in `dist`.

---

## 12. Implementation stages — ⚠ SUPERSEDED (historical numbering, do not use)

> **Superseded by the normative roadmap in §0B.** The stage numbers below are the *original* proposal and do
> **not** match the current stages (e.g. "7.3 scanner extension" here is **7.2** in §0B; "7.2 geometry" here was
> delivered in **7.1**). Kept only so that review comments on the original plan remain traceable.

| Stage | Content |
|---|---|
| 7.0 | Spikes S1 (identity) and S2 (coverage) + evidence; go/no-go on Option A/B/C |
| 7.1 | Fixture generator, committed fixtures, expected CSV |
| 7.2 | `ImageInspection` geometry (pure functions) + `image_inspection_test` |
| 7.3 | Scanner extension: CTM, ordinal, identity; regression comparison on all fixtures |
| 7.4 | Resource metadata from dictionaries; document inventory + reuse; cancel/progress |
| 7.5 | Preflight messages, optional rules (per D2–D4), profile round-trip tests |
| 7.6 | `ImagesPanel` + dock + action + icon + workspace presets + tests |
| 7.7 | Selection/highlight wiring in `MainWindow`; screenshots Light/Dark |
| 7.8 | `PHASE7_NOTES.md`, user guide and developer guide updates, QA checklist rows |

## 13. Decisions (resolved — see §0A)

| Id | Question | Recommendation |
|---|---|---|
| D1 | Accept Option C (no reuse/compression) if S1 fails both A and B? | Yes, with the limitation documented |
| D2 | Low-res rules use `ppiMin` (stricter only for sheared images)? | Yes |
| D3 | Enable any new rule in built-in profiles? | No — off by default in Phase 7 |
| D4 | Add `image-mask-low-res`? | Yes, Warning, off by default |
| D5 | Images as a fifth dock (vs. a section in Objects)? | Fifth dock, shown in Inspect |
| D6 | New CTest target vs. extending `core_test`? | New `image_inspection_test` |

## 14. Known limitations (expected to remain after Phase 7)

- Clipping stays box-based (existing scanner limitation); "partly clipped" is approximate.
- Images inside soft-mask *definitions* (luminosity masks in an ExtGState) stay out of the
  inventory, as today.
- Optional-content: only what the "View" usage runs is inspected; hidden layers are not
  (confirmed or corrected by S2).
- JPX: bpc and colour space may come from the codestream; values MuPDF reports are shown as
  reported. No JPEG/JPX quality estimate.
- Effective PPI says nothing about whether the pixels were upsampled before placement.
- Instance ids are per session and file version; they are not persisted.
- Non-PDF inputs opened through MuPDF (images, XPS) are not a Phase 7 target.
