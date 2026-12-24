# OE-3A Stage A1: Form isolation

**Recommendation: GO only for a separately authorized, Form-free vector
profile. NO-GO for general document-wide spot replacement or for any input
with page Form dependencies.** Stage A1 establishes a narrow feasibility
boundary; it does not enable an editor mode. No production code changed.

## Baseline and reproduction

The investigation started with a clean `D:\ketan\github\pdffix_objectedit`
on `feature/object-ink-editing` at `68be6e2`. The previous serial Release
run passed 39/39. The approved golden reference SHA-256 was
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`
before and after Stage A1. The probe used the existing Release build at
`D:\ketan\github\pdffix_objectedit_deps\oe1`, MuPDF 1.28.7 and the unchanged
Ninja compile/link pools (4/1). Only the development probe was rebuilt.

The [original Stage A report](OE3A_SPOT_TINT_FEASIBILITY.md) and the original
fixture and assertions remain in place. `oe3a_spot_tint_probe.exe
--inherited-form` still exits **1** on the original preservation assertion.
The positive control exits **0**. The new `--stage-a1` matrix exits **0**
when it reproduces the failure, verifies the controls, and demonstrates
the expected preflight decisions.

## Root cause and original evidence

In the original fixture, page 1 ends with:

```pdf
q /S1 cs 1 scn 70 70 30 30 re f 1 0 0 1 130 70 cm /F Do Q
```

The filter emits `.65 scn` before the direct rectangle. Nothing sets a
different fill between the rectangle and `/Xo1 Do`. The Form paints `0 0
30 30 re f` without choosing a colour, so the renderer uses the caller's
effective fill. Both paints were at 100% before filtering and 65% after.
An ordinary Form's local resources define names; they do not initialize
its fill or stroke. The scanner observed the actual Form fill at
`(130,120)` in top-left page coordinates: tint `1.000 → 0.650`,
`op=0`, `OPM=0` and alpha `1.00` on both sides. The Form has no graphics
state operators before that paint, so this is also the caller state
consumed at `Do`.

| Candidate cause | Before/after evidence |
| --- | --- |
| Form stream edit | Same 14 decoded bytes on both sides; the Form dictionary and recursively resolved resource digest match. |
| Page resource reconstruction | Page colour aliases change `/S1` and `/S2` to `/CS1` and `/CS2`; the Form alias changes `/F` to `/Xo1`. Both Form aliases, and the annotation appearance, point to `5 0 R` in this fixture. Rewriting can legitimately renumber PDFs; reference relationships matter. |
| Alias-driven appearance change | A separate run through the same filter with no tint rules reserializes the page but produces byte-identical RGB and every process and spot plane. |
| Shared Separation mutation | Colourant, alternate, function references and definitions match. An independent fixture also shares one indirect Separation array between page and Form: both uses still share one reference after save, and the Form's explicit 100% tint is unchanged. |
| Alternate or tint transform modification | Both original alternates remain `/DeviceCMYK`. The Type 2 dictionaries match, including the exponent `2`; the Type 0 dictionary and all 16 decoded bytes match. The page 2 same-name definition still points to its own function. |
| Graphics-state reconstruction | Page streams were reserialized; the filter re-emits colour-space selection with tint operands. ExtGState dictionaries match, including `OP`, `op`, `OPM`, alpha and blend mode. Reopened paints retain scan-visible OP/OPM, alpha, bounds and stroke width. The changed state consumed by the Form is the effective fill tint. |
| Unexpected filter traversal | `pdf-clean.c:pdf_filter_resources` returns immediately for `recurse=0`. `pdf-op-color.c:pdf_color_Do_form` takes the copy-and-rename branch and forwards `Do`; the fixture reports only the five page tint settings changed. At **render** time, `pdf-op-run.c:pdf_run_xobject` saves the caller's current state, applies the Form transform and clip, then interprets its stream in that state. The filter's traversal restriction does not affect this rendering behaviour. |

The original Form and neighbouring direct-fill samples both drop
**255 → 165**. At a 220 × 220 raster, all four process planes are
byte-identical on both pages. On page 1, 3,640 pixels change on `OE3A Spot`
(including the 900-pixel excluded Form), 1,600 on `OE3A Stream Spot` and
5,240 in RGB composite. On page 2, only 1,600 `OE3A Spot` and RGB pixels
change. Its other 100% definition remains at full tint. Decoded streams,
resource references, function bytes, observations and per-plane counts
are in [`form_isolation_matrix.log`](../../spikes/evidence/oe3a_stage_a1/form_isolation_matrix.log).

## Independent fixtures and expected results

The new fixtures do not use the original fixture geometry. A 12 × 12 fill
and a 12 × 4 stroke give 192 target pixels per page at one pixel per point.
Each caller-dependent Form adds a separate 12 × 12 region. Expected PDFs
are independently authored from those rectangles, with the desired
tint and an explicit original tint at affected Form invocations for the
isolated reference. A second authored reference predicts the unguarded
filter outcome. The probe compares complete plate buffers by name and the
MuPDF RGB composite pixel-for-pixel to these references. It also checks
numeric centre samples (100% = 255, 65% = 165 in this renderer, 40% = 102),
unchanged non-target planes, resource definitions, observed graphics state
and source hashes. It never uses a rewritten PDF as its own reference.

| Fixture | Form plate centre, diagnostic before → after | Preflight |
| --- | --- | --- |
| Direct page content | No Form; fill and stroke `255 → 165` | Accept |
| Explicit internal spot | `255 → 255` | Reject (conservative) |
| Inherited caller tint | `255 → 165` | Reject |
| Indirect Separation shared by page and Form | `255 → 255` | Reject (conservative) |
| Same colourant, different Form definition | `255 → 255`; different alternate transform retained and checked in RGB | Reject (conservative) |
| One Form invoked at 100% and 40% | `255 → 165`, `102 → 102` | Reject |
| One Form referenced from two pages | `255 → 165` on both pages; shared reference retained | Reject on page 2, before editing even the Form-free page 1 |
| Nested, inherited Form | `255 → 165` in the inner Form | Reject |
| Direct fill isolated inside `q/Q` | `102 → 102` in the Form after `Q` restores the caller tint | Reject (conservative) |
| Unrelated process and spot art, two pages | No Form; Cyan centre 127 and unrelated spot centre 102, with identical whole planes | Accept |

The lab applied the unguarded filter to rejected cases **only** into a
separate diagnostic path. The guarded path rejected all eight Form cases
with a page number and resource name before any rewrite call, with no
candidate file. Four of those cases were unsafe and four were safe on the
authored comparison but conservatively declined. The unchanged original
failure was also rejected before rewriting. The two supported cases
matched the intended output; no false acceptance was found in this
matrix. Additional fail-closed controls rejected an inline stencil, a
conflicting page-level Separation definition, and a font supplied through
ExtGState, all before output.
These counts describe the authored fixtures only, not a PDF corpus.

## Safeguards and supported boundary

- **A — qualify the whole input as Form-free. Recommended.** Check all
  pages' effective resource dictionaries before adding a pending rule.
  This covers inherited page-tree resources through `pdf_page_resources`,
  rejects a Form even when the guard cannot prove its invocation, and
  handles a conflict on a later page atomically. It avoids both Form
  traversal and uncertainty over which pages or invocations a tint can
  reach. It is useful for Form-free vector artwork such as spot swatches
  and simple vector print artwork. Its applicability to arbitrary
  exported PDFs was not measured.
- **B — selectively detect inherited-colour dependencies.** The same
  resource, same name and local resource presence are all insufficient
  predictors. A precise check must track fill and stroke state and its
  callers through `q/Q`, multiple invocations and nesting, and prove that
  each excluded paint overrides the relevant state before use. The
  matrix shows where this could reduce false rejections; it does not
  qualify such an analyser. The recommended guard conservatively
  rejects possible dependencies instead.
- **C — restore original colours around `Do`.** The authored isolated
  reference demonstrates the effect of an explicit reset for these
  simple inputs. The existing colour callback has no `Do` notification
  or paint role; it receives the resolved PDF colour-space object and
  components. By `Do`, the output processor has already received the
  rewritten value. Safe restoration would need a separate interception
  layer with original and rewritten fill/stroke provenance, correct
  resource alias resolution and state restoration across nested
  operators. There is no demonstrated safe insertion point in the
  authorized filter path. This option was evaluated, not implemented.
- **D — defer outside the qualified profile.** Keep Form-bearing and
  other unsupported documents in this category. If the vector-only
  boundary is not useful to the owner, defer OE-3A as a whole.

The demonstrated acceptance boundary is **direct vector fills and strokes
in a Form-free document**, including multiple pages and other process or
spot path artwork, with one exact, unambiguous ordinary Separation
definition and a DeviceCMYK alternate. The prototype preflight also
rejects non-profile resource categories, default colour spaces, page
groups, annotations, soft masks, ExtGState keys outside the tested
overprint/opacity/blend subset, inline images and repaired or unreadable
content. Fonts (including direct text), XObjects, patterns,
shadings, DeviceN, `/All` and `/None` are outside this profile. This
investigation does not qualify real-world special inks, the entire
colour/state/PDF syntax envelope, or partial processing of an otherwise
unsupported document.

## If production is separately authorized

Use a read-only, whole-document admission check tied to the source
revision before enabling Apply and revalidate at preview and Save As.
Bind each rule to the exact Separation and validate sample and destination;
reject ambiguous definitions and any unsupported resource or operator
before appending a pending rule. Keep `recurse=0` and the existing
prepare/reopen/verify/publication lifecycle, including source identity
and no-overwrite checks. Verify the actual eligible paint, graphics state,
resource identity and excluded content against the source before
publication. The production patch would need its own input validation,
staged verifier, normal-entry-point checks and qualification; the probe
does not supply those. Advertise the operation as replacing a tint
throughout a **qualified Form-free vector PDF**, and explain the first
unsupported page/resource to the user.

## Regression verification

- The existing Release binaries passed **39/39** in a new serial CTest run,
  including OE-3 core/UI, scanner, image, workspace and accessibility tests.
- The standalone rendering regression passed **23/23** approved cases,
  including the legacy spot-to-CMYK Before/After case; the reference checksum
  is unchanged. No production replacement, rendering or conversion code was
  rebuilt or edited for this investigation.
- `local_ctest.log`, `render_goldens.log`, `golden_sha256.log` and
  `spike_exit_codes.log` are in the [evidence directory](../../spikes/evidence/oe3a_stage_a1/).

**Stop for owner review.** The original general-scope Stage A NO-GO
stands. The Stage A1 GO recommendation concerns only the narrower
admission boundary above.
