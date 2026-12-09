# Phase 7.1 — golden-hash verification

* File: `testdata/golden/render_hashes.txt`, 23 hash entries, LF (`attr/text eol=lf`).
* SHA-256 on branch HEAD: `d4eeab9f8df6b301823cc0890c012653c332677684ddc45ca52a44c32b443854`
* SHA-256 on `main` `39ed588`: identical.
* `git diff 39ed588 HEAD -- testdata/golden` is empty; the hashes were never regenerated.
* `render_golden_test` passed in every stage's CTest run (`ctest_stage1..4.log`, `ctest_final.log`).
* Protected sources unchanged vs `39ed588`: `core/Preflight.*`, `core/ObjectModel.cpp`, `core/PdfSeparationEngine.cpp`,
  `core/PlateCompositor.cpp`, `core/ColorManagement.cpp`, `core/Fixups.cpp`, `core/Bleed.cpp`.
