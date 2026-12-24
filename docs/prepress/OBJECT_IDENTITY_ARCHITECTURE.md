# M1A — operator identity architectures (development-only investigation)

**Not an implementation specification.** MuPDF source checked at
`C:\src\mupdf`, `FZ_VERSION 1.28.7`. A source-level API opportunity is
not a proven mapping; see `OBJECT_EDITING_M1A_REPORT.md` for actual tests.

## Root cause, not an architectural impossibility

`core/ImageIdentityAdapter.cpp` hooks `op_Do_image`, `op_BI`, `op_Do_form`
and `push_resources` on run processors it owns. It correlates pending
image operators with device callbacks by `fz_image*`, and records form
**xref** paths; it does not hook path paints or text shows. In
`core/ObjectScanner.cpp`, a recorded path/text callback receives an
ordinal `PageObject::id` only after clipping and scanner filters; there
is no source-event or source-stream identity in `PageObject`. One
operator can yield zero, one or multiple callbacks. Repeated invocation
of a Form with the same xref creates the same old form path despite
distinct placement and source `Do` occurrences. These are missing
instrumentation and locator design, not proof that a reliable
instrumented mapping is impossible.

MuPDF exposes `op_S/s/f/F/f*/B/B*/b/b*`, `op_Tj/TJ/'/"`,
`op_Do_form` and graphics-state operations in `pdf/interpret.h`.
`pdf-op-run.c::pdf_show_path` emits fill and stroke device callbacks
for `B/b`; `ObjectScanner` records them independently. Text is deferred:
`pdf_show_text` accumulates text and `pdf_flush_text_imp` can emit
fill/stroke callbacks on a later graphics-state change or at `ET`;
one callback may combine multiple shows/spans. Clipped-out paths have
no scanner object; text render mode 3 paints nothing, modes 4–7 can
clip. A `Tj` event ordinal is not a character/word locator.

`pdf_process_raw_contents` calls `pdf_open_contents_stream` on the
whole `/Contents` object and `pdf_process_stream` on the resulting
stream; `pdf-stream.c::pdf_open_contents_stream` explicitly uses
`pdf_open_object_array` for arrays. When `/Contents` is an array,
an event ordinal does not
identify which member stream contained an operator or whether an
operand/operator crosses a stream boundary. This is a separate
source-stream provenance problem from event-to-device correlation.

## Candidate locator and strict invariants

```text
{
  documentGeneration, sourceSha256, pageIndex,
  container: {kind: PageContents|Form, xrefOrArrayFingerprint},
  sourceStream: {xref, decodedStreamSha256, tokenRange?} | Unresolved,
  operatorSequence, operatorType,
  formInvocationChain: [{xref, DoEventOrdinal, invocationOrdinal}],
  paintChannel: Fill|Stroke|Both,
  callbackOrdinals: [0..N]
}
```

`Both` is an *operator* descriptor; scanner fill/stroke objects retain
separate callback ordinals. A selected callback can refer to the same
paint operator as another callback. Source fingerprint/generation
invalidate locators on any document replacement or rewrite, including
consecutive edits unless the next generation is remapped. Form xrefs
alone are not sufficient: add a per-parent invocation ordinal and the
`Do` event position. Reject unresolved direct resources, array-member
provenance, ambiguous clipping/text callbacks, scan truncation,
annotations, pattern/soft-mask containers, and any missing/duplicate
callback correlation. Never use colour or bounds equality as identity.

## Four architectural candidates

| Approach | Reliability and MuPDF 1.28.7 fit | Isolation potential | Cost / memory / maintenance | Supported classes / failure modes |
|---|---|---|---|---|
| A. Extend Phase 7 image adapter | Shares run-processor wrappers and resource-stack discipline; must add path/text hooks and invocation ordinals; image pointer trick cannot identify path/text. | May provide Form invocation locators but not rewrite by itself. | Medium-high; extra per-operator callback overhead and O(events+nesting) memory; risk altering trusted production scanner/JPX/ICC behavior. Avoid until independent proof. | Paths possible; text deferred; array stream member unresolved. |
| B. Dedicated read-only PDF processor + device observer | Can correlate path callbacks synchronously; counts 0..N and invocation chain while reusing Phase 7 lifetime patterns, without changing production code. | Locators feed later isolated rewrite; Form cloning still separate. | Medium runtime cost of a second scan, memory O(events+callbacks+nesting); maintenance tied to MuPDF 1.28.7 hooks. Tiny-fixture timings cannot predict production throughput. | Preferred M1A candidate for ordinary paths; text requires grouping; hidden/clipped/array ambiguity rejects. |
| C. Content-stream parser with token offsets and invocation locators | Can name decoded stream and token range; must replicate PDF lexical grammar and per-stream concatenation semantics (including cross-boundary operands), avoid unreliable regex. | Strong source edit address when validated against interpreter. | High parser CPU and complexity, memory O(decoded stream bytes) if indexed; security/malformed risk. No measured implementation yet. | Potential page/Form paints; unsupported streams/ambiguous offsets reject. |
| D. Separate editable object representation | Explicit provenance could be created during import, but must mirror PDF graphics state/resource semantics and reconcile device callbacks. | Strong if complete; loses original resource semantics unless carefully modeled. | Very high import/reconstruction CPU, memory O(document paint graph), drift and fidelity risks. No measured implementation yet. | Broad eventual scope but not justified for M1A. |

**Least invasive candidate:** B to establish path event↔callback identity,
with narrowly scoped C only when exact source-stream token provenance is
required. Do not change production adapter/scanner during this experiment.
Qualify A only after B proves semantics; D is out of scope.

The M1A demonstrator's simple whitespace-token allowlist is **not**
approach C: it only rejects syntax outside a small fixture subset, and
does not calculate byte offsets, handle strings/comments, or bind
operators across `/Contents` members. It must never authorize a
production rewrite. The first probe iteration falsely accepted a
text-clipping case and a trailing partial operand; they are retained
as negative fixtures, not discarded.

## Required promotion gates

1. Independent scanner run and instrumented probe agree on callback
   channels, count, ordering and supported-object eligibility; neither
   bounds nor colours are used to match them.
2. Duplicate Form xrefs under different invocation ordinals have
   different keys; nested/shared-across-pages cases are deterministic.
3. Every candidate event has an exact source container and stream
   member/token address or is explicitly **observation-only** and
   non-editable. A concatenated stream ordinal alone cannot authorize
   editing.
4. Text shows are not conflated with painted groups. Character/word
   editing is unsupported until independently proven.
5. Failed scans and stale generations reject the whole selected edit;
   source and golden files stay unchanged. Existing 32 CTest targets
   and 23 golden cases must still pass.
