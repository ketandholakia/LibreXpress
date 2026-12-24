# M1B — Exact PDF source operator provenance (read-only)

**Decision: NO-GO for selected-object editing; bounded research complete.**
Source-token recovery is feasible on a restricted direct-path fixture subset,
but the required end-to-end source-operator → same-run scanner observation
identity gate is not proven. Do not start M2–M4, M5, M6, or PDF rewriting.

## Baseline and isolation

Starting clean branch `feature/object-ink-editing` at
`ef456ccb0c8bdd33bbda04d8defd94ab7d3fcffe`. The unchanged independent
Release baseline passed 32/32 CTest and 23/23 golden renders in M1A; no
unchanged production build was repeated. `testdata/golden/render_hashes.txt`
still has SHA-256
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
Only this report and development-only `spikes/` artifacts changed.

## Root cause and approaches

M1A observes run-processor paints and synchronous device callbacks, but
does not see the lexer position. Its `paintEvent` counts only instrumented
paint/Do operations, not all operators. MuPDF 1.28.7's
`pdf_process_stream` lexes the input internally (`pdf-interpret.c`), and
`pdf_process_raw_contents` opens the entire `/Contents` object.
`pdf_open_contents_stream` concatenates array members with a separator
(`pdf-stream.c`); that interpreter does not expose the member index/decoded
offset to the M1A processor. A `B` event also generates two channel
callbacks. Neither matching colours/geometry nor matching callback counts
proves source identity.

| Architecture | Finding and cost | M1B decision |
|---|---|---|
| A. Instrument MuPDF parser | Could attach lexer position to dispatch; requires a fork/patch and mapping concatenation back to members, with upstream maintenance and reader requalification. | Not attempted; shared installation untouched. |
| B. Separate tokenizer using existing MuPDF facilities | `pdf_lex` + decoded `pdf_load_stream` + `fz_tell` expose candidate per-member operator offsets; independently decode/read each stream. O(decoded bytes) bounded buffer and extra decode/scan. | Compiled isolated subset probe; cannot alone prove execution correspondence. |
| C. Dedicated provenance processor | Processor hooks see resolved operations/graphics state but do not receive token positions or array member boundaries from the interpreter. Would need A or B plus a verified event join. | M1A processor already demonstrates paint callbacks; not a standalone source locator. |
| D. M1A observer + parsed events | Comparing independently ordered source paints with observer channels can detect disagreement, but equal counts/order can still falsely correlate after suppressed, nested, or deferred paints. | Diagnostic only; no identity promotion. |

## Candidate locator and invalidation

`{sourceDocumentSHA256, documentGeneration, pageIndex,
contentsArrayIndex, streamObjectNumber, streamGeneration,
decodedStreamSHA256, operatorOrdinal, operatorToken,
decodedTokenStart, decodedTokenEnd, formInvocationChain,
paintChannel, scannerObservationIDs}`.
The executable emits the fields it actually knows, **not** the unproven
Form chain, scanner association or document-generation manager state.
`g1` in probe output is a fixed fixture generation, not a verified product
generation. A real locator must check generation and original PDF SHA on
every use, reject stale or duplicated mappings, and distinguish fill/stroke
observations from the single combined `B` operator. `pdf_to_gen` names the
source indirect object generation, independently of the document generation.
Offsets are **decoded content-stream byte offsets**, never compressed file
byte positions. Direct streams, oversized decoded streams, unsupported
lexemes/operators, unknown colour, and unbalanced state reject.

## Probe and fixture evidence

