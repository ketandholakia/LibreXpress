# OE-5B-R2: Integrated Overprint Correction Report

## Status
**QUALIFIED & OWNER-CONFIRMED** on `quality/core-print-remediation` (implementation commit `50934bf`).
The owner confirmed that colour replacement and overprinting now work correctly on the original production PDF.
QR-6 remains unstarted and requires separate authorization.

## 1. Root Cause Analysis
Local inspection of the owner's production PDF (without committing or uploading confidential artwork) revealed three interacting defects in `core/ColorReplace.cpp` when enabling overprint (`OPM = 1`) on production PDFs containing mixed `ExtGState` dictionaries, `b*` (fill+stroke) operators, and multi-`Tj` text blocks:

1. **`ExtGState` `/op` vs `/OP` ordering (`oe5aGsStrokeOp`):**
   - In PDF (ISO 32000-1 §8.4.5), `/OP` sets both stroke and fill overprint only when `/op` is not specified in the same `ExtGState` dictionary.
   - The production PDF contained `/GS18 << /op false /OP true /OPM 0 >>`. When MuPDF invoked `op_gs_op(0)` followed by `op_gs_OP(1)`, `oe5aGsStrokeOp` unconditionally overwrote `state.fillOverprint = true`, corrupting tracked fill-overprint state.
2. **Text-show `gs` splitting inside `BT ... ET` (`oe5aTextShow`):**
   - `oe5aTextShow` emitted `/PdffixOe5aGSx gs ... /PdffixOe5aGSy gs` around every individual `Tj`/`TJ` call inside `BT ... ET`.
   - Emitting `gs` between consecutive `Tj`/`TJ` calls forced MuPDF to flush `fz_text` runs separately, increasing the reopened `PageObjects` count (`11,121` -> `11,207`) and causing `verifyOe5aObjects` to fail with `"The reopened output objects could not be verified."`.
3. **Shared `OPM` verification on `B`/`b`/`B*`/`b*` (`verifyOe5aObjects`):**
   - For a `b*` (fill+stroke) operator where the stroke matched an `OPM=1` rule and the non-matching fill had `fillOverprint == false`, `Oe5aProcessor` legitimately updated shared `OPM=1` (which has zero effect on a non-overprinting fill).
   - `ObjectScanner` emits two separate `PageObject` records for `b*` (one fill, one stroke), and `verifyOe5aObjects` falsely rejected the non-overprinting fill half for having `after.opm == 1`.

In addition, `0 0 0 1` black objects in the production PDF already had `op=true` and `OPM=0` (which knocks out C/M/Y in PDF unless `OPM=1` is selected).

## 2. Corrections Implemented (`50934bf`)
- **`core/ColorReplace.cpp`:**
  - Added `sawFillOpInGs` tracked across `oe5aGsBegin` / `oe5aGsEnd` so `oe5aGsStrokeOp` only sets `fillOverprint` when `/op` was not explicitly set in the current `ExtGState`.
  - Added `oe5aEndTextOverride` coalescing inside `BT ... ET` so consecutive matching text-show operators share one `gs`/colour override and restore cleanly at any colour, `gs`, `Tr`, `Tf`, `q`, `Q`, or `ET` boundary.
  - Updated `verifyOe5aObjects` (`opmAllowedOnNonOverprinting`) to allow a shared `OPM` change on an unmatched, non-overprinting (`!fillOverprint && !strokeOverprint`) object only when a rule in `rules` explicitly requested that `OpmChange`.
