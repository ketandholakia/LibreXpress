# M1A operator identity recovery — investigation report

**Status: bounded M1A investigation complete; targeted editing NO-GO.**
The probe recovered stable path callback *candidate* identities but did
not prove a source-token locator suitable for selected-object edits.
No permission to resume M2–M4, M5, or M6.
Time box: one isolated prototype and one deterministic fixture matrix
plus one corrective compile pass; broader parser or production adapter
changes require separate owner review.

## Root cause and approach

See [architecture comparison](OBJECT_IDENTITY_ARCHITECTURE.md). Phase 7
attributes image callbacks using `fz_image*`, but does not intercept
path/text paints. Its Form path is xref-only: two uses of the same Form
alias. Path events can be intercepted, and a dedicated run processor plus
device observer can provisionally correlate synchronous fill/stroke
callbacks. A nested `{xref, invocation ordinal}` chain distinguishes
two uses of the same Form. Combined `B` must map to two callbacks, not
two unrelated source operators. Text is buffered by
`pdf_flush_text_imp`: individual `Tj/TJ` events do not generally
correspond one-to-one to text device callbacks.

## Isolated prototype

`spikes/object_editing_m1a/` is a standalone CMake project that builds
against the existing `pdffix_core` without changing production
`CMakeLists.txt` or scanner callbacks. Its instrumented run processor
tracks path paint and text-show events and Form invocations; its own
device counts callbacks. It independently asks the unchanged production
scanner for path-object counts. The probe intentionally reports a
**candidate** where counts agree; this is not a unique
scanner-object→source-stream identity proof. It rejects stray callbacks,
incomplete scans and unsupported source provenance. A rejected case
must never be silently promoted to editable.

**Prototype limitations:** the executable uses one process-global
current probe and hooks a single run processor; it must never be linked
into production or used concurrently. It does not prove annotation,
pattern, Type 3, soft-mask, deferred text or `/Contents` array-member
identity. Full page-run equivalence and a shared-Form isolation proof
are still separate gates.

The first 43-step standalone Release build passed. Its initial 14-fixture
matrix (10 new, 4 inherited) had stable event locator strings across
two runs and preserved input SHA-256. Ordinary rectangles, arbitrary
path, equal overlapping geometry, `q/Q`, a combined `B`, repeated
Form invocations and nested/shared Forms yielded **candidate**
count/channel correlations. `clip_excludes` and `/Contents` arrays
rejected; painted text rejected. **Two unsafe false candidates** were
found: text used solely for clipping, and a trailing incomplete
operand accepted by MuPDF without a cookie error. The probe has been
tightened with a development-only, deliberately restricted decoded
stream syntax allowlist; unknown/unsupported syntax rejects. The
corrective rebuild completed 2/2 steps, and all 14 corrected cases
were run twice. **Eight** produced candidate path correlations;
**six** explicitly rejected, including both initial false candidates.
First-run raw results:
`spikes/evidence/object_editing_m1a/{matrix,legacy_matrix}.json`;
corrected results: `{matrix_corrected,legacy_corrected}.json`.

Representative first-run Form locators:

```text
p0/form5#1/form6#2/stream6/paintEvent1:f -> scanner id 0
p0/form5#3/form6#4/stream6/paintEvent1:f -> scanner id 1
p0/form7#1/stream7/paintEvent1:f and p1/form7#1/... -> distinct pages
```

`paintEvent` counts **observed paint and Form events**, not all PDF
operators; it does not identify a source token offset. The candidate
identity is insufficient for targeted editing even when these
fixture counts align.

## Regression gate closed

Branch `feature/object-ink-editing` in
`D:\ketan\github\pdffix_objectedit`, derived from planning commit
`fce9e401bfeb730d496de0cedcdf3b86f4c58bcf`
(Phase 8 baseline `f59ba6ad721e186fefe761c98995a6d704eaef0c`).
Reviewable checkpoints: baseline/environment evidence `e33c154`,
development-only probe/fixtures `f4fa0a0`, M1A report and architecture
`da5c884`. Stable `main` remains `60862ce5d03df3cbc061fe5349f06e6e8db1b055`.
Only `docs/prepress/` and `spikes/` were changed on this branch.
The Phase 8 export worktree is clean at planning commit `fce9e40`;
QA2 and other worktrees were not modified by this investigation.

