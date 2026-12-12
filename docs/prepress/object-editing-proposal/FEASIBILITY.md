# Feasibility and architecture

**Planning only. No production changes authorized.**

## 1. Current behavior observed

| Area | Existing behavior | Consequence for proposal |
|---|---|---|
| Object scan | `core/ObjectScanner.cpp` records paint callbacks into page-order `PageObject`s. `core/ObjectModel.h` has fill, stroke, alpha, and one `overprint` bool. | A scan record is useful for display/hit testing, but is not a stable PDF operator address. It does not retain separate fill/stroke overprint or OPM. |
| Selection | `MainWindow::updateSelectionUi()` shows count, combined bounds, and a reference object in the Objects panel. The canvas draws selection rectangles. | There is no persistent canvas properties toolbar; the current summary is insufficient for multi-object editing. |
| Hover | `PageView` has an optional floating `HoverInfoCard`; it supports Alt-only mode and can report object properties. | Reuse its visual vocabulary, but do not conflate hover with committed selection. |
| Replace Color | `ReplaceRule` matches color values; `replaceReferenceColor()` takes the primary object’s fill, or stroke if fill is absent. `ColorReplace.h` explicitly states matching colors are rewritten across page content; annotations, patterns, shadings, images are out of scope and forms can be changed in place. | Existing action remains color-value replacement. A selected-object operation must be a distinct mode and must not imply the legacy rule has object scope. |
| Fix-ups | `FixupSelection` offers document-wide black-text and die-line overprint rules. Their filter writes ExtGState dictionaries with `/OP` and `/op`; verification already compares separations and overprint footprint. | This is valuable scaffolding for an overprint-only fix-up, but lacks user-selected On/Off/Preserve and OPM 0/1 controls. |
| Preview/save | Existing pending edits use temporary preview PDFs and a Before/After view; fix-ups preview read-only and Save As to a new PDF with reopen/rescan checks. | Keep source immutable, reuse preview separation, and publish only a verified new file. |

## 2. MuPDF 1.28.7 findings

Directly verified in the source tree and headers:

The version header in `C:\src\mupdf\include\mupdf\fitz\version.h`
defines `FZ_VERSION "1.28.7"`. Linked-binary provenance and runtime
behavior are **not** established by reading headers; M2/M3 must test against
the actual build before any production claim.

- `fz_color_params` carries `op` and `opm` (`fitz/color.h`), but the current
  `PageObject` drops OPM and collapses callback information to one overprint bool.
- In `source/pdf/pdf-op-run.c`, `pdf_run_gs_OP` sets both stroke and fill
  overprint, `pdf_run_gs_op` sets fill overprint, and `pdf_run_gs_OPM` sets
  **both** stroke and fill OPM from one graphics-state value. The two
  `fz_color_params.opm` copies passed to painting callbacks do **not** imply
  independent PDF fill/stroke OPM controls. A filter might wrap an individual
  paint operation in `q`/temporary `gs`/`Q` with a different OPM, but that is
  operator-local isolation using shared graphics state, not two native OPM
  fields; preserving text state/clip semantics requires proof.
- PDF processor callbacks expose ExtGState operations `op_gs_OP`, `op_gs_op`,
  `op_gs_OPM`, form-XObject invocation (`op_Do_form`), graphics-state save/restore,
  and paint operators (`pdf/interpret.h`).
- `pdf_filter_page_contents()` and `pdf_filter_annot_contents()` are public APIs
  (`pdf/page.h`). `pdf_filter_options` includes `instance_forms` and `recurse`.
- MuPDF’s own cleaner documents that form instancing is intended to make unique
  copies on invocation; its content-stream filter recursively visits patterns and
  Type 3 font programs. These facilities demonstrate operator filtering is possible,
  not that a selected scan object can already be identified safely.
- The existing Replace Color code already uses MuPDF’s color-filter/rewrite path.
  The existing fix-up filter demonstrates stateful processor rewriting and temporary
  ExtGState resources.

**Conclusion:** technically plausible to prototype fill/stroke overprint and
selection-scoped color edits by filtering PDF operators. **Not yet proven safe** to
map a selected `PageObject` to exactly one editable operator or one Form invocation.
No claim of production feasibility should be made until that identity/isolation
prototype passes fixtures.

## 3. Proposed edit model

1. Keep selection identity ephemeral and tied to a document generation, page,
   scanner revision, and paint-order path. Reject stale selections after page,
   document, preview, or object-scan changes.
2. During a read-only mapping pass, associate supported paint callbacks with source
   processor events. Record an operator locator and its resource/form invocation
   chain; do not use color or bounding-box equality as identity.
3. Before rewriting, prove each target invocation can be isolated. If a target lies
   in a shared Form XObject, instance/copy the form for the selected invocation,
   redirect only that invocation, and preserve other users. Never edit the shared
   form in place for an object-scoped action.
