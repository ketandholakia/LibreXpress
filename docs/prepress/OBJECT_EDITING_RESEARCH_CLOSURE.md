# Selected-object identity research — closed

**Decision (2026-12-13): NO-GO for selected-object PDF rewriting.**
The owner accepted the bounded M1B result and closed this identity
investigation. No M1C or resumption of M2–M6 is authorized. Read-only
inspection and existing **colour-value / document-wide** modification paths
may be planned under separate OE gates; none changes the meaning of an
object selection into a source-operator address.

## Checkpoint and protected baseline

- Worktree `D:\ketan\github\pdffix_objectedit`; branch
  `feature/object-ink-editing`; starting HEAD
  `1cb14f647c55f5e6b99e0a8890ba8f09b45ac019`; clean at checkpoint.
- Unmodified `testdata/golden/render_hashes.txt` SHA-256:
  `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
- Existing independent Release build 225/225, CTest **32/32**, golden
  **23/23** (including scanner equivalence) are documented in
  `spikes/evidence/object_editing_m1a/BASELINE.md`. Not rerun for a
  docs-only planning change.
- All M1/M1A/M1B reports, fixtures, code, negative cases and history are
  retained unchanged:
  `OBJECT_EDITING_FEASIBILITY_REPORT.md`,
  `OBJECT_EDITING_M1A_REPORT.md`, `OBJECT_EDITING_M1B_REPORT.md`,
  `OBJECT_IDENTITY_ARCHITECTURE.md`, and `spikes/evidence/object_editing*/`.
  The initially unsafe M1A candidates and the corrected M1B Windows
  filename collision remain described in their evidence records.

## Why the gate did not pass

M1: scanner IDs are post-filter paint observations, not source addresses.
M1A: synchronous path callbacks and invocation ordinals provide
candidate correlations, but no exact PDF operator token/member location;
clipping and malformed operands exposed false candidates. M1B:
MuPDF 1.28.7's lexer located exact decoded-stream paint tokens in a
restricted fixture grammar (9 accepted, 9 rejected, two stable runs, zero
wrong accepted lexical addresses **within that set**); it did **not**
establish a same-run source event → processor → device → production scanner
join. In particular, MuPDF concatenates `/Contents` members while the
experiment tokenized members independently, so graphic-state/operand
continuity is not proven. Clipping, unsupported constructs, shared-Form
invocations and buffered text remain independent hazards. A combined
`B` maps one source instruction to fill and stroke observations. Equal
colour, bounds, count or order cannot repair a missing provenance join.

## Reopen criteria (new owner approval required)

Only reconsider if a bounded independent design proves exact per-member
source operator token/ordinal and full cross-stream graphics-state
continuity, establishes **same-run** correspondence through the production
scanner without ambiguous or missing callbacks, distinguishes channel and
Form invocation/resource isolation, and fails closed on clipping,
malformed, nested/unsupported content. Require adversarial negative
fixtures, repeated scans, untouched other uses, expected separation
planes and unchanged approved goldens before any rewrite spike. Text,
DeviceN and Forms have separate gates. No inference from lexical success
alone; no implicit restart of M1C or M2–M6.

Practical replacement roadmap:
`OBJECT_PROPERTIES_AND_INK_MANAGEMENT_PLAN.md`; visual interaction spec:
`INK_COLOUR_EDITOR_UI_SPEC.md`. This closure is a planning record, not
permission to ship or change product behavior.

**OE-1 follow-up (separate track):** read-only properties toolbar implementation
is recorded in `OE1_OBJECT_PROPERTIES_REPORT.md` for owner acceptance.
It observes scanner paint properties, not editable source operators.
The selected-object rewriting NO-GO and the M1C/M2–M6 stop remain in force.
