# OE-3A restricted spot tint replacement

## Decision and scope

**GO for owner visual acceptance of the restricted, Form-free vector
profile below. NO-GO for general document-wide spot replacement,
including PDFs with Form XObjects.** The implementation is complete and
fully qualified; owner review is the remaining gate. No broader boundary
was enabled. Stage A proved that an unchanged Form stream can still render
a different tint (255 → 165) by inheriting the changed page colour, and
Stage A1 isolated that cause and established the conservative
whole-document admission boundary used here.

The existing Replace Matching Colour dialog supports Process CMYK and
Spot tint samples without changing the read-only Properties inspector.
A sample selects the mode: mixed process/spot selections stay in Process
CMYK mode, and a uniform Separation with differing tint values across the
selection reports "Mixed source paint" rather than a document-eligibility
reason. The Spot tint mode changes an explicit tint of the same ordinary
Separation for direct path fill, stroke or combined paint. It includes
qualified multi-page and multi-stream input. It does not offer new inks,
substitution, DeviceN, current-page scope, direct text, or automatic
flattening/conversion. See [the profile and matching semantics](SPOT_TINT_REPLACEMENT_SEMANTICS.md).

## Eligibility and publication

- `core/SpotTintReplacement.cpp` verifies every effective page resource
  dictionary, including page-tree inheritance and indirect references.
  It validates the known resource graph, resolves and fingerprints
  Separation definitions, and uses MuPDF's own content interpreter for
  explicit tints, save/restore state and unsupported operators. Unexpected
  resource types, unsupported consumers, parser diagnostics, unknown
  dependencies or unresolved values fail closed. A Form resource yields
  the page number and alias even if nobody invokes it.
- The dialog uses one qualification snapshot against the opening Before
  document and revisions. Numeric edits do not scan the PDF. Apply
  rechecks document/selection/preview revisions and source identity, then
  the core revalidates the qualification before accepting the pending
  rule. Earlier rules take precedence without cascading; a fully covered
  duplicate is not appended.
- The core requalifies the source for both preview and Save As. Each
  Spot tint rule carries the exact resource definition and source SHA-256.
  The Windows source handle denies concurrent writing and deletion during
  the applicable rewrite and publication. Mixed qualified CMYK and
  Spot tint rules share a single nonrecursive pass on original settings;
  legacy spot-to-CMYK is a separate pass.
- The filter changes only the matching tint operand. It can rename
  resource aliases, but omitted unused spot and ExtGState resources
  are retained. This is necessary to preserve blank spot planes and
  their ink identities. The staged verifier reopens the PDF and
  independently audits expected explicit tints, per-page definitions,
  ExtGState definitions and uses, and scanner-visible paint, path geometry,
  alpha, stroke width, OP and OPM. Save As also runs the existing page-box
  and content checks. A staged output with correct structure but unchanged
  source tints fails the tint check.
- The existing no-replace publication transaction handles collision,
  cancellation and cleanup. Source bytes are checked by SHA-256 and
  remain unchanged. The publication test inserts a competing file at
  commit and verifies its bytes survive.

## Qualification fixtures

`oe3a_restricted_test` builds independent source and expected PDFs. They
cover direct and combined paths, nested `q/Q`, overprint on and off,
OPM 0 and 1, constant opacity, process overlap, two pages, split content
streams, and indirect inherited resources. The ink fixtures include
case-distinct `Opaque White`/`opaque White`, `Varnish`, and escaped
`Die#Line`, with sampled Type 0 and nonlinear Type 2 definitions.
Exact, inside, boundary and outside samples exercise the tint tolerance.
`0 → 37.5%`, `20% → 0` and fractional tint replacements retain the
original operations and named resources.

All process/spot planes and composites are compared to the authored
reference. The target-ink changes are confined to the authored regions;
unrelated inks and process plates are byte-identical in the fixture. Blank
spot plates on page 2 remain present. The RGB PDF render is also compared
independently from the UI-style plate compositor. White, varnish and
die-line results qualify these **PDF paint semantics**, not opaque
underbase coverage, physical substrate, varnish sheen or downstream RIP
behaviour.

| Plane | Changed pixels, page 1 | Changed pixels, page 2 |
| --- | ---: | ---: |
| Cyan, Magenta, Yellow and Black | 0 each | 0 each |
| `Opaque White` | 1,080 | 528 |
| `opaque White` | 0 | 0 |
| `Varnish` | 144 | 0 |
| `Die#Line` | 104 | 0 |

