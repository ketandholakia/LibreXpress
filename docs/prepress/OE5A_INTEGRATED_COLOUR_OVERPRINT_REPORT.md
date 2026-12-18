# OE-5A: Integrated Colour and Overprint Editor — Qualification Report

- **Branch:** `quality/core-print-remediation`
- **Starting Baseline (QR-5B accepted):** `7de4ee97504cb56069393d1df29320f5d8936113` (`7de4ee9`)
- **Milestone Commits:**
  1. `77025c9` — `OE-5A: feasibility fixtures and graphics-state qualification`
  2. `8eaa5f7` — `OE-5A: qualified overprint rule model and core transformation`
  3. `3b7f770` — `OE-5A: integrated colour and overprint dialog`
  4. `ad7e17d` — `OE-5A: application regression and publication safeguards`
  5. `c3e22c5` — `OE-5A: tighten Form verification and record 10/10 mutation coverage`
- **Local Release Executable:** `D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe`
  - SHA-256: `6570E6B91E6B9F3E8AC6C3914C28C7BDEE17A0E4D2ACA2B3072BEF70108F622F`
- **Fresh Detached Checkout Executable (`c3e22c5`):** `D:\ketan\github\pdffix_quality_deps\oe5a_fresh_build\LibreXpress.exe`
  - SHA-256: `C5D79F71C84F81075D4EAF39BFDBD1AF71D75A707F25A9F04E78E0D1CA2808E4`
- **Approved Golden Manifest (`testdata/golden/render_hashes.txt`) SHA-256:**
  - `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` (unchanged)

## 1. Architecture Audit & Stage A Feasibility

- **Why `pdf_new_color_filter` alone is insufficient:** MuPDF's `pdf_new_color_filter` (`colorRewrite`) only rewrites colour-setting operands without distinguishing fill vs stroke channels and cannot buffer path construction or inject/restore `ExtGState` (`gs`) around individual paint events.
- **Qualified Solution (`Oe5aProcessor` in `core/ColorReplace.cpp`):** Follows the QR-3/QR-3A graphics-state isolation architecture inside `pdf_filter_page_contents(..., recurse = 0)`, tracking explicit `DeviceCMYK` and qualified `Separation` fill/stroke colours, PDF 1.7 `/OP` + `/op` + `/OPM` semantics (matching MuPDF `pdf_run_gs_OP`), `q`/`Q`, `BT`/`ET`/`Tr`/`Tf`, buffered path construction (`m`/`l`/`c`/`v`/`y`/`h`/`re`/`W`/`W*`), mid-path `cm` refusal (`pathDirty`), and shared-OPM conflict refusal on combined fill+stroke (`B`/`b`/`B*`/`b*`, `Tr 2`/`6`).
- **Stage A Evidence:** `oe5a_stage_a_feasibility_test.exe` passed 14/14 scenarios (`spikes/evidence/oe5a_colour_overprint/stage_a_feasibility.log`).

## 2. Supported & Unsupported Matrix

- **Supported:**
  - Colour-only replacement (`DeviceCMYK` and qualified Form-free `Separation` tint) preserving original `op`/`OP`/`OPM`.
  - Overprint-only replacement (`changeColor = false`) preserving source colour operands and ink identity.
  - Combined colour + overprint replacement as one coherent `ReplaceRule`.
  - Independent matching channels (`Fill and stroke`, `Fill only`, `Stroke only`), with incompatible `FillOnly`+`StrokeOP` / `StrokeOnly`+`FillOP` rejected in both core and UI.
- **Unsupported / Fail-Closed:**
  - Current-page replacement (`pageIndex >= 0`), `DefaultCMYK`/`DefaultRGB`/`DefaultGray`, fallback `ICCBased CMYK`, inheriting Forms/Patterns/Type 3/SMask (`!Resources`), repaired PDFs, stencil `imagemask`, Type 3 text, mid-path `cm`, and combined fill+stroke shared-OPM conflicts where an unmatched channel has active overprint.
  - Legacy `ConvertToCmyk` (`anySpot`) remains colour-only and explicitly rejects overprint or channel-scoped modifiers.

## 3. Verification & Mutation Results

| Gate | Local Release | Fresh Detached (`c3e22c5`) | Evidence |
|---|---:|---:|---|
| Release build (compile pool 4, link pool 1) | PASS | PASS (`292/292`) | `spikes/evidence/oe5a_colour_overprint/local_build.log`, `fresh_build.log` |
| Serial CTest (`-j 1`) | **54/54** (394.82 s) | **54/54** (317.35 s) | `spikes/evidence/oe5a_colour_overprint/local_ctest.log`, `fresh_ctest.log` |
| `render_golden_test.exe` | **23/23** | **23/23** | `spikes/evidence/oe5a_colour_overprint/local_goldens.log`, `fresh_goldens.log` |
| `scanner_equivalence_test.exe` | PASS (exit 0) | PASS (exit 0) | `spikes/evidence/oe5a_colour_overprint/local_scanner.log`, `fresh_scanner.log` |
| `phase7_7_integration_test.exe` (10x repeat) | **10/10** | — | `spikes/evidence/oe5a_colour_overprint/local_phase7_7_10x.log` |
| `oe5a_print_overprint_test.exe` (24 scenarios + TIFF) | PASS (failures=0) | PASS | `spikes/evidence/oe5a_colour_overprint/oe5a_print_test.log` |
| `oe5a_integrated_ui_test.exe` + Light/Dark shots | PASS (failures=0) | PASS | `oe5a_ui_test.log`, `oe5a_dialog_light.png`, `oe5a_dialog_dark.png` |
| Mutation Testing (10/10 categories) | **10/10 DETECTED** | — | `mutations.log`, `mutations_part2.log` |

## 4. Owner Acceptance Checklist & Recommendation

- Verify **Replace Matching Colour** (`Edit → Replace Matching Colour...` or Properties button):
  1. Confirm **Fill overprint**, **Stroke overprint**, and **OPM (shared)** default to **Preserve** and observed overprint/OPM is shown honestly (`On`, `Off`, `Mixed`, `Unknown`).
  2. Test **Overprint-only** (`Fill only` + `Fill overprint: Enable`, `OPM: 1`) on overlapping `0/0/0/1` over `1/0/0/0` Cyan; inspect **Before/After** and **Separations** panel (`Cyan` remains `100%` under black).
  3. Test **OPM 0 vs OPM 1** on zero-component CMYK (`0/1/0/0` over `1/0/0/0`), export via **Export for Print** (`QA-05`), and verify separated Cyan plate TIFFs.
  4. Test **Combined colour + overprint**, **Reset**, **Cancel**, and **Save with replacements as...** + reopen.
- **Recommendation:** **GO** for OE-5A owner visual and print acceptance.
