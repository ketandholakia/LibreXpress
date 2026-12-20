# OE-5B: Colour Replacement Eligibility Correction and Capability-Specific Admission

## Root cause
- `app/MainWindow.cpp` passed one page-wide `sampleRestriction` derived from
  `PageObjects::cmykReplacementSampleSafe` into `InkColourReplacementDialog`, which disabled
  source, colour, overprint, scope and Apply controls together.
- `core/ObjectScanner.cpp` (`sampleResourcesSafe` / `canSampleCmyk`) rejected a page when its
  resource dictionaries merely *contained* ICCBased/Indexed/Lab/CalRGB/CalGray colour spaces,
  `DefaultCMYK`, Type 3 fonts, soft-mask `G` states, Forms or annotation `/AP` entries, even when
  the selected path was an unrelated DeviceCMYK vector object.
- `core/ColorReplace.cpp` (`checkReplacementResources`) rejected every page with `DefaultCMYK`,
  `DefaultRGB`, `DefaultGray`, inheriting Form/SMask/Pattern/Type3 resources, or ICCBased CMYK
  fallback whenever any modern (`explicitOnly`) rule was saved.

## Correction
- **Object-aware resource admission:** scanner rejects colour only for actual substitution hazards:
  a `DefaultCMYK` that does not resolve to `/DeviceCMYK`, or a failed 4-component ICCBased CMYK
  profile that silently falls back to device values. Unrelated colour spaces, annotation
  appearances, soft-mask states, Forms and Type 3 fonts no longer disable page colour admission.
- **Capability-specific admission:** `CmykReplacementAdmission` carries independent
  `colourRestriction` and `overprintRestriction`. Overprint-only editing remains admitted when
  colour interpretation is ambiguous. Unqualified scans default to restricted.
- **Per-object safeguards:** Type 3 glyph text is rejected as an ink sample in
  `core/InkComponentModel.cpp`; pattern-tile and non-path/text rules remain.
- **Apply-time preservation:** explicit replacements retain all original page resource categories
  (`ColorSpace`, `ExtGState`, `Font`, `XObject`, `Pattern`, `Properties`, `Shading`) after
  filtering. Resource checks now apply only to colour-changing rules and reject a page
  `DefaultCMYK` that substitutes DeviceCMYK or a genuine ICCBased CMYK fallback ambiguity.
  `/DefaultCMYK /DeviceCMYK` is semantically identical to the default and is admitted and
  preserved; overprint-only rules bypass colour-resource checks because they leave colour
  operands untouched.
- **Dialog:** colour inputs and the source/overprint controls are gated independently; a colour
  restriction still permits an overprint-only rule, and an overprint restriction still permits a
  colour rule.

## Regression coverage
- Added `core/tests/oe5b_eligibility_test.cpp` (registered in `CMakeLists.txt`) covering:
  production-style resource-rich page admission; independent colour/overprint restrictions for
  DefaultCMYK and broken ICCBased CMYK; Type 3 sample rejection; end-to-end save and scan of the
  resource-rich page; `/DefaultCMYK /DeviceCMYK` admission and preservation; apply-time refusal
  of a substituting DefaultCMYK for colour; overprint-only save on such a page.
- Updated `core/tests/oe3_replacement_test.cpp`: a self-referential `DefaultCMYK /DeviceCMYK` page
  is now admitted and saved (previous assertion expected refusal).
- Extended `app/tests/oe5a_integrated_ui_test.cpp` with capability-specific admission checks:
  colour inputs disabled while overprint controls stay enabled, an overprint-only rule is created
  with `changeColor == false`, both restrictions disable Apply, and the MainWindow flow on a page
  with substituting `DefaultCMYK` yields one overprint-only rule.

