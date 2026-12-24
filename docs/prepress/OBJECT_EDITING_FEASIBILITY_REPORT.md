# Object Editing / Ink Management feasibility report — gate checkpoint

**Status: M1 NOT PASSED; dependent selected-object M3/M4 work stopped.**
This is not an M4 completion report, not M5 specification, and not M6
authorization. Evidence is in `spikes/evidence/object_editing/`. Do not
present untested features as production-supported.

## Repository isolation and baseline

- Original Phase 8 export branch: `phase8-print-export`, approved base
  `f59ba6ad721e186fefe761c98995a6d704eaef0c`.
- Planning package committed separately as
  `fce9e401bfeb730d496de0cedcdf3b86f4c58bcf`.
- Dedicated branch/worktree: `feature/object-ink-editing` at
  `D:\ketan\github\pdffix_objectedit`. No production paths were edited.
- Stable main and unrelated worktrees untouched; QA2 and owner-operated
  application untouched. No merge, push, tag, package or release.
- The existing Phase 8.4C fresh-checkout report records **32/32 CTest** and
  **23/23 golden** cases. The reference file
  `testdata/golden/render_hashes.txt` SHA-256 was independently checked:
  `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
  The independent Release build completed 225/225 steps; its initial
  CTest attempt was 31/32 because Python was absent from the test
  process PATH, then the full retry of the **same binaries passed 32/32**,
  including `export_app_integration_test`. `render_golden_test` passed
  all 23 cases. See
  [`BASELINE.md`](../../spikes/evidence/object_editing_m1a/BASELINE.md)
  for both attempts. No golden hashes were regenerated.

## M1 — operator mapping

Source-reviewed the production Phase 7 image adapter and MuPDF 1.28.7
processor API; see [M1 gate](../../spikes/evidence/object_editing/M1_GATE.md).
Existing adapter identities are for images; paths/text are not attributed
to stream/operator locators and Form xref paths omit invocation ordinals.
Path `B/b` may yield distinct fill and stroke scanner objects; text show
operators and scanner spans need correlation. Clipping can discard callbacks.
Identity by bounds, colours or global scanner ID is explicitly rejected.

| Object class | Read-only mapping result | Selected rewrite |
|---|---|---|
| Simple path fill / stroke | Processor callbacks available, not yet correlated to scanner callbacks and source stream | NO-GO pending M1 probe |
| Combined fill+stroke | Two scanner observations may correspond to one paint operator | NO-GO pending channel correlation |
| Ordinary text show | Multiple show/spans and paint modes not correlated | NO-GO |
| Nested/shared Forms | Existing xref path aliases repeated invocations | NO-GO pending invocation ordinal |
| Type 3, patterns, masks, annotations | Unsupported / unscoped by current adapter | NO-GO |

Deterministic basic PDFs and manifest are produced by
`spikes/object_editing/generate_fixtures.py`. They are not yet an
independent expected-plane or exhaustive scanner equivalence suite.
**The M1 pass criterion was not achieved; stop affected editing work.**
This is a safety gate, not a failure that can be bypassed by accepting
weaker identity.

## M2 — independent source/API investigation

See [Ink / overprint decision matrix](INK_OVERPRINT_DECISION_MATRIX.md).
MuPDF's `/OP` writes stroke and fill, then `/op` can override fill;
`/OPM` is shared. DeviceCMYK component and existing Separation tint
editing are plausible *operand-level* operations but **not yet demonstrated
as safe selected-object edits**. Existing DeviceN component order,
alternate/tint-transform preservation and additional colorants need
more proof. Independent per-ink OP flags do not exist. Display RGB and
converted CMYK are not spot components.

## M3 and M4 — stopped at M1 safety gate

No targeted temporary-PDF rewrite was performed. Therefore no shared-Form
isolation, multi-edit atomicity, source SHA during rewrite, collision/
cleanup, before/after visual or independently expected separation-plane
results can be claimed. No pixel delta, performance/memory or failure
metric for targeted editing exists yet. Existing unrelated test results
must not be presented as M3/M4 evidence.

## Separate feature decisions

| Candidate | Decision at this checkpoint | What would change it |
|---|---|---|
| Read-only selected-object toolbar | Conditional design GO only; no implementation authorized | M5 UI approval later |
| DeviceCMYK selected-object edits | NO-GO now, not intrinsically blocked by advanced DeviceN | M1 locator + dedicated rewrite/plane proof |
| Existing Separation tint edits | NO-GO now, independent of advanced DeviceN | M1 + resource-identity and plate proof |
| Existing multi-spot / combined DeviceN | NO-GO now | M1 + M2 component/resource and plate proof |
| Adding colorants | NO-GO now | Independent resource/tint-transform qualification |
| Whole-fill/stroke overprint and shared OPM | NO-GO now | Effective-state, inheritance and plate proof |
| Per-ink overprint/knockout checkboxes | NO-GO | Faithful encoding + second interpreter and external RIP qualification |
| No-colour paint removal | NO-GO | Combined paint/text/clipping proof |
| Independent overprint-only batch fix-up | NO-GO; not prototyped | Separately scoped M2–M4 proof |

## Recommendation

**Do not begin M5 or M6.** Continue only with an explicitly scoped M1
read-only correlation prototype on the dedicated track, if the owner
wants the gate revisited. Preserve fail-closed policy. A passed baseline
build does not prove identity. If M1 later passes for paths but not text,
investigate DeviceCMYK and existing spot tint editing for paths on their
own gates; do not automatically block them because DeviceN/per-ink OP
remains unsupported.
