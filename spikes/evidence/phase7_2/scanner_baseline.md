# Phase 7.2 stage B — pre-change production-scanner baseline

* Written by `scanner_equivalence_test write-baseline` at commit `d84ec25`, whose `core/ObjectScanner.cpp`,
  `core/ObjectModel.h`, `core/PdfSeparationEngine.{h,cpp}` are byte-identical to `main` `39ed588`
  (`git diff --quiet 39ed588 -- …` clean). No adapter code existed when it was written.
* File: `testdata/phase7_scanner_baseline.txt` (LF-pinned in `.gitattributes`), 327 lines.
* Input set: every `testdata/*.pdf` except the git-ignored timing fixture `phase7_perf_images.pdf`:
  **63 files, 261 pages, 16,440 PageObjects** — the same input set and totals as the Phase 7.1 equivalence run
  (`spikes/evidence/phase7_1/fixture_equivalence.md`). Each file's SHA-256 is recorded; committed fixtures whose bytes
  differ fail the test; the generated `preflight_big.pdf` is skipped (reported) if absent or different.
* Per page: success, object count, truncated flag and SHA-256 of an explicit field-by-field serialization
  (`core/tests/ScanSerialize.h`): id, kind, order, fill/stroke colour (family, name, colorants, components, CMYK and
  RGB equivalents), stroke width, alpha, overprint, font size, Type 3 flag, clipped bounds, even-odd, every polyline
  point, and all image fields (colour space, size, PPI X/Y, bpc, kind, ICC, indexed). Floats as `%.9g` (exact for
  `float`). No raw struct memory, padding or pointer values.
* Determinism: writing the baseline twice gave identical files; regenerating `preflight_big.pdf` (delete, run
  `core_test`) gave the same SHA-256 `12dbad64…7380`.
* CTest after stage B: 16/16 (`ctest_stageB.log`; new target `scanner_equivalence_test`).