## Verification (2026-12-20 — OE-5B-R1 Closure)
- **Task A (`oe3_replacement_ui_test`):**
  - *Root cause:* `testdata/oe2_inks/icc.pdf` embeds a valid 4-component `Artifex CMYK SWOP Profile` (`[/ICCBased 10 0 R]`). Under OE-5B, a valid `ICCBased` resource does not trigger a page-level `DefaultCMYK`/fallback ambiguity restriction (`cmykAdmission.colourRestriction` is empty). Object 0 is still accurately classified as `ObservedSpaceClass::ICCBased` (not `DeviceCMYK`), so `replacementInk0..3`, `replacementFillOverprint`, and `replacementApply` remain disabled, while `replacementValidation` reports `"This paint is unavailable as a DeviceCMYK match sample."` instead of the legacy page-wide `"ambiguous"` message.
  - *Correction:* Updated `app/tests/oe3_replacement_ui_test.cpp` to assert `cmykAdmission` emptiness, disabled colour/overprint/Apply controls, and the per-object diagnostic on `icc.pdf`, and added a separate negative fixture (`broken_icc_fallback.pdf`) proving that a broken 4-component `ICCBased` CMYK profile falling back to device values still sets `colourRestriction`, disables `replacementInk0`, keeps `replacementFillOverprint` enabled (OE-5B), and displays `"ambiguous"`.
- **Task B (`oe5a_integrated_ui_test`):**
  - *Root cause:* In section 3 (`oe5b_defaultcmyk.pdf`), `QFile f(ambPath)` was written without `f.flush()` / `f.close()` before `win.openPath(ambPath)`, leaving a 0-byte file on disk. MuPDF failed to open the empty file (`cannot find version marker` / `no objects found`) and `MainWindow::openPath` displayed a modal `QMessageBox::warning`, blocking the offscreen event loop until CTest's 180 s timeout.
  - *Correction:* Added explicit write-length checks, `CHECK(f.flush())`, and `f.close()` before `win.openPath(...)` in `app/tests/oe5a_integrated_ui_test.cpp`.
- **Native Release Qualification:**
  - Full Release build (`cmake --build "E:/ketan/github/pdffix_quality_deps/release" --parallel 4`): clean (`ninja: no work to do` after test targets built).
  - `LibreXpress.exe` SHA-256: `C8DD22C34FA4175487FD24D90E0E9105681EC31105704AF7B999C2E84CC010BD`.
  - Full CTest (`-C Release -j 1`): **55/55 passed** in 245.45 s.
  - Fresh detached-checkout Release build (`a363b7a`, `[294/294]`) and full CTest (`-C Release -j 1`): **55/55 passed** in 199.36 s.
  - Focused CTest (`oe3_replacement_test`, `oe5a_print_overprint_test`, `oe5b_eligibility_test`, `oe3_replacement_ui_test`, `oe5a_integrated_ui_test`): **5/5 passed** in 7.31 s.
  - Consecutive UI repeats (`--repeat until-fail:5`): `oe3_replacement_ui_test` **5/5 passed**; `oe5a_integrated_ui_test` **5/5 passed** (26.62 s total).
  - `render_golden_test`: **23/23 passed**; `testdata/golden/render_hashes.txt` SHA-256 unchanged (`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`).
  - `scanner_equivalence_test`: **10,634 checks, 0 failures**.
  - `phase7_7_integration_test` (`--repeat until-fail:10`): **10/10 passed** in 34.59 s.
  - `phase7_4_jpx_repro.py`: **10/10 scenarios passed**, 0 crashed/abnormal terminations.
- **Owner Visual Acceptance Steps:**
  1. Launch `E:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe`.
  2. Open a resource-rich CMYK PDF (containing `Lab`/`Indexed`/`ICCBased` resources, Forms, or Type 3 fonts), select an explicit `DeviceCMYK` fill/stroke, open **Replace Matching Colour**, and verify both CMYK replacement and overprint/OPM controls are active and Before/After preview + Save As preserve untargeted artwork.
  3. Open a PDF with substituting `/DefaultCMYK` (e.g. `/DefaultCMYK /DeviceRGB`), select a `DeviceCMYK` object, and verify colour inputs are disabled with the `DefaultCMYK` restriction message while overprint/OPM controls remain active for overprint-only editing.
  4. Open `testdata/oe2_inks/icc.pdf`, select object 0, and verify colour, overprint, and Apply controls are disabled with `"This paint is unavailable as a DeviceCMYK match sample."`.
