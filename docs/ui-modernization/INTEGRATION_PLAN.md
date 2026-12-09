# Branch integration plan (read-only assessment, Phase 6)

Prepared 2026-12-09 on `ui-modern` at `89800d9`+icon (`d3c3bb9`). **No merge or rebase was
performed during the Phase 6 assessment** per the Phase 6 constraints. The controlled
integration itself was later executed on `integration/ui-features` — see
`INTEGRATION_REPORT.md` for the executed result (divergence at execution: `ui-modern` vs `main`
ahead 31 / behind 0; vs `live-preview` ahead 30 / behind 0; the fast-forward conclusions below
were re-verified and held).

> Recalculated commit counts in this file supersede the older counts quoted in
> `UI_MODERNIZATION_SUMMARY.md`.

## 1. Branch topology (verified with git)

| Branch | Tip at assessment | Position |
|---|---|---|
| `ui-modern` | `d3c3bb9` | 31 commits ahead of `main`; `live-preview` is its direct ancestor |
| `main` | `a943941` | 0 commits ahead of the merge base → **fast-forward target** |
| `live-preview` | `af3de16` | Ancestor of `ui-modern` (0 unique commits) → **fast-forwards to `ui-modern`** |
| `phase5-images-barcodes` | `c6b3765` (other worktree) | Merge base `5d8c9d4`; 2 unique commits; `ui-modern` has 33 unique commits |

## 2. Overlap analysis (ui-modern vs phase5-images-barcodes)

Files touched by BOTH branches since the merge base: **only `CMakeLists.txt`**.

- `phase5-images-barcodes` touches: `CMakeLists.txt` (adds the `phase5_barcode_spike` target with
  zxing-cpp include/defines inside the `if(PDFFIX_HAVE_MUPDF)` block), `spikes/phase5_barcode_spike.cpp`,
  and five `testdata/phase5_barcode_*` fixtures/scripts.
- `ui-modern` touches: `CMakeLists.txt` (librexpress_app object library, theme/dialog/widget/
  workspace sources, icons, four new test targets), the whole `app/` UI, resources, docs and tests.

No MainWindow, panel, resource (qrc/ico/svg), or test-source overlap: the parallel branch only
adds a spike and fixtures.

## 3. Recommended integration sequence

1. **Integrate `ui-modern` first.**
   1. On `main`: `git merge --ff-only ui-modern` (verified possible: `main` has no unique commits).
   2. On `live-preview`: `git merge --ff-only ui-modern` (same reasoning). Delete or keep the
      empty branch per preference.
2. **Then integrate `phase5-images-barcodes`.** Because `main` moved, a merge (not fast-forward)
   is required. Expected conflicts: `CMakeLists.txt` only.
   - Resolution: keep BOTH target blocks inside `if(PDFFIX_HAVE_MUPDF)` — ui-modern's expanded
     test-target list (`theme_test`, `icons_test`, `segmented_control_test`, `panels_test`,
     `workspace_test`, `workspace_layout_test`, `screen_geometry_test`, `accessibility_test` and
     the `librexpress_app` object library) AND phase5's `phase5_barcode_spike` block with its
     zxing-cpp include/compile definitions.
   - Everything else merges cleanly (disjoint paths).
3. **Post-merge verification:** run `build.bat` and the full CTest suite (ui-modern's 14 targets +
   `phase5_barcode_spike` if built) and the 23 rendering golden hashes.
4. Do not rebase the shared `phase5-images-barcodes` worktree without coordinating with its
   owner; a plain merge of the two-commit branch is sufficient.

## 4. Risk notes

- `testdata/generate_phase5_barcodes.py` regeneration scripts are disjoint from ui-modern
  fixtures — no collision.
- The phase5 spike target depends on `PDFFIX_MUPDF_ROOT/thirdparty/zxing-cpp` headers and
  specific `ZXING_*` compile definitions; keep that block verbatim during conflict resolution.
- If `main` gains commits before integration, re-run this assessment (the fast-forward property
  may be lost and `MainWindow` conflicts become possible).