Each staged plane and each composite matches the authored output
byte-for-byte. The white changes include the overprinted fill/stroke and
both zero-tint transitions; the varnish and die-line changes occupy only
their rectangle and stroke, respectively.

The production gate refuses conflicting Separation definitions and
unsupported patterns, shadings, XObjects, inline images, soft-mask or font
state, malformed or missing resources and implicit tint paint. The nine
Form fixtures (all eight Stage A1 variants and the original Stage A
failure) run through actual admission, rule creation, preview staging and
Save As entry points. They leave no output. The unguarded Stage A witness
continues to fail its preservation assertion by design.

## Verification and evidence

Evidence: [`spikes/evidence/oe3a_restricted_spot_tint/`](../../spikes/evidence/oe3a_restricted_spot_tint/).
The approved `testdata/golden/render_hashes.txt` SHA-256 is
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`
before and after the work, in both checkouts. The Ninja pools are compile 4,
link 1 in both build trees.

- Local worktree (`de78aae`, Release, `D:\ketan\github\pdffix_objectedit_deps\oe1`):
  full build exit 0, serial CTest **42/42** (39 existing + 3 new OE-3A),
  rendering regression **23/23**, scanner equivalence **10,634 checks,
  0 failures**. Executable SHA-256
  `367965E7311397D290FE9A93AD9B601C4D50D6ADF5DE35315223B15965EF015E`.
- Fresh detached checkout (`de78aae`, Release,
  `D:\ketan\github\pdffix_objectedit_deps\oe1\oe3a_fresh_build`): configure
  and build exit 0, serial CTest **42/42**, goldens **23/23**, scanner
  equivalence **10,634 checks, 0 failures**, same golden checksum.
  Executable SHA-256
  `2361ED9C88B965B0C3229D5C55477EC73AE08856A6E92752B14A5C01BD17469A`.
- Stage A/A1 regressions: the unguarded probe still fails the original
  inherited-Form preservation check (exit 1 by design), the positive control
  and the Stage A1 matrix pass, and all nine Form fixtures are refused
  through production admission, rule creation, preview staging and Save As.
- The suites first caught two real dialog regressions, fixed in
  `6c40ac0` and `de78aae`: mixed process/spot selections stay in Process
  CMYK mode, and a uniform Separation with differing tints reports
  "Mixed source paint" before any eligibility reason.

`core.log` records single-run qualification (10 ms) and verified Save As
(49 ms) on the two-page fixture. `ui.log` measures 100 locale-aware draft
edits (0.5 ms); that edit loop performs no source I/O. These are local
fixture measurements, not corpus or large-document performance claims.

## Owner visual acceptance checklist

1. Open a Form-free vector spot PDF. Select a path fill or stroke on
   Before. Confirm Spot tint mode shows the exact ink and source tint.
2. Enter a fractional tint with the locale decimal separator, then test
   `0%`; malformed input must disable Apply. Confirm non-target rows
   are read-only and cached ink swatches are identified as such.
3. Apply, then select After and inspect the target, process and unrelated
   spot plates. Return to Before; confirm the original tint and unchanged
   canvas position/zoom. Reapply the same sample and confirm only one
   equivalent pending rule is present.
4. Test a file with a Form using the same colourant. The original tint
   remains inspectable; Apply is disabled with a page/resource reason.
5. Tab through the Light, Dark and System dialog, check keyboard focus,
   Cancel/Escape and presentation at the desktop DPI in use. Automated
   captures in `ui/` use Qt offscreen; real desktop DPI and screen readers
   still require owner review.
6. Save to a new file and reopen it. Confirm the expected tint and original
   named plate; a previously occupied output pathname must be refused.
   Confirm Process CMYK and the separate explicit legacy conversion still
   behave as expected.

## Remaining limitations

- Direct text is refused by the profile even when a font supplies no
  visible paint; text support needs separate authorization.
- Only qualified Type 2 exponential and Type 0 sampled transforms are
  admitted; other function families are refused, not rewritten.
- Real-world special-ink coverage, substrate interaction and downstream
  RIP behaviour are not claimed by this feature.
- The profile rejects whole documents containing one unsupported
  resource; it never partially processes a rejected file.
- Offscreen captures do not establish real-desktop DPI or screen-reader
  acceptance.

## Recommendation for OE-4

Leave OE-4 unstarted. Accept or decline the restricted OE-3A profile
first. Any later overprint or broader colour-editing proposal should have
its own authorization and proof gates; Stage A1 did not qualify Form
isolation or graphics-state editing.
