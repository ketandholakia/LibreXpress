# Replace Matching Colour semantics

**Replaces matching colours within the selected scope. Other objects using the
matching colour may also change.** A selection supplies a sample from an
observed fill or stroke on Before. The sample's channel does not restrict
the channels to replace. No observation ID, position or bounds reach the
PDF filter. When both sample channels are available, the chooser starts
unset. Mixed or unknown components cannot form a common sample. Select
one object first to resolve mixed values within the same channel.

| Feature | Boundary |
|---|---|
| Sample | Finite, uniform observed DeviceCMYK from OE-2. A bounded resource check during the existing scan disables sampling on pages where ICCBased/Indexed, DefaultCMYK, masks, Type 3 or annotation appearance resources can make a callback ambiguous. The observation is not an assertion of PDF resource identity. No alternate, RGB proof value or screen pixel becomes a match operand. |
| Match | An explicit DeviceCMYK setting in a page content stream with four finite operands. For each component, `abs(candidate − source) <= tolerance` in native 0–1 float units. The existing selection tolerance defaults to 0.5 percentage points; this is not Delta E. An explicit matching setting may be used by multiple paints or none. |
| Destination | Four locale-aware percentages in `[0, 100]`, converted once to the engine's native float. Empty/malformed/nonfinite/out-of-range values disable Apply. Exact equality to the sample is treated as an unchanged draft, even though a tolerance rule could otherwise rewrite nearby values. |
| Scope | All pages' page content streams, fill and stroke. Current-page replacement is unavailable (shared recursive resources). The CMYK filter does not recurse into Form, tiling pattern, mask or Type 3 streams and does not target image pixels, shading stops or annotation appearances. Existing artwork inheriting a changed page colour can display that colour. |
| Protected resources | The modern pass rejects page default colour spaces, ambiguous fallback ICC CMYK resources, stencils encountered in page content, and checked Forms/masks/patterns/Type 3 fonts that lack their own resources. It rejects repaired input and reported content/filter errors rather than publishing a partial result. |
| Spot and DeviceN | Read-only names, component values and cache inventory. No new colourant or resource. Same-colourant Separation tint-to-tint remains unavailable: the legacy modes write DeviceCMYK, and name or equal tint does not establish resource/alternate/transform identity. `/All` and `/None` are special colourants. |
| Legacy spot conversion | Separate explicit command with pre-existing alternate conversion and recursion. Keep it in a separate batch from the modern CMYK rules, whose recursion and eligibility are different. Legacy document-wide output benefits from the same verification/publication path; a page-scoped legacy request is rejected. |
| Rule order | First match in pending-list order per page-stream colour setting. Replacing an earlier match does not make the same setting eligible for a later rule. Applying a fully covered same-source rule again does not append a duplicate. Legacy recursion can revisit shared resources. |
| Graphics state | Preserve fill/stroke OP, shared OPM, alpha, blend and clipping. Changing process operands can change which plates a paint marks or knocks out with exactly the same OP/OPM flags. |
| Swatches and sum | The active display transform supplies ICC proof swatches. Without it, proof swatches say unavailable. Cached spot identification swatches are not tint or physical proofs. The sum is nominal `C + M + Y + K`, excludes spots and is not final composited page TAC. The current profile limit is advisory. |

[Same-Separation tint replacement](SPOT_TINT_REPLACEMENT_SEMANTICS.md) remains
unavailable after the OE-3A feasibility gate.

## Pending rules, Before/After and Save As

- Reset restores the opening draft. Cancel closes the editor. Apply appends
  an in-memory rule only after revalidating the document, page, scan, preview,
  pending-rule revision, selection, and source file stamp.
- The existing asynchronous **After** action and optional Live Preview use
  pending rules plus current production fix-ups. There is no independent
  draft preview. Closing the dialog does not clear pending rules or change
  the workspace. Preview PDF generation errors leave pending rules intact.
- Generation checks invalidate jobs and delayed swaps on pending changes.
  The original path is checked by file ID, size and modification time
  before work and before acceptance. These are change-detection checks,
  not protection against a separate program deliberately restoring file
  metadata. Superseded temporary stages are removed; the preview directory
  also cleans up at shutdown.
- **Save with replacements as…** writes a proposed file in an owned staging
  directory on the destination volume. It reopens the proposed PDF, checks
  page count and boxes, and interprets each output page before publication.
  The no-replace OS move rejects a destination that appears after precheck.
  An existing target, including a hard-link or path alias of the source,
  is rejected. Cancellation before the publication step discards staged
  data. After publication the file is complete and cancellation cannot
  undo it. This save writes replacement rules; the separate production
  fix-ups keep their own Save As workflow.
- Runtime verification is structural: it interprets the staged pages into
  a bounding-box device without decoding every image or comparing a full
  raster on every save. Colour, graphics-state and ink-plane correctness
  are established on authored fixtures. Reported
  counts are colour settings rewritten and pages processed; there is no
  affected-object estimate.