- **`core/tests/oe5a_print_overprint_test.cpp`:**
  - Added Scenario 25 reproducing `/GS18` (`/op false /OP true /OPM 0`) + `b*` + multi-`Tj` `BT ... ET` with `OPM=1` verification and post-`ET` restoration on a pre-`BT` stroke (`0 1 0 0 K` + `re S`).
  - Added Scenario 26 covering the Stage D rich-black replacement workflow (`C60 M60 Y60 K100` -> `C0 M0 Y0 K100`, `Fill overprint: Enable`, `OPM: 1`) against an independently authored expected PDF and separation-plane comparison, plus multiple-rule precedence.
  - Added Scenario 27 (Gate 3) verifying that a subsequent dependent overprinting paint (`/GS20 gs`, `op=true, OPM=0`) retains `OPM=0` after `b*` (`OPM=1`) and matches an independently authored expected PDF, proving `opmAllowedOnNonOverprinting` does not mask unintended OPM changes on subsequent dependent paints.
- **`app/tests/oe1a_properties_panel_test.cpp`:**
  - Fixed a race in `openAndWait()` by requiring `!window.engineBusyForTest()` before returning.

## 3. Mutation & Non-Masking Verification (`spikes/evidence/oe5b_r2_overprint/mutation_verification.log`)
All 5 targeted mutations against `core/ColorReplace.cpp` were detected (`rc != 0`), while the unmutated baseline (including Scenario 27) passed (`rc = 0`):
- `baseline_control`: `rc=0` -> **PASS**
- `M1_ignored_fill_overprint`: `rc!=0` (`replaceColorsInFile` failed at line 175) -> **PASS (detected)**
- `M2_incorrect_OP_op_precedence`: `rc!=0` (`saveVerifiedReplacement` failed at line 454) -> **PASS (detected)**
- `M3_unintended_shared_OPM_and_masking_check`: `rc!=0` (`saveVerifiedReplacement` failed at line 199) -> **PASS (detected)**
- `M4_gs_leakage_to_unrelated_paints`: `rc=1` (`saveVerifiedReplacement` failed at line 231) -> **PASS (detected)**
- `M5_incorrect_text_override_restoration`: `rc!=0` (`saveVerifiedReplacement` failed at line 454) -> **PASS (detected)**

## 4. Qualification Results
- **Authoritative Release executable:** `E:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe`
  - **SHA-256:** `246EBFF165ED4CEBBC0492FC80608479E1C838A38B06524A82C6125E39B9B9BC`
- **Local Release CTest (`-C Release -j 1`):** **55/55 passed** in 324.00 s (after Scenario 25/27 test strengthening).
- **Fresh detached-checkout Release build (`50934bf`, `[294/294]`):** **55/55 passed** in 219.31 s (and re-run on the final commit).
- **UI stability (`--repeat until-fail:5`):**
  - `oe1a_properties_panel_test`: **5/5 passed** (88.17 s)
  - `oe3_replacement_ui_test`: **5/5 passed**
  - `oe5a_integrated_ui_test`: **5/5 passed** (25.60 s combined with `oe3_replacement_ui_test`)
- **Image navigation (`phase7_7_integration_test --repeat until-fail:10`):** **10/10 passed** in 32.06 s.
- **Rendering goldens (`render_golden_test`):** **23/23 passed**; `testdata/golden/render_hashes.txt` SHA-256 unchanged (`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`).
- **Scanner equivalence (`scanner_equivalence_test`):** **10,634 checks, 0 failures**.
- **JPX concurrency (`phase7_4_jpx_repro.py`, rounds=5; `local_jpx_41.log`):** **41 child runs (`ok(rc=0)`), 0 crashed/abnormal terminations**.
- **Owner production PDF:** Owner confirmed colour replacement and overprinting work correctly; owner acceptance passed.

## 5. Remaining Limitations
- `OPM: Preserve` intentionally preserves existing `OPM=0` when the user does not select `OPM 1` (ISO 32000-1 `0 0 0 1 k` with `OPM=0` still knocks out C/M/Y).
- Unsupported spot, DeviceN, Form XObject, Pattern, Type 3, and ambiguous colour-space restrictions remain unchanged.
- External RIP/hardware plate validation and QR-6 (`H7`, `H11`, `M10`, `M11`, `M18`, `M19`) remain open pending separate authorization.
