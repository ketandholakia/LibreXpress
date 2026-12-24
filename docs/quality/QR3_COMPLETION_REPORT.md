# QR-3 Completion Report — Overprint, Clipping and Graphics-State Correctness

**Status: QR-3 complete — GO for owner review only. QR-4+ and public release remain NO-GO without new authorization.**

## 1. Branch, Starting HEAD and Final HEAD
- **Branch:** `quality/core-print-remediation`
- **Starting HEAD:** `f747282eef3c362938bd631113a832fb4aba5afd`
- **Qualified implementation/test commit:** `9ee188b` (`test(qr3): add independent separation-plane and graphics-state qualification suite`)
- **Documentation & evidence commit:** follows `9ee188b`.

## 2. Commit Inventory
- `50638e8` — `docs(qr3): audit graphics state and design QR-3 Fixups architecture`
- `b4a682b` — `core(qr3): fix H1/H2/H3/M5/M6/M8 graphics-state, clipping, Form, and spot-conflict correctness`
- `9ee188b` — `test(qr3): add independent separation-plane and graphics-state qualification suite`

## 3. Baseline Verification
- Golden SHA-256 verified unchanged (`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`).
- Baseline gate (`core_test`, `quality_qr2_core_test`, `render_golden_test`) passed 3/3 before production edits.

## 4. Findings Reproduced and Corrected
- **H1 (`core/Fixups.cpp`, `core/Preflight.cpp`, `core/PdfSeparationEngine.cpp`):**
  - `gsFillOn` now sets `/op true /OPM 1` without touching `/OP`; `op_gs_OPM` is hooked and `gsRestore[8]` restores exact `(op, OP, OPM)`.
  - `Preflight.cpp` and `Fixups.cpp::previewFixups` now require `o.overprint && o.opmKnown && o.opm == 1` for 100% K black text.
  - `PdfSeparationEngine.cpp` now enables separation overprint simulation unconditionally when `seps == nullptr`, fixing MuPDF 1.28.7's `fz_page_uses_overprint()` `/OP`-only check that missed fill-only `/op true`.
  - `overprintPlatesIntact` tolerates <= 8/255 antialiased 1-pixel fringe around covered target ink.
- **H2 (`core/Fixups.cpp`):**
  - Path construction operators (`m/l/c/v/y/h/re`) and clipping (`W`/`W*`) are buffered until `n` or paint (`S/s/F/f/f*/B/B*/b/b*`).
  - Non-clipping paths emit `q [w] [gs] <path> <paint> Q`; clipping paths emit `[w] [gs]` before `<path>` and restore `[w] [gs]` after `<paint>` without `q/Q`, preserving the clip region.
- **H3 (`core/Fixups.cpp`):**
  - `options.recurse = 0` for `Filter`; a bounded pre-pass (`scanPageForms`, depth <= 32, cycle-guarded) records inherited state per Form XObject. Uniform-state Forms are filtered in-place (`pdf_new_indirect` + `pdf_filter_xobject_instance`) with their exact inherited state; conflicting/unsupported shared Forms are left untouched and reported in `skippedForms`.
- **M5 (`core/Fixups.cpp`):**
  - Hooked `op_G`, `op_RG`, `op_sc_pattern`, `op_SC_pattern`, `op_sc_shade`, `op_SC_shade` so fill and stroke dieline states clear independently on color-space/color transitions.
- **M6 (`core/Fixups.cpp`):**
  - `gsFillOn` sets only `/op true /OPM 1` (never `/OP true`). `fillCs`/`fillColor` detects `/DeviceCMYK cs 0 0 0 1 sc` consistently with `previewFixups`. Combined fill+stroke text (`2 Tr` / `6 Tr`) with `OP && OPM==0` is conservatively skipped.
- **M8 (`core/Fixups.cpp`):**
  - `checkSpotMappingConflicts` checks all `/Separation` color spaces across indirect objects and `/Page`/`/XObject` `/Resources/ColorSpace` dictionaries in both `previewFixups` and `applyFixups`, refusing conflicting alternate spaces or tint-transform functions/streams.