4. Apply the edit in a temporary document using a fresh MuPDF context. Preserve all
   unrelated operators, graphics state, resources, and page content. If mapping is
   ambiguous, incomplete, truncated, or unsupported, abort the edit with a specific
   reason; do not guess or broaden scope.
5. Re-open the output, rescan the affected pages, check the requested properties,
   compare page count and geometry, and run separation-plane verification before
   offering a new-file Save As result.

The exact mapping strategy (custom processor with source-event ordinals versus
token/operator stream mapping) is an **implementation spike question**. Callback
counts cannot be assumed to equal scanner objects: clipping, masks, groups, nested
forms, text rendering modes, images, and scan truncation may affect correspondence.

## 4. Property semantics

- **Overprint Preserve** means emit no change to the target’s effective setting.
- **On / Off** means set the requested effective value on the relevant fill and/or
  stroke paint operation, without changing the other channel.
- **One shared OPM Preserve / 0 / 1** follows the same no-change or explicit-value
  rule. The UI must make clear that OPM matters when overprint is enabled;
  changing it while preserving overprint remains an explicit user choice.
- Preserve is the default for both channels and OPM. Existing inherited state is
  preserved, not reset to a guessed default.
- Fill and stroke are independent. A fill-only object has no stroke control, and
  vice versa. An object whose paint mode cannot be determined exposes no editable
  control.
- Overprint may intentionally remove non-target inks where artwork overlaps. A
  visually identical composite is not adequate evidence of correctness.

## 5. Initial support boundary

**Candidate initial support (subject to spike):** ordinary path fill/stroke and
ordinary text fill/stroke whose source operators map unambiguously and whose
invocation can be isolated; selected one or multiple objects on one page.

**Conservative initial exclusions:** images/image masks, shadings, tiling patterns,
annotations/widgets, Type 3 glyph programs, soft-mask/group content, transparency
groups, marked-content structures needing semantic repair, malformed/unsupported
streams, truncated scan results, ambiguous operator mappings, and any edit requiring
an unverified resource rewrite. Shared forms are supported only if per-invocation
isolation is proven; otherwise skipped with an explanation. Exclusions are not
silently flattened or rasterized.

## 6. Overprint-only fix-up

Add a separate **document-wide** fix-up that changes only overprint state; it must
not include hairline, color conversion, spot mapping, bleed, or other mutations.
Proposed controls: Fill Preserve/On/Off; Stroke Preserve/On/Off; **one shared**
OPM Preserve/0/1. Preview reports eligible operator counts, unsupported/skipped counts,
pages, and whether ink-plane changes are expected. No selected-object semantics are
implied by this document-wide command.

For a first release, favor a conservative, explicit operator target policy
(ordinary path/text paint operators only). Preserve unrelated ExtGState entries and
all other operators. Skip or fail closed on content the filter cannot prove safe.
The existing overprint fix-up’s pattern/Type 3 safety check and per-fix verification
are useful precedents, not a substitute for new fixtures.

## 7. Advanced ink semantics and evidence

The Ink Colour Editor must distinguish **document ink inventory** from the
**selected object's actual PDF colour-space components**. `ObjColor` in
`core/ObjectModel.h` stores original components and spot colorant names plus
converted CMYK/RGB *display equivalents*. `ObjectScanner.cpp::fetchColor`
converts spot values to DeviceCMYK and RGB for display; these conversions do
not create editable process channels. `MainWindow::applyInkRowsToPanel` already
soft-proofs the four displayed process-ink swatches via `cmykDisplay_` when a
profile is selected; spot rows use the separation engine's approximate RGB
(`InkPlane::rgb`). The canvas/separation preview uses the existing
`PdfSeparationEngine` and output-intent-aware rendering, which is a better
press prediction than an isolated swatch, but not independent RIP proof. Never
infer printed plate tint from screen RGB, and never write RGB back as an ink.

| Original PDF paint colour | Editable representation proposed | Gate / warning |
|---|---|---|
| `/DeviceCMYK` | Four C/M/Y/K component percentages, all present. | Initially spikeable for a mapped path; TAC is C+M+Y+K (0–400%), compared with active profile's configured threshold; not summed with spot tints. |
| `/Separation` | One named spot component/tint. | Retain original colour-space resource, ink name, alternate colour space and tint transform; rewrite **only** tint operand if safe. Do not replace by the displayed CMYK alternate. Special `/All` and `/None` need dedicated handling/exclusion. |
| `/DeviceN` or `/NChannel` | Only the explicitly declared ordered colorant components. Show other document inks as unavailable, not zero. | Combined process + multiple spot channels may be expressible as DeviceN; inspect names, component order, attributes, alternate and tint transform. Reuse the original resource where possible; creating a new DeviceN resource requires independent proof of correct attributes/transforms and broad RIP compatibility. |
| Other (ICCBased, Cal, Lab, Indexed, Pattern, shading, image) | Read-only original colour-space description and optional display equivalent. | No implicit CMYK conversion; edit unavailable until separately qualified. |

