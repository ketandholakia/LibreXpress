# M1 gate record (in progress)

Baseline branch: `feature/object-ink-editing`, from planning checkpoint
`fce9e401bfeb730d496de0cedcdf3b86f4c58bcf` (parent
`f59ba6ad721e186fefe761c98995a6d704eaef0c`).

## What existing code proves

- Phase 7 `core/ImageIdentityAdapter.cpp` hooks `op_Do_image`, `op_BI`,
  `op_Do_form`, `push_resources`, and `drop_processor` on run processors
  created by the adapter; it restores hooks in all paths and degrades
  identity when its capability or bookkeeping fails.
- Its image origin key is an XObject xref or inline image ordinal. Its
  `formPath` stores enclosing **form xrefs**. A Form invoked twice on the
  same page gives both uses the same xref path; this cannot identify one
  invocation for rewriting.
- `core/ObjectScanner.cpp` assigns the next `PageObject::id` after its
  device paint callback. Paths and text have no source-stream/operator or
  Form-invocation locator. The scanner also drops fully clipped paint and
  groups fill and stroke as separate callbacks. Therefore assigning an
  operator by simple `PageObject::id`/processor ordinal equivalence is
  not valid.
- `include/mupdf/pdf/interpret.h` exposes path `f/F/S/B/b`, text `Tj/TJ`
  and Form `Do` callbacks to an instrumented processor. Source-event
  counting is possible, but one operation can yield zero, one, or multiple
  object callbacks; the `B` operator can yield fill **and** stroke.
- A page's `/Contents` can be an array of streams. An interpreted event
  number is not yet a source-stream byte offset, and a reformatted stream
  can invalidate any ordinal.

## Initial deterministic fixtures

`spikes/object_editing/generate_fixtures.py` creates basic paint,
two text shows, overlapping equal colours, and a shared Form invoked
twice. `fixtures/sha256.json` records immutable input digests.
This is a **starting set**, not the full required matrix.

`python spikes/object_editing/m1_negative_gate.py
spikes/evidence/object_editing/fixtures` returned:

> M1 negative gate PASS: repeated Form xref paths alias; combined B paint
> invokes fill+stroke. Unique mapping NOT proven.

The generator was also run into two distinct approved temporary directories;
both runs reproduced all four SHA-256 values in `fixtures/sha256.json`.
This proves deterministic fixture bytes, **not** M1 mapping or raster fidelity.

## Decision

**M1 NOT PASSED.** The current production image adapter cannot supply
unique path/text source identities. A new development-only processor +
scanner callback correlation test would need to demonstrate uniquely
addressable `{document hash, page, content stream, operator, invocation
ordinal path, channel}` locators, including text spans and combined paint.
Any ambiguous mapping must block that object class; no object-scoped
rewrite is authorized on this evidence. Source/API review alone is not
evidence of a working mapping.

Dependent targeted M3 rewrite and M4 before/after plane proof cannot be
claimed until this gate is passed. Read-only M2 semantics/source research
may continue without implying edit support.
