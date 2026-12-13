# Ink component inspection semantics (OE-2)

## Baseline and audit

Starting commit `e4d254a`, clean `feature/object-ink-editing`. Owner confirmed
exclusive coding ownership of this worktree and accepted OE-1/OE-1A in the
OE-2 authorization. Prior research remains closed: no source-operator join,
selected-object rewrite, or M1C/M2–M6 resumption.

Audited the configured MuPDF headers/source at `C:\src\mupdf` (1.28.7) and
the configured linked libraries in `phase8_4b_mupdf_final_libs`. Runtime
version and real callback fixtures are checked by the OE-2 scanner tests.
No shared dependency is modified.

Configured `libmupdf.lib` SHA-256:
`8FAD25BCDBCBEFA31690C3BD986B340C9CAF91F2960CDF70518C237C5BCA814A`.
Runtime context creation enforces the MuPDF version check, and real
callback tests explicitly require the linked engine's 1.28.7 version.

| Existing API | Available / boundary |
|---|---|
| `ObjectScanner::fetchColor` | Callback component array and runtime colour-space family; legacy names limited to 63 bytes and description to 95 bytes |
| `fz_colorspace_n/colorant/name` | Component count and ordered decoded names; callbacks expose runtime spaces, not PDF resource/operator addresses |
| `fz_colorspace_is_device/is_icc` | Distinguishes device from ICC-backed spaces; calibrated spaces may become ICC-backed; original PDF subtype not always recoverable |
| `pdf-colorspace.c::load_devicen` | Separation and DeviceN use the same runtime family; NChannel attributes not retained here; names alone do not identify a definition |
| `pdf-op-run.c` | Passes current material to fill/stroke callbacks; patterns may produce nested paints; text can be buffered; combined B produces two observations |
| OE-1 metadata | Effective OP only for the observed paint channel; OPM shared; no opposite-channel inference |
| `ObjColor::cmyk/rgb` | Converted display equivalents, never original ink components |
| `PageSeparation::planes` | Existing current-page rendered ink inventory; not complete document-wide inventory |
| `CmykDisplayTransform` | Existing immutable ICC display lookup; no new conversion algorithm required |
| Phase 7 image metadata | Pixel dimensions/PPI/space, not a uniform ink sample; JPX guards/cancellation unchanged |
| Properties/workspace | Existing validated context, stable size hints, scroll area and dock; no new dock or inventory scan |

## Provenance boundary

OE-2 describes **observed MuPDF paint-callback components**, not exact
unmodified PDF lexical operands, source-resource locators or physical ink
coverage. The interpreter may clamp malformed operands or substitute spaces
before a callback. Invalid values reaching the inspector are rejected.
Callback metadata cannot retrospectively detect every source-level repair.

Native observed components, alternate-derived display RGB/CMYK, individual
ink identification swatches, and rendered composite pixels are separate
concepts. No display conversion is reversed into a printing tint.

Named-space compatibility requires the same retained runtime definition
within one scan, not merely equal names. Numeric identity tokens are
scan-local and meaningful only with the OE-1 context. No MuPDF pointer is
exported in a snapshot. Exact names are copied while valid. Retained runtime
colour-space references live only for the scan and are released on cleanup.

## Implemented qualification boundary

Production `scanObjects` deliberately disables ICC during the object pass
to preserve the accepted scanner-equivalence baseline. ICCBased/Cal* may
therefore reach the callback as a substituted device space. OE-2 does not
change that policy. A displayed DeviceCMYK is explicitly **observed**;
its original PDF source subtype is not asserted. Indexed may likewise
arrive as expanded native base components. These transformations preclude
claims about an original profile, resource, index or lexical operand.

The exact canonical process names are independently confirmed in MuPDF
1.28.7 `colorspace.c::fz_colorspace_name_colorant` (lines 580–583):
only exact `Cyan`, `Magenta`, `Yellow`, `Black` set its process flag.
OE-2 uses that exact case-sensitive boundary for observed DeviceN and
Separation. A
`cyan` or an RGB-looking alternate is not a verified process component.
Duplicate canonical components or any invalid value withdraw the sum.

- Explicit observed DeviceCMYK: four present components including zero;
  nominal sum C+M+Y+K, never measured final TAC.
- Separation/DeviceN: ordered, exact names and native tints; exact reserved
  process names are classified as process, including a one-component
  Separation (without fabricating a complete CMYK sum); special All/None
  explicitly labelled. No ordinary-spot interpretation of All/None.
- DeviceN process classification only for exact canonical process names
  under the audited subtractive runtime semantics; no fuzzy/case-insensitive
  matching. Process sum requires all four unambiguous components.
- ICCBased/calibrated, Lab, RGB, Gray and Indexed: native observation only;
  no manufactured process ink percentages. DeviceGray is not a verified K
  plate. NChannel source subtype is unavailable.
- Images/masks/shadings: no uniform tint inspection or pixel sampling.
  Pattern child paints are observations, never a uniform source-pattern tint.
- Absent, present-zero, known, mixed, mixed-presence, unknown, unsupported and
  not-applicable remain distinct. Multi-selection never averages values.

Implementation qualification, measurements and remaining limitations are
recorded in `OE2_INK_COMPONENT_INSPECTOR_REPORT.md` as gates complete.

The real inventory adapter supplies its page index; a mismatch with the
current selection page rejects the snapshot. Inventory names are not
component-definition identities. Original component indexes are retained
even when process rows are presented in canonical C/M/Y/K order. Native
named components retain stable observation order; inventory-only extras
follow cached inventory order.