Independent Release build: 225/225 steps. The first CTest run was
31/32 due solely to a missing Python executable in the test PATH.
After prepending the already-installed Python directory, a complete
rerun on the **same binaries passed 32/32**, including
`export_app_integration_test`; `render_golden_test` passed all 23
approved cases and the golden hash file remains SHA-256
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
See `spikes/evidence/object_editing_m1a/BASELINE.md`.

## Corrected mapping results by object class

| Class / fixture | Result | Boundary |
|---|---|---|
| Rectangle fill, stroke, combined `B` | Candidate, one-to-many modeled: `B` -> scanner ids 2,3 | No source token byte offset; only paint-event ordinal within single stream. |
| Arbitrary path, nested `q/Q` | Candidate count/channel sequence | Only tested whitelisted operators. |
| Equal colours and *identical overlapping* geometry | Two distinct candidate events and scanner ids | Neither colour nor bounds used for matching. |
| Same Form twice, nested Forms, shared Form across pages | Candidate with different invocation ordinals / page indices | No resource isolation or rewrite proof. |
| Fully clipped-out path | **REJECT:** device emitted paint, production scanner recorded none | Cannot map a selected scanner object by raw event count. |
| Multiple `/Contents` streams | **REJECT:** child stream token provenance unknown | Concatenated event ordinal is not a child-stream address. |
| Incomplete trailing operand and unbalanced `q` | **REJECT** by limited syntax validator | MuPDF's interpreter/error cookie alone missed it; unknown PDF syntax also rejects. |
| Text shows, fill+stroke text, text clip | **REJECT**; text callbacks deferred or clip-only | No valid individual show/span/character/word mapping; CID fonts untested. |

All 14 corrected fixtures had identical event locator lines across two
scans and unchanged input SHA-256; ten additional fixtures regenerated
into two independent empty directories with matching manifests.
Wrong source SHA exited 1 and reported stale-locator rejection.
Generation 1→2 changed locator keys. There were **no** claimed
cross-class mappings for rejected cases. Callback count/channel
agreement in accepted cases is still weaker than a full same-run
source-event↔production-scanner proof.

## Performance, memory and failure behavior

For tiny corrected path candidate fixtures, the instrumented run
took ~0.15–0.44 ms/page and the independent production scanner
~0.05–0.18 ms/page. Windows working-set delta was ~0–0.49 MB for
those fixtures, not a peak or allocator accounting. Text runs were
~0.9–1.2 ms with ~1 MB delta. Large-PDF throughput/memory, multi-thread
safety, and malformed-resource behavior are **unmeasured**. The
first-run text-clip/trailing-operand false candidates demonstrate
why this cannot be promoted to production without a real lexer,
provenance and full equivalence qualification. No PDFs were rewritten.

## Supported / unsupported feature and decision matrix

| Feature | M1A decision | Necessary next proof |
|---|---|---|
| Observation-only simple vector path **candidate identity** | **GO for further read-only research only** | Complete source operator/token position, decoded stream provenance and same-run scanner mapping. |
| Vector path **selected-object editing** | **NO-GO** | Above, broader valid-PDF and fail-closed matrix; then M2–M4 approval. |
| Text show identity / spans | **NO-GO** | Attribute deferred/grouped callbacks without false matches. |
| CID text / characters / words | **NO-GO (untested/unsupported)** | Separate granular semantics; never infer from scanner bounds alone. |
| Shared Form **invocation distinction** | **GO as read-only candidate** | Source `Do` locator and isolation/rewrite evidence. |
| Shared Form **selected editing** | **NO-GO** | Distinct invocation resource cloning and untouched-use checks (not authorized here). |
| `/Contents` arrays, patterns, shadings, masks, annotations, Type 3 | **NO-GO** | Exact stream/member context and independent scoped mapping. |

## Recommendation and stop

**Do not resume M2–M4 or begin M5/M6.** For a subsequent owner-approved
gate, extend the isolated approach B observer with exact
stream/member token provenance (approach C only where needed),
full production-scan equivalence and resource-resolution validation.
Preserve path-only progress independently of text. The development
allowlist is a negative safety filter, **not** an editable PDF parser.
Per-ink overprint remains outside this M1A investigation.
