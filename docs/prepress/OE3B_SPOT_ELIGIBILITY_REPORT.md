# OE-3B — ordinary fonts and spot replacement eligibility

**GO for owner visual acceptance within the qualified ordinary-font
boundary.** General spot replacement with Forms or Type 3 fonts remains
NO-GO. No OE-4 work was started.

## Finding

The owner-observed `/Font` refusal was an admission-profile restriction,
not a demonstrated ordinary-font rendering defect. At the accepted
`7aaeacb` baseline, `checkResources` allowed only `/ColorSpace`,
`/ExtGState` and `/ProcSet`. It therefore rejected even an unused `/Font`
dictionary before inspecting its contents. Independently, the audit
processor rejected `BT` and `ET`. Both restrictions came from the initial
Form-free-vector proof boundary.

Effective page resources are obtained with `pdf_page_resources`, so the
same rejection applied to resources inherited from the page tree and
indirect dictionaries. An ordinary font renders glyph outlines using the
page's text paint state; its font program is not a PDF content stream.
Changing a page's explicit matching Separation tint therefore intentionally
affects ordinary text using that tint, just as it affects direct vector
artwork. This differs from excluded Forms and Type 3 glyph programs.

## Feasibility gate before production changes

Commit `c007e6a` added the unguarded development experiment and captured
`feasibility_before_activation.log` before changing production eligibility.
It qualified unused fonts, standard Type 1, embedded TrueType, Type 0 with
CIDFontType2, process text, spot text, and render modes 0–7. Additional
production tests cover inherited resources, `TJ`, quote operators,
character/word spacing, text matrices, leading, rise and horizontal scale.
The source and expected outputs are separately authored PDFs; the
replacement filter is never used to generate its own expected output.

For each positive fixture the experiment compares:

- All process and spot raster buffers against the authored output.
- RGB composite rendering against the authored output.
- The entire resolved font object graph, including descendant fonts,
  descriptors, widths, encoding and all decoded embedded program bytes.
- Structured text content, per-character origins/quads/sizes and font
  names against the source; structured text including colour against
  the authored output.
- Reopened paints, bounds, font size, stroke width, alpha, OP and OPM.
- Original source SHA-256 before and after.

The text fixture spot name is `PANTONE 485 C` with a visible red process
alternate, so the RGB comparisons measure actual colour changes rather
than a white-on-white image. Process plates remain byte-identical for
these authored fixtures; expected changes occur only on the spot plane
and its composite representation. Per-fixture changed-pixel counts are
recorded in `font_production.log` and `font_feasibility.log`.

### Type 3 negative controls

Type 3 fonts remain rejected whether used or unused and whether their
glyph program appears self-coloured or inherits the caller's colour.
An unchanged CharProc in the inherited fixture changes from 255 to 165
on the named plate when the caller's tint changes from 100% to 65%.

MuPDF's `pdf_run_d1` marks the device as a glyph mask; its colour
callbacks ignore colour changes inside that mask. The separate `d0`
control uses its own process colour and leaves the named plate unchanged.
Neither observation justifies accepting Type 3: both execute PDF glyph
programs that the page-stream audit cannot completely inspect.

## Production boundary

| Font resource | Disposition |
| --- | --- |
| Unused qualified ordinary font | Admit and preserve the full definition |
| Standard base-14 Type 1 | Admit after loading and complete resource inspection |
| Embedded TrueType | Admit only with a resolved `/FontFile2` stream |
| Type 0 | Admit only `/Identity-H` with one embedded `/CIDFontType2` descendant |
| Type 3 | Reject even if unused, including self-coloured `d0` glyphs |
| Unknown subtype, missing program, unresolved font, failed loading | Reject with page, resource name, subtype/selection and reason |

Other Type 1 programs, CFF/OpenType, CIDFontType0 and vertical CID
encodings are not qualified by this experiment. The positive embedded
fixtures use the installed Windows Arial TrueType font, read at runtime
without distributing it; `fixture_font_sha256.log` identifies the exact
test font. The baseline build is already Windows-specific.

The admission pass still rejects Forms, unsupported patterns/shadings,
images, masks, annotations, optional content, unsupported colour spaces,
ambiguous Separations and incomplete inspection. Tint-function
qualification is unchanged (bounded sampled Type 0 or exponential Type 2).
Removing the blanket `/Font` restriction does not promise eligibility for
every label PDF or the owner's particular file, which has not been
provided for inspection.

## Safety and verification architecture

