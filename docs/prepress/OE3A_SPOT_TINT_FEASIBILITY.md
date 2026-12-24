# OE-3A Stage A: Separation tint-replacement feasibility

**NO-GO.** The MuPDF colour filter can preserve the original Separation
definition while changing its tint. It cannot isolate the change from a Form
that paints with that same tint inherited from the page's graphics state.
Production spot-tint work stopped at the gate.

## Release probe

The development target `oe3a_spot_tint_probe` authors two variants of a two-page
PDF. It filters page content with `pdf_filter_page_contents` and
`pdf_new_color_filter` (`recurse = 0`), saves, reopens, and extracts spot
and process planes. Its callback matches the exact PDF colourant name and a
structural hash of the Separation array, including the decoded bytes of a
stream-backed tint transform.

| Check | Control | Inherited Form paint |
| --- | --- | --- |
| Direct Separation tint | 100% → 65% fill and stroke; sampled-function spot 100% → 50% | The direct fill sharing its colour setting with the Form invocation changes 255 → 165 on the spot plate |
| Colour-space definitions | Colourant, DeviceCMYK alternate, nonlinear Type 2 and stream-backed Type 0 definitions match after reopening | Same |
| Graphics state | ExtGState dictionaries match; fill and stroke plate samples agree with the authored constant alpha within the probe's tolerances | Same dictionaries |
| Excluded streams and source | Form and annotation appearance decoded bytes, Form Separation definitions, and source PDF hash match | Same |
| Rendered separations | All four process planes match byte-for-byte, and spot changes are confined to the intended regions | Excluded Form centre changes **255 → 165** on the same spot plate |
| Same-name collision | Two different definitions detected; the explicitly qualified rewrite leaves the other definition's 100% paint at 255 | Same structural qualification used |

The collision test demonstrates detection and exact-definition matching. It
does not qualify a production path for rejecting an ambiguous user sample.

## Why the Form changes

The failing variant writes `/S1 cs 1 scn`, paints a direct rectangle, then
executes `/F Do` within the same graphics state. The Form has its own
`/Resources` dictionary and paints a rectangle without selecting a colour
inside its stream. Both rectangles therefore consume the same page setting.
The filter callback sees and changes that setting once, affecting both
consumers. `recurse = 0` prevents rewriting the Form's stream; it does not
reset graphics state at `Do`. Preserving resource definitions and comparing
decoded streams are insufficient to certify that excluded artwork is unchanged.
The existing check for Forms without local resource dictionaries would not
catch this fixture.

Any future feasibility pass needs to demonstrate that a page tint shared
with excluded content is isolated or rejected before publication. This
probe does not qualify a narrower product scope.

## Reproduce

From the configured Release build with MuPDF 1.28.7:

```powershell
cmake --build D:/ketan/github/pdffix_objectedit_deps/oe1 --target oe3a_spot_tint_probe --parallel 1
& D:/ketan/github/pdffix_objectedit_deps/oe1/oe3a_spot_tint_probe.exe
& D:/ketan/github/pdffix_objectedit_deps/oe1/oe3a_spot_tint_probe.exe --inherited-form
```

The control exits `0`; the inherited-paint variant exits `1` on the
preservation check. Captures are `stage_a_probe.log` and
`stage_a_inherited_form.log` under
`spikes/evidence/oe3a_spot_tint_replacement/`.
