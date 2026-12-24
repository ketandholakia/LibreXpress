# M1A reproducibility and evidence

The `spikes/object_editing_m1a/` project is a **development-only**
instrumented MuPDF 1.28.7 path observer. Configure it with the same
MuPDF static libraries as the independently verified Release build,
outside the source worktree. Do not link it into the app or use its
candidate locators for PDF rewriting.

## Rules

- Regenerate fixtures into a **new empty** directory with
  `python spikes/object_editing_m1a/generate_fixtures.py DIR`.
- Compare `sha256.json` across independent generations; never overwrite
  fixtures or `testdata/golden/render_hashes.txt`.
- Run the probe twice per fixture; compare locators (ignore timings and
  working-set deltas). Run a wrong SHA to prove stale-locator rejection.
- A rejected fixture is **not** a success for its object class. A
  `candidate` is merely channel/count correlation, not an editable
  source-token locator. An array `/Contents` must reject until member
  provenance is proven.
- Log current branch/commit, tool versions, build and CTest result,
  source SHA before/after, memory/time and all failures. Explicitly
  distinguish no test from pass.

## Fixture inventory

| Fixture | Intended coverage | Safe expectation before runtime measurement |
|---|---|---|
| Existing `object_editing/fixtures/path_fill_stroke.pdf` | `f`, `S`, `B`; distinct channels | Candidate correlation; `B` must produce fill and stroke callbacks. |
| Existing `same_colour_overlap.pdf` / `same_form_twice.pdf` / `text_shows.pdf` | Equal colours, repeated same Form, deferred text | First two candidate, text must reject or report grouped limitations. |
| `arbitrary_path`, `identical_geometry`, `nested_state` | Non-rectangle shape, same-location paints, nested `q/Q` | Candidate correlation without colour/bounds matching. |
| `clip_excludes` | Paint callback beyond active clip | Reject when scanner omits its object. |
| `multiple_streams` | `/Contents` array | Reject unresolved child stream/member identity. |
| `nested_form`, `shared_form_pages` | Nested invocation and cross-page shared Form | Different invocation chain and page keys; reject missing xref. |
| `text_fill_stroke`, `text_clip` | Deferred combined text, text clipping | Reject text attribution; path count may be affected by text clip. |
| `truncated_stream` | Incomplete trailing token | Reject if MuPDF reports error; if silently accepted, flag detection gap, **not** a pass. |

This inventory does not yet contain CID fonts, Type 3, pattern cells,
or a real damaged PDF resource. Report those as untested/unsupported.

## Actual matrix outcome (MuPDF 1.28.7)

The initial probe compiled (43/43 steps), but **falsely labelled**
`text_clip` and `truncated_stream` as candidates. Original JSON files
are retained. The one corrective compile pass (2/2 steps) added a
strict fixture-subset decoded-stream syntax allowlist, not a general
PDF parser. The corrected, two-run matrices are
`matrix_corrected.json` and `legacy_corrected.json`.

| Result | Cases |
|---|---|
Candidate channel/count correlation (not editable source locator) | `arbitrary_path`, `identical_geometry`, `nested_form`, `nested_state`, `shared_form_pages`, `path_fill_stroke`, `same_colour_overlap`, `same_form_twice` |
Explicit reject | `clip_excludes` (scanner omits clipped paint), `multiple_streams` (no array member identity), `text_clip`, `text_fill_stroke`, `text_shows` (deferred/unsupported text syntax), `truncated_stream` (trailing partial operand and unbalanced q) |

All 14 cases had identical candidate locator lines across two scans
and unchanged fixture SHA-256. A wrong expected source SHA exited 1
with `REJECT: stale locator`; changing generation 1→2 changed
locator strings. The two separate regenerations produced the same
10 SHA-256 values as the committed fixture manifest. These checks
do not prove source operator byte offsets or broad PDF acceptance.

Combined `B` produced one `paintEvent3:B` linked to scanner ids
`2,3` (one fill, one stroke); it was not silently split into two
source operators. Nested shared Form uses had distinct keys
`form5#1/form6#2` and `form5#3/form6#4`. Shared Form across
pages had distinct `p0` and `p1` keys even though the xref/serial
suffix repeated.

Tiny fixture timing from the corrected first run: candidate path
probe ~0.15–0.44 ms/page versus independent scanner ~0.05–0.18
ms/page; working-set delta ~0–0.49 MB for the listed path fixtures
(Windows process metric, noisy, **not** peak allocation or a
representative production load). Text fixtures measured ~0.9–1.2
ms with ~1.0 MB delta. No performance or memory GO for large PDFs.