`spikes/object_editing_m1b/` contains a compiled separate CMake target pinned to
MuPDF 1.28.7, a lexer-based read-only executable, an independent fixture
generator and a two-run matrix checker. It is deliberately a restricted
grammar, **not** a general PDF content parser; it neither rewrites PDF
bytes nor modifies the production scanner/MuPDF. The generated manifest
provides authored decoded byte positions and per-file/per-decoded-stream
SHA-256. The checker validates source stream object/generation, member
index, decoded fingerprint, token address/type, stability, and source
immutability; it also records the unchanged M1A probe's separate observer
run. Counts/order in that separate run are explicitly **not** same-run
scanner identity. Evidence lives in
`spikes/evidence/object_editing_m1b/`. The initial local generator used
`unbalanced_q` and `unbalanced_Q`, which collide on Windows. That first
matrix was discarded; the corrected 18-case manifest uses distinct names.
Independent regeneration of all 19 evidence artifacts gave identical hashes.

Corrected matrix: **18/18** authored-truth checks, **18/18** stable
repeated-scan locator lines, **18/18** source hashes unchanged. Nine
restricted lexical accepts and nine explicit rejections. The nine accepted
cases locate **12** source paint operators with exact authored stream
object/generation, member, ordinal, type, decoded hash and token range
(zero wrong accepted lexical addresses in this small matrix; not a general
false-positive guarantee). Rejected truncated/unbalanced streams may have
provisional operator lines, but return failure for the **whole page**.
The independent M1A observer accepted 7/18, including `clip.pdf`, which
the lexer rejected: one unsafe observer candidate relative to this stricter
scope. `comments.pdf`, `compressed.pdf` and `multi.pdf` have accurate lexer
addresses but the old M1A observer rejects them; no same-run join has
been demonstrated. Repeated geometry/colour produce different byte ranges
and ordinal identities. `combined.pdf` locates one `B` token while the old
observer records fill and stroke as two callbacks; correlation to scanner
IDs remains candidate-level.

Lexer timings in these tiny cases: **0.066–0.110 ms/page**, working-set
delta **196,608–245,760 bytes**; decoded bytes 12–74 per page.
This includes load/decode and does not measure allocator peaks, throughput
on large PDFs or pathological memory. The M1A independent probe timing
and working-set deltas are recorded per case in `matrix.json`.

The lexical range is obtained by skipping PDF trivia from the position
immediately before `pdf_lex`, not assuming that `fz_tell` before lexing
points at the operator (it often points at whitespace/comments).
Strings, arrays, dictionaries and inline-image data are rejected rather
than scanning their bytes for operator-like substrings. The subset requires
explicit `k`/`K` before the relevant paint; it does not infer colour from
bounds or callbacks.

**Important stop condition:** parsing each array member independently does
not carry the interpreter's graphics state/path/operand stack across the
concatenated streams. Even a nominally successful independent-member
fixture cannot qualify general multi-stream identity. Cross-stream
graphics-state continuity requires an independently reviewed design and
same-run join; this spike does not extend indefinitely to implement it.

## Qualification and product decisions

| Gate | Decision |
|---|---|
| Single-stream direct DeviceCMYK paths, including repeated geometry/colour, q/Q, fill, stroke and combined paint | Source token locator may be observed on the restricted fixture subset; **NO-GO for editable identity** until same-run event↔production scanner association, complete graphics-state handling and rejection equivalence are proved. |
| Multi-stream direct paths | **NO-GO**; member addresses alone do not solve continuity/correlation. |
| Existing Separation spot paths | **NO-GO, not tested**; separate resource/effective-colour and plate qualification, independent of DeviceN. |
| DeviceN | **NO-GO, independent gate**; not investigated. |
| Shared/nested Forms | **NO-GO, independent gate**; Do source address, invocation chain and rewrite isolation unproven. |
| Text | **NO-GO, independent gate**; buffered/deferred shows are not one-to-one with paint callbacks. |

If future owner review authorizes it, the **smallest next read-only proof**
would join source lexer events to the *same interpreter run* and production
scanner callback sequence, preserving full `/Contents` continuity and
rejecting any missing/extra callbacks; only after that gate would a separate
temporary-PDF rewrite spike be justifiable. Alternative product directions
are read-only path inspection, whole-page/colour-class operations with
explicitly different semantics, or import into a native editable scene
representation. None is authorized by M1B.