All effective `/Font` resources, not just those referenced by `Tf`, are
resolved, subtype-checked, loaded and fingerprinted. Type 0 descendants
and embedded programs are inspected through their indirect references.
Unexpected `/Resources` or `/CharProcs` on an ordinary font/descriptor
are refused. Resource depth, node counts and font-stream bytes are bounded;
limits reject the operation rather than yielding a partial result.

The page audit now tracks balanced text objects, font selection and
render mode in saved graphics state. It checks the appropriate fill
and/or stroke channel for an explicit Separation tint at text paints.
Modes 4–7 retain their original text-clipping behaviour. The staged
verifier compares font definitions and text operator traces—including raw
strings, spacing arrays, matrices and state operands—as well as the
existing paint/geometry/graphics-state checks. Unused font definitions
are retained on rewritten pages, just like unused spot declarations.
Existing CMYK and legacy conversion semantics were not changed.

Diagnostic examples:

```
Page 1: Font /F4 (Type3): glyph programs may inherit changed colour state; Type 3 is not qualified.
Page 1: Font /Nope (Tf): unresolved or unqualified font selection.
Page 1: Font /Odd (Unknown): unqualified font subtype.
Page 1: Font /Broken (TrueType): embedded TrueType FontFile2 is missing or unresolved.
```

## Dialog adjustment

The Spot tint dialog now opens at a compact height, aligns its content
at the top rather than allocating a large bottom stretch, and places the
unsupported reason directly beneath the tint entry. Apply/Cancel remain
outside the scrollable content. Existing Light/Dark/System,
keyboard-focus, read-only inventory and canvas-stability tests are retained;
the UI fixture now includes normal Type 1 label text.

## Verification and owner acceptance

The baseline was `7aaeacb`, with 42/42 tests, 23/23 rendering goldens and
10,634 scanner checks. The approved golden reference remains
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
The local and clean detached Release gates are recorded under
`spikes/evidence/oe3b_spot_eligibility/`; Ninja compile/link depths are 4/1.

| Gate at implementation checkpoint `bda6e1f` | Local | Fresh detached checkout |
| --- | --- | --- |
| Full Release configure/build | Exit 0 | Exit 0 |
| Serial CTest, including the existing 42 targets | 43/43 | 43/43 |
| Rendering golden cases | 23/23 | 23/23 |
| Scanner equivalence | 10,634 checks / 0 failures | 10,634 checks / 0 failures |
| Approved golden reference SHA-256 | Unchanged | Unchanged |
| Generated Ninja pools | Compile 4 / link 1 | Compile 4 / link 1 |

The original nine production Form refusals, Stage A negative and Stage A1
matrix remain intact. The unguarded inherited-Form witness still fails
with exit 1 at the expected preservation assertion. All qualified font
fixtures matched their independent expected results; used and unused Type 3,
unknown subtype, missing embedded program and unresolved font selection
were refused before output.

The executable for owner testing is:

```
D:\ketan\github\pdffix_objectedit_deps\oe1\LibreXpress.exe
```

Local SHA-256:
`DE9F2FD37B94A27A0ADC64023D8E4ADA00F5707335EF695AAB94A536968BC54F`.
The fresh executable hash is
`80115829090773F624134B5E1DB39235FABEA373E9044AA0859EF8C4EE32E950`;
both underwent the same regression suite. Fresh source/build paths and
checkpoint are recorded in `fresh_provenance.log` and `fresh_ninja_pools.log`.
The six compact-dialog and Before/After captures are under `ui/`.
One measured offscreen run took 0.53 ms for 100 tint edits, with no
document inspection on each edit; this is not a large-document latency claim.

Owner review:

1. Reopen the original packaging PDF and sample the 100% PANTONE tint.
   Ordinary fonts alone must no longer cause the generic `/Font` refusal.
2. Review any remaining unsupported-resource or tint-function reason;
   the font refinement does not bypass another failed qualification.
3. In an eligible file, replace the tint and inspect vector artwork and
   same-ink text in After. Process text and unrelated plates should remain
   unchanged except for the authored overprint/knockout effects.
4. Confirm the compact dialog, visible buttons, nearby rejection reason,
   Light/Dark appearance and keyboard use at the actual desktop DPI.
5. Save to a new file and reopen it; verify text content, positioning and
   the named plate. Confirm a Type 3 or Form-containing PDF stays refused.

OE-3A/OE-3B visual acceptance remains pending. OE-4 is not started.
