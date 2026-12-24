# Phase 8.3 Separation & Plate TIFF Recovery Report

Date: 2026-12-12
Branch: `phase8-print-export` (worktree `D:\ketan\github\pdffix_export`)
Baseline: `556081b` (Phase 8.3 production plate path)
Recovery head: `d826e42`
`main` remains at `60862ce`; nothing was merged, rebased, pushed or tagged. EPS/PostScript stay on hold.

## 1. Executive Summary & GO / NO-GO Recommendation

The Phase 8.3 work-in-progress contained five real defects that no existing test caught, plus a corrupted, untracked copy of the new regression suite. All five defects are fixed, the suite is the single canonical test source (`core/tests/tiff_separation_export_suite.cpp`, CTest target `tiff_separation_export_test`), and every check now passes in the main worktree and in a fresh checkout of the recovery head.

Recommendation for Phase 8.4 (export dialog + controller): **GO**, subject to owner review of this report. The separation backend, the presence/coverage model and the manifest are now pinned by tests, which is the prerequisite 8.4 needs. This is a recommendation, not an authorization: Phase 8.4 is not started here.

Defects corrected (details in §3):

1. **1-bit plates repeated the first pixel of every row.** The packed-bit path indexed `row[comp]` instead of `row[x * components + comp]`.
2. **Vertical mirroring was wrong across band boundaries.** Rows were reversed inside a band only; the band order itself was not reversed.
3. **Horizontal mirroring was ignored for 1-bit plates.** It existed only for 8-bit samples.
4. **Tint-transform stream conflicts were invisible.** `appendKey` asked `pdf_is_stream` after resolving the object, when it can only answer false; the stream branch was dead code.
5. **CCITT G4 strips were declared FillOrder 1 while the bytes written are FillOrder 2.** Readers disagree; the tag now matches the bytes and the independent decoder verifies it.

## 2. Scope & Method

- Only `phase8-print-export` was touched. All other worktrees still point at their previous commits; `pdffix_desktop` retains its pre-existing 13 uncommitted user files untouched.
- The recovery snapshot `C:\Users\Ketan\.zcode\tmp\phase83_baseline\live_state_0418\` was compared against the six WIP files before work started; the WIP was treated as needing correction, not as trusted truth.
- Every fix was validated by mutation: the defect was re-introduced on purpose, the new test was observed to fail with a specific diagnostic, and the fix was restored and re-verified. See §4.
- No `git reset --hard`, `git clean` or blanket restoration was used. Unrelated user files were preserved. Temporary artifacts (`.addition` fragment, stray `path_budget_curve_test.pdf`, eight WIP logs) were deleted; no generated TIFF, log or binary is committed.

## 3. Defects and Corrections

### 3.1 1-bit row indexing (`core/export/TiffExportBackend.cpp`)

The plate row buffer is interleaved by component (`components` planes, one sample per pixel per plane). The 1-bit threshold path sampled `row[comp]` — pixel 0's coverage — for every output pixel, so every row became the first pixel's ink state repeated. Corrected to `row[x * components + comp]` (`x * v.components + comp` in the code) with the horizontal mirror applied to the source column:

```cpp
const std::uint32_t sx = flipH ? (W - 1 - x) : x;
const std::uint8_t cov = declared
    ? row[static_cast<size_t>(sx) * static_cast<size_t>(v.components) + static_cast<size_t>(comp)]
    : 0;
