# Same-Separation spot tint replacement

**Restricted OE-3A capability.** Replace Matching Colour offers Spot tint
for eligible direct paths and qualified ordinary-font text in a Form-free PDF. General
replacement in PDFs with Forms remains unavailable. The
[Stage A failure](OE3A_SPOT_TINT_FEASIBILITY.md) and
[Stage A1 matrix](OE3A_STAGE_A1_FORM_ISOLATION_REPORT.md) document why
leaving a Form stream unchanged does not protect its appearance.

| Aspect | Behaviour |
| --- | --- |
| Scope | Entire qualified document, direct paths and qualified ordinary-font text with explicit Separation tint operands, fill and stroke including combined paint. Current-page replacement is unavailable. |
| Source | Uniform observed Separation from a settled Before selection, with an explicit source tint found in the qualified document. The exact case-sensitive PDF colourant and structural definition, including the decoded tint function, are tied to the source SHA-256. Same-name conflicting definitions anywhere in the effective page resources are rejected. |
| Match | Same qualified Separation and original operand inside the inclusive source ±0.5-percentage-point interval in native float units. Rules match the original settings in pending-list order; they do not cascade. Near matches in another ink or a case variant are unaffected. |
| Destination | Locale-aware 0–100%, including fractional and zero tint; malformed, nonfinite or out-of-range input disables Apply. Zero retains the original paint, colour space and resource. A zero-tint paint can still have knockout effects according to the preserved state. |
| Definitions | Existing ordinary Separation with DeviceCMYK alternate and a qualified Type 2 exponential or Type 0 sampled function. Type 0 is one-dimensional, 8/16 bit, bounded and raw or Flate; the accepted function domain is `[0 1]`. Resource aliases may change. Definitions, including unused ink declarations that contribute blank plates, are retained. |
| Graphics state | Preserve OP/op, shared OPM, opacity and admitted blend state. The resource profile permits simple overprint and constant-alpha settings and Normal/Multiply blend. Direct path geometry, stroke state and clipping operators pass through the filter and reopened paths are checked. |
| Presentation | The sample selects Process CMYK or Spot tint mode. A mixed CMYK/Separation selection stays in Process CMYK mode; a uniform Separation whose tint values differ across the selection reports "Mixed source paint" before any document-eligibility reason. An unsupported sample keeps its ink and tint visible with Apply disabled and a precise reason. Cached swatches identify inks; they are not tint proofs or physical substrate predictions. |
| Staging | Apply revalidates the Before context and qualification. Preview and Save As recheck the input before filtering. Reopening verifies definitions, explicit settings, graphics-state definitions and calls, observed paint and page geometry. The original file is held read-only during Windows rewriting and publication. |

Any page with a Form resource is refused even if it appears self-coloured
or is unused. The same conservative profile refuses images (including inline
images), Type 3/unqualified fonts, patterns, shadings, annotations, masks, page groups,
optional content, special or nonprofile colour spaces, default spaces,
implicit tint paints and malformed or incomplete inspection. No automatic
flattening or conversion is offered. `/All`, `/None`, DeviceN, new inks,
alternate changes, and spot substitution are unavailable.

OE-3B admits base-14 Type 1 fonts, embedded TrueType, and Type 0 Identity-H
fonts with one embedded CIDFontType2 descendant after loading and complete
resource inspection. Both used and unused fonts are checked. Rendering modes
0–7, text position/content and original font definitions are verified.
All Type 3 fonts remain unavailable, including apparently self-coloured or
unused glyph programs. See [OE-3B font qualification](OE3B_SPOT_ELIGIBILITY_REPORT.md).

[Process CMYK replacement](COLOUR_REPLACEMENT_SEMANTICS.md) is unchanged.
Process CMYK and qualified Spot tint rules can run in one nonrecursive
pass on original settings; the presence of a Spot tint rule qualifies the
whole file. The separate legacy spot-to-CMYK command remains independent.