## 5. Independent Separation-Plane Qualification (`quality_qr3_core_test`)
- H1/M6: 100% K text over Cyan (`k` and `/DeviceCMYK cs ... sc`, plus existing `/op true /OPM 0`) matches independently authored expected PDF plates pixel-for-pixel (`Cyan=255` under text); negative control (`orig` knockout) differs; near-black, rich black, Gray, RGB, and `2 Tr` with `OP && OPM==0` excluded/skipped; following objects retain original `op/OP/OPM`.
- H2: Hairline `W S` clip followed by `0 0 200 200 re f` matches expected PDF pixel-for-pixel (`Black=255` inside `[0..100,0..100]`, `Black=0` outside).
- H3: Inherited-color Form overprints Cyan; Form-local `/PdffixOPfill` collision handled cleanly; conflicting shared Form left untouched and reported skipped.
- M5: `0 G` after `/Die CS 1 SC` clears `dieStroke` and matches expected PDF pixel-for-pixel.
- M8: Conflicting same-name spot definitions refused in both `previewFixups` and `applyFixups` with no output file written.

## 6. Mutation-Test Results
- `spikes/evidence/quality/qr3/mutation_h1_opm.log`: Disabling `/OPM 1` in `gsFillOn` failed `quality_qr3_core_test` at line 155.
- `spikes/evidence/quality/qr3/mutation_h2_clip.log`: Forcing `q/Q` around clipping paths failed `quality_qr3_core_test` at line 273 (`Black` plate differed by 30,000 pixels).
- `spikes/evidence/quality/qr3/mutation_m8_conflict.log`: Disabling `checkSpotMappingConflicts` failed `quality_qr3_core_test` at line 413.

## 7. Local and Fresh-Checkout Qualification
- **Local Release build (`spikes/evidence/quality/qr3/local_build.log`):** Exit 0 (`[89/89]`), `ninja: no work to do` (`local_ninja_dry_run.log`).
- **Local serial CTest (`spikes/evidence/quality/qr3/local_ctest.log`):** **48/48 PASSED** in 364.69 s.
- **Fresh detached-checkout Release build (`spikes/evidence/quality/qr3/fresh_build.log`):** Exit 0 (`[275/275]`), `ninja: no work to do` (`fresh_ninja_dry_run.log`).
- **Fresh serial CTest (`spikes/evidence/quality/qr3/fresh_ctest.log`):** **48/48 PASSED** in 155.99 s. (Initial attempt had a 15 s UI wait timeout on `phase7_7_integration_test`, retained in `fresh_ctest_attempt1.log`.)
- **Golden, scanner & JPX:** **23/23** rendering goldens passed locally (`local_goldens.log`) and fresh (`fresh_goldens.log`); golden SHA-256 unchanged (`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`); `scanner_equivalence_test` **10,634 checks, 0 failures** (local & fresh); `phase7_4_jpx_repro.py` **10/10** scenarios `ok(rc=0)` (`local_jpx.log`).
- **Protected worktrees:** `spikes/evidence/quality/qr3/protected_worktrees.log` confirms all unrelated worktrees remain untouched.

## 8. Final Executable Path and SHA-256
- **Local executable:** `D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe`
  - **SHA-256:** `3682331C2B1AB3945496FDC298341487C0A688CCA003F48814217C246F8A4A25`
- **Fresh executable:** `D:\ketan\github\pdffix_quality_deps\qr3_fresh_build\LibreXpress.exe`
  - **SHA-256:** `12F305863961777A8AA19205C0250B23440DC9959CBB9A002082EDA621855154`

## 9. Remaining Risks and Owner Acceptance Checklist
- External production RIP/CTP validation remains pending (automated qualification uses MuPDF 1.28.7 separation rendering).
- H4, M7, M19, H6 (QR-4), H12/M1-M4 (QR-5), H7/H11/M10-M11/M18 (QR-6), and H10/M12-M17/M20 (QR-7) remain open for their respective phases.
- **Owner visual checklist:** Use `D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe` with `testdata\phase3_black_overlap.pdf`, `testdata\phase3_black_text_form.pdf`, `testdata\phase3_dieline.pdf`, `testdata\phase3_hairlines.pdf`, and `testdata\cmyk_spot_test.pdf` to visually verify Before/After, Live Preview, Save As, and Light/Dark UI diagnostics.

## 10. GO/NO-GO Recommendation
**GO for owner review of QR-3.** **NO-GO to start QR-4** without separate owner authorization.
