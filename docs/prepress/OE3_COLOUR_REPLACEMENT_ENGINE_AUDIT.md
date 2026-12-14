# OE-3 baseline audit: colour replacement engine

Audited `feature/object-ink-editing` at
`0c6450d5045172958aefcf0e155c3761bd8251cd`, clean before changes. The
owner confirmed exclusive use of `D:\ketan\github\pdffix_objectedit`
and `D:\ketan\github\pdffix_objectedit_deps\oe1`. No active build or
test processes were visible. Golden SHA-256:
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.

## Baseline qualification

| Capability | Classification | Evidence / gate |
|---|---|---|
| Matcher and ordering | Already qualified at unit level | `ObjectModel::sameColor` compares presence, legacy runtime family, ordered colourant strings and component count; each component absolute difference must be at most the threshold (Lab scales it by 100). No alternate or display RGB equality. `firstMatchingRule` takes the first eligible rule per callback. `core_test` covers ordinary examples, not boundary floats or repeated shared-stream filtering. |
| Destination | Implemented, insufficiently tested | `SetCmyk` emits DeviceCMYK using the four rule operands; legacy `ConvertToCmyk` converts the matched native colour through MuPDF. The latter has a spot-conversion golden. The old dialog rounds to one decimal and has a simple display-only approximation. |
| Source | Requires bounded investigation | `captureObjColor` records MuPDF runtime kind and components, with display equivalents kept separately. Legacy CMYK family can include ICCBased components. OE-2 disables ICC in the scanner for compatibility; its callback DeviceCMYK class can reflect a substituted runtime space. Selection cannot attest the original source operand. Require an explicit sample basis and a filter-side DeviceCMYK gate for new rules; qualify `/DefaultCMYK` as well. |
| Fill and stroke | Implemented, insufficiently tested | MuPDF's `pdf-op-color.c` tracks stroking internally and calls the same `color_rewrite` without role. Both channels are eligible; independent targeting unsupported. `replaceReferenceColor()` currently picks primary fill first and ignores other selected objects. |
| Page scope | Unsupported as a page-isolated product promise | `runReplace` enables recursive filtering; MuPDF `pdf-clean.c` rewrites Form streams in place. Merely constraining the page loop cannot isolate shared objects. The colour processor does not honour Form instancing (`if (0 && ...instance_forms)`). Reject unsafe page requests rather than silently broadening a previously requested operation. |
| Document and Form scope | Implemented, insufficiently tested | Recursion reaches Forms. Shared/nested resource traversal can revisit the same stream (`TODO: don't clean objects more than once`); in that case the callback-level first-match rule is not a PDF-wide non-cascade guarantee. Qualify shared-stream interactions and inherited state. |
| Named spots | Legacy conversion qualified only for baseline golden case | Any-spot and any-tint selectors are unit-tested; legacy `ObjColor` stores bounded colourant strings and no exact resource/transform identity. Conversion emits DeviceCMYK. Retain legacy conversion outside the new editor. |
| Same-Separation tint replacement | Unsupported; defer to OE-3A | Neither destination mode can re-emit an original Separation with a new tint. Name, case, decoded escaped bytes or the original tint cannot distinguish conflicting alternates/transforms. `/All`, `/None`, white, varnish, die lines, malformed definitions and shared Forms do not remove either missing prerequisite. Do not approximate by alternate conversion. |
| DeviceN/NChannel editing and selected-object rewriting | Deferred | No component-preserving writer or source-operator address. M1/M1A/M1B closure remains in force, including `/Contents` continuity, Form identity and channel ambiguity. |
| Annotations, text and other paint | Requires bounded investigation | Entry point filters page content, not annotation appearance streams directly. Ordinary text shares graphics-state colours. Recursion can enter tiling patterns, soft-mask groups and Type 3 glyphs even though the callback skips `/Pattern`; that check alone does not protect embedded painting. Shading and image sample rewriting have separate MuPDF hooks that this engine does not set; stencil image paint can nevertheless depend on the current colour. |
| OP/op, OPM, clipping, geometry, alpha, blend, masks | Implemented colour callback, preservation insufficiently tested | No explicit OP/OPM edits in `colorRewrite`; serialization and recursive resource behaviour still need authored expected output and plate comparisons. Plate footprints may legitimately change with unchanged flags. |
| Preview | Implemented, insufficiently tested against stale work | `startPreview` copies pending rules and runs stages asynchronously in a temporary directory. `finishPreviewSwap` reopens and checks page count. Current generation does not track all edits as soon as scheduled, and a delayed swap may install a superseded result. Scope currently follows the Fix-ups checkbox and viewed page. No independent temporary dialog draft facility exists. |
| Save As | Unsafe baseline; authorized fix | `saveWithReplacements` compares absolute path strings and writes directly to destination. Existing targets, aliases and publication races lack adequate protection. `onReplaceFinished` optionally opens after success is reported; this is not pre-publication verification. Reuse the existing no-replace transaction primitives without changing TIFF/export behaviour. |
| Ink presentation and document context | Already qualified for inspection | Reuse `InkComponentModel`, cached `PageSeparation` inventory, `PropertyContext` (document/preview/scanner/page), and `CmykDisplayTransform`; these are not guarantees of original resource identity. |

OE-1, OE-1A, OE-2 reports and the inspection semantics supply the
read-only UI baseline. The plan and UI spec remain gated by this audit and
OE-3 qualification results. The new editor must present selection as a
colour sample, distinguish its source channel from both-channel targeting,
and use the existing pending-rule Before/After workflow with explicit Apply.