```

The destination packed bit stays in natural left-to-right order (bit 7 = leftmost pixel of the stored row); only the source lookup is mirrored, matching the 8-bit path.

### 3.2 Vertical mirror across bands

A vertically mirrored export must reverse row order inside each band **and** reverse the band order. The band loop now uses `flipV ? (nBands - 1 - k) : k`, so a banded export is identical to a full-page mirror even when diagnostic banding splits the page (37 rows per band, 5 rows overlap in the test).

### 3.3 Horizontal mirror for 1-bit plates

The packed-bit branch ignored `flipH`. It now applies the same source-column mapping as the 8-bit branch, so all four flip combinations work for binary plates at odd widths (61 px, 3 pad bits).

### 3.4 Tint-transform stream identity (`core/export/ExportRasterizer.cpp`)

`appendKey` resolved the object before asking `pdf_is_stream`. A resolved stream has no document binding and always answers false, so two Separation tint transforms whose dictionaries are identical (`/Length` equal) but whose decoded programs differ hashed identically and the `ink.conflicting_alternate` issue was never raised. The document-bound reference is now tested first and the stream is loaded through it; the decision uses `pdf_is_stream`/`pdf_load_stream` on the raw reference, while the dictionary path continues to use `pdf_is_dict`/`pdf_is_array` (those resolve internally and are safe).

The annotation/ink presence scan was rewritten in the same commit to walk the page dictionary directly (`pdf_lookup_page_obj` + inherited `/Resources`) and to scan raw `/Annots` `/AP` appearance streams, including DeviceN. `pdf_lookup_page_obj` results are borrowed and are never dropped — this follows the Phase 4 ownership rule established from `C:\src\mupdf\source\pdf\pdf-page.c` (`pdf_lookup_page_obj` returns a borrowed reference; `pdf_is_array`/`pdf_is_dict` resolve internally).

### 3.5 CCITT G4 FillOrder (`core/export/TiffWriter.cpp`, `TiffWriter.h`)

libtiff reverses the bit order of each byte on write when FillOrder 2 is requested; the G4 strip bytes therefore only decode correctly when the file declares FillOrder 2 (LSB2MSB). The writer previously declared 1 while writing the reversed bytes. G4 now writes FillOrder 2 and byte-oriented 1-bit codecs remain FillOrder 1 (MSB2LSB). The header documentation was corrected (1 = MSB2LSB, 2 = LSB2MSB). The suite decodes both ways: the canonical MSB-first MuPDF fax decoder must undo the per-byte reversal, and a negative control proves that skipping the reversal does **not** reproduce the input.

## 4. Mutation Evidence

Each mutation was applied to the committed source, built, run, and reverted; the final tree contains no mutation:

| Re-introduced defect | Test observed to fail | Diagnostic |
|---|---|---|
| 1-bit source column fixed at `x` (horizontal mirror ignored) | `testMirror1Bit` (`mirror1b`) | 272 mismatches at m=1 and m=3, first at `(0,0)` |
| `cov = row[comp]` (first pixel repeated across the row) | `test1BitRowIndexing` (`row1b`) | 493 / 204 mismatches per compression/ink combination, e.g. `(4,0:cov114,got0)` |
| Band order not reversed (`band = k`) | `testMirrorPlates` (`mirror`) | 9 banded vertical mirror mismatches |
| `const int isStream = 0` (dead stream branch) | `testConflictingAlternate` (`conflict`) | `ink.conflicting_alternate` not reported |

All four mutations fail with a message naming the pixel or ink, so the tests are not passing for accidental reasons (for example a hash that happens to differ for a different reason).

## 5. Regression Suite

`core/tests/tiff_separation_export_suite.cpp` — one canonical end-to-end suite, 1,327 lines, 17 test functions, `1,002,073` checks, `0` failed. The `argv` single-test switch and all temporary debug output were removed before commit; `main` runs every test unconditionally.

| Test | Pins |
|---|---|
| `testWriter1BitMatrix` | Raw writer: every 1-bit compression × photometric × widths 61/1/7/8/9/15/16/17, multi-strip, white/black/alternating/random; independent T.6 decode via MuPDF, FillOrder negative control, corruption rejection |
| `testPlateCoverage` | Analytical 0/20/…/100 % patches, rich black, spot tints, technical inks (White, Varnish), exact sample values |
| `testPolarityMatrix` | Negative × photometric matrix, stored-sample formula for ink and paper |
| `testMirrorPlates` | 8-bit horizontal/vertical/both against the reference; vertical across diagnostic band boundaries (37 rows, 5 overlap) |
| `testMirror1Bit` | Odd-width (61) packed plates, all three flip combinations, decoded against the 8-bit coverage with the same mapping; nonblank assertion |
| `testThreshold1Bit` | Threshold semantics on the rect fixture, boundary rule (`coverage*100 >= t*255`), ImageDescription threshold suffix |
| `test1BitRowIndexing` | Asymmetric 14-tint vertical stripes; first stripe solid, ≥10 transitions, row contains ink *and* paper; per-pixel comparison at t=50/20 for both photometrics and G4/None |
| `testBanded1BitRefused` | 1-bit + diagnostic banding is refused by the planner |
| `testAbsentInkPolicies` | `BlankPage` / `SkipPage` / `Error` per page |
| `testDeclaredZeroCoverage` | A declared-but-unpainted ink is written as a blank plate (`PresentZeroCoverage` in the manifest); an undeclared ink is `Absent` and skipped — presence is never decided from the 256 px preview |
| `testSelectionInvariance` | Solo Cyan and solo spot plates are sample-for-sample identical to the same plate in the all-inks and 3-ink selections (8-bit and 1-bit), and nonblank |
| `testMultiPageOrdering` | Deterministic per-page/per-ink ordering and page counts |
| `testRefusalGates` | Folded colorants, damaged measurement, banded 1-bit |
| `testConflictingAlternate` | Same spot name with different tint transforms, including stream transforms with identical dictionaries and different bytes |
| `testUnicodeNaming` | Sanitization, `_2` deduplication, exact original name preserved |
| `testTransactionAndCancellation` | Failure injection and cancellation during the batch; no partial publication |
| `testEngineEquivalence` | Plates equal the viewer separation engine (`PdfSeparationEngine`) |

Build note: the MuPDF warning/error callbacks are silenced only in the test's private G4 decoder context, so the expected `format error: overflow in 2d faxd` noise from deliberately corrupted negative-control strips no longer pollutes the run. No production warning behaviour was changed.

## 6. Verification Results

All results below are from the committed recovery head `d826e42`; no source changed after the hashes in §7 were taken.

### 6.1 Main worktree

- Separation suite: `1,002,073 checks, 0 failed`; three consecutive full runs identical, ~2 s each (no intermittent heap/ownership failure).
- `render_golden_test`: **23/23 cases passed**; `testdata/golden/render_hashes.txt` SHA-256 `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` (unchanged).
- Full CTest: **30/30 targets passed**, including `tiff_composite_export_test` (unchanged composite path), `export_job_test`, `export_planner_test` and all Qt/UI suites.

### 6.2 Fresh checkout

Fresh detached worktree of `d826e42` configured with the same Release/Ninja/MSVC 14.44 toolchain, static libtiff 4.7.2 and Qt 6.8.3:

- Configure: OK (only the pre-existing Qt `CMP0156` deprecation warning).
- Build: completed, exit 0.
- CTest: **30/30 passed, 0 failed** (`160.58 s`).
- `tiff_separation_export_test`: `1,002,073 checks, 0 failed`.
- `render_golden_test`: `all passed (23 cases)`; golden hash unchanged.

### 6.3 Protected state

- `git status` in the recovery worktree is clean; only the seven intended files differ from `556081b`.
- `main` = `60862ce`; `pdffix_combined_integration` = `60862ce`; all other worktrees at their previous commits (only `pdffix_desktop` has its pre-existing 13 uncommitted files).
- No merge, rebase, push, tag or release was performed. Phase 8.4 was not started.

## 7. Changed Files

| File | Change |
|---|---|
| `core/export/TiffExportBackend.cpp` | 1-bit per-pixel indexing, horizontal mirror in the packed path, vertical band-order mirror, band cancellation hook |
| `core/export/ExportRasterizer.cpp` | Stream identity from the document-bound reference; `/Annots`/`/AP` scan; inherited resources; DeviceN colorants; borrowed objects never dropped |
| `core/export/TiffWriter.cpp` | G4 strips tagged FillOrder 2; byte-oriented 1-bit stays FillOrder 1 |
| `core/export/TiffWriter.h` | Corrected FillOrder contract documentation |
| `core/tests/export_tiff_test_support.h` | Independent T.6 decoder, 1-bit unpacking, FillOrder negative control, quiet decoder context |
| `core/tests/tiff_separation_export_suite.cpp` | New canonical suite (untracked WIP repaired, completed and committed) |
| `CMakeLists.txt` | `tiff_separation_export_test` executable and CTest registration |

Commits:

```
d826e42 Phase 8.3: add separation TIFF export regression suite
f653283 Phase 8.3: hash tint-transform streams and scan every declared colorant
2cb9fd4 Phase 8.3: correct 1-bit plate row indexing, mirroring and G4 FillOrder
```

Post-commit source hashes (SHA-256), identical before and after the verification runs:

```
9CFCD940C613496E1F3210BA75E0C41EA3B924F6301A9FEB6143DD52B6563D2A  core/tests/tiff_separation_export_suite.cpp
C29C1A5B5B1358DCF5A4FDBA25B2D369A8DDC085AE685F10116E0CC496679C66  core/tests/export_tiff_test_support.h
FE530127966732A2C71A03340B61364643CB05956312836805E8CE1E4F120996  core/export/ExportRasterizer.cpp
EDC7309DBF7481E00C330A4279D9F70EFD0E09F7993850091988DE75F6F3BB76  core/export/TiffExportBackend.cpp
5CBA962C24485354620D9AE5F59D8059B0DC8ED8FBE696775766364A5300593E  core/export/TiffWriter.cpp
97D7D823BBF5FC3DAE65E55007EC2BFCAB1BEC752DDC078ECA22DAEDC40B1E69  core/export/TiffWriter.h
5F90C18678E57A7C7081CCB738C682A8F25858AE2F831E2AAAE625A70BB4D4D6  CMakeLists.txt
```

## 8. Residual Risks & Limitations

- **1-bit output is threshold, not screening.** The file says so in `ImageDescription` (`1-bit Threshold - Not Screened; ink iff coverage*100/255 >= t`). It is a proof/compatibility mode, not a halftone RIP replacement.
- **G4 FillOrder 2 is a deliberate interpretation choice.** It matches the bytes libtiff emits and decodes correctly through MuPDF; a reader that ignores FillOrder entirely (some do) would still see G4, because G4 is defined MSB-first per CCITT. The alternative (pre-reversing the bytes ourselves and tagging FillOrder 1) was not adopted; the current pairing is internally consistent and independently verified.
- **Plate presence is metadata-based.** An ink that is declared in the page's separation resources but paints nothing is `PresentZeroCoverage` and is written blank; only truly undeclared inks are `Absent`. This is intentional (a declared plate must not disappear because a 256 px preview missed it) and is now pinned by `testDeclaredZeroCoverage`.
- **Preview coverage is advisory.** Authoritative coverage is measured at export resolution; the manifest carries the presence result, not the preview.
- **Banded rendering remains diagnostic only.** `allowDiagnosticBanding` is test/probe-only; production `Automatic`/`VerifiedBanded` behaviour is unchanged by this recovery.
- **Interoperability with a real RIP / CorelDRAW / Ghostscript read-back of plates is not performed** in this stage. The suite verifies bytes with libtiff's own reader and MuPDF's independent decoder, not third-party prepress applications.
- **EPS/PostScript remain ON HOLD** per the Phase 8 plan; nothing here changes that.

## 9. Reproduction

```powershell
# main worktree (configured Release/Ninja, PDFFIX_BUILD_TESTS=ON)
ctest --test-dir build --output-on-failure
.\build\tiff_separation_export_test.exe
.\build\render_golden_test.exe
Get-FileHash testdata\golden\render_hashes.txt -Algorithm SHA256
```

Fresh checkout: create a detached worktree at `d826e42`, configure with `CMAKE_BUILD_TYPE=Release`, `PDFFIX_BUILD_APP=ON`, `PDFFIX_BUILD_TESTS=ON`, `CMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64`, `PDFFIX_LIBTIFF_ROOT=D:/ketan/github/pdffix_export_deps/libtiff_prod/install`, `PDFFIX_MUPDF_LIB_DIR=C:/src/mupdf/platform/win32/x64/Release`, build, then run the same three commands. Expected: 30/30 CTest, 23/23 golden, 1,002,073 separation checks with 0 failures.