An object can carry a **zero tint in a declared component**, which is not the
same as a colorant **absent from its colour space**. These can affect knockout
and separation results differently, especially with OPM. A document-ink row
therefore has `present / present at 0% / unavailable`, not a universal editable
0% field. An eyedropper copies the source object's **original components and
colour-space identity** only when compatible with the destination; composite
pixel sampling is RGB proof data and must never be interpreted as exact ink
tints. Cross-space copying requires a separately approved conversion workflow.

### Per-ink overprint: feasibility questions and decision table

PDF `/OP` (stroke), `/op` (fill), and shared `/OPM` are graphics-state
settings, **not Boolean flags on individual colorants**. In MuPDF 1.28.7
`source/fitz/draw-device.c::resolve_color` and `set_op_from_spaces` derive
protected destination components from source colorant identity, colour values,
OPM and destination separations. Its CMYK OPM=1 path protects zero-valued
components under applicable conditions; OPM=0 does not grant that zero-component
protection. The implementation has caveats (non-DeviceN source/destination
equivalence and subtractive destination requirements). DeviceN protection
depends on declared colorants and destination mapping, not an independent
checkbox bit. Transparency, alternate transforms and a RIP may affect results.

| Requested checkbox behavior | Native PDF representation? | Decision before enablement |
|---|---|---|
| Overprint the **entire fill** or **entire stroke** | Conditional: `/op` or `/OP`, plus shared `/OPM`. | Offer object-level Preserve/On/Off only after mapping and plate tests. |
| Preserve a plate **absent** from the object's colour space | Often a consequence of whole-paint overprint and matching source colorant names. | Verify on CMYK+spot DeviceN with separations and an independent interpreter; never promise per-ink control. |
| Toggle one **present** spot independently while other present spots knock out | No general `/OP`/`/op` per-colorant bit. | Explore whether a carefully separated paint operation can reproduce the desired plates without changing overlap, alpha, compositing, or resources; otherwise **unsupported**, checkbox disabled. |
| Treat a present 0% component as absent | Not equivalent in general, especially OPM=0 vs 1. | Do not coerce; test both on press plates. |
| Split one combined paint into multiple ink paints | Possibly representable in a changed PDF, not fidelity-preserving by default. | Spike only; require equivalent spot identities, tint transforms, compositing and plate footprint. No flattening. |
| Set fill OPM independently of stroke OPM | Not a native persistent state; `/OPM` is shared. | One OPM selector; any operator-local override requires separate proof, not separate UI controls. |

Questions for M2: Which ink rows correspond to actual components, and which
are absent? Can the existing Separation/DeviceN resource be reused while
changing only tint operands? Do selected alpha/blend/mask, overlapping artwork,
`/All`, `/None`, and special technical inks permit a faithful split? Do MuPDF
and an independent interpreter agree for white/varnish/die-line plates? If
not, show per-ink **plate preservation as read-only diagnostic**, not a
misleading edit checkbox. An unchecked checkbox must never silently mean
knockout; use explicit supported/unsupported labels.

## 8. Supported / unsupported feature matrix (proposal, not shipped)

| Feature | Proposed initial status | Required proof |
|---|---|---|
| Read-only ink inventory, toolbar geometry/type, swatches | UI proposal; existing scan data incomplete for some effective properties | Generation-safe aggregation, truthful mixed/unavailable states. |
| DeviceCMYK numeric tints, ordinary mapped path | Candidate spike | Operator identity, no cross-object changes, plates. |
| Separation tint, original resource preserved | Candidate spike | Exact colorant/alternate/tint-transform retention, ink plate. |
| Multi-spot and combined CMYK+spot DeviceN | M2 investigation only | Ordered component mapping and all spot/process plates; no automatic conversion. |
| Whole-object fill/stroke OP and shared OPM | Candidate spike | State isolation and OPM 0/1 plate behavior. |
| Per-ink editable overprint checkboxes | **Unsupported until independently proven** | No general native flag; faithful transformation and RIP verification required. |
| Gradients, patterns, images/masks, shadings, Type 3, annotations, transparency groups | Read-only / unavailable | Separate later proposal and safety gates. |
| Eyedropper copying compatible object colour | Candidate UI only | Source locator, exact colour-space compatibility; no RGB-to-ink guessing. |
| Shared Form instance editing | Conditional | Isolate invocation without changing other uses/pages. |

## 9. Recommendation

**Conditional GO for a time-boxed, isolated feasibility spike only. NO-GO for
production implementation until the owner approves the spike and its gates.**

Safe targeted ink editing, especially DeviceN and per-ink knockout claims, is
the release-critical uncertainty. M1–M4 must demonstrate exact mapping,
resource and shared-Form isolation, original spot preservation, fill/stroke
state, and verified process/spot separations. If an invariant fails, offer a
read-only ink row/toolbar for that case, not silent CMYK conversion, raster
flattening, or broadened colour-value replacement.
