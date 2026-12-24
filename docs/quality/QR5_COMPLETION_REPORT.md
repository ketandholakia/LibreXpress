# QR-5: TIFF Export Correctness and Production Safety Completion Report

**Branch:** `quality/core-print-remediation`  
**Starting HEAD:** `a891038` (QR-4A)  
**QR-5 Implementation Commit:** `e6adf28` (`e6adf284ea2a18c9d116799213833c6ba0818fc4`)  
**Approved Golden SHA-256:** `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` (unchanged)  
**Local Executable:** `D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe` (`SHA256: 00DB166FABED29AB6B882ACAAA318DB32BD2FD1A36A5CE232E0DA07C2AA0C28B`)  
**Fresh Detached Executable:** `D:\ketan\github\pdffix_quality_deps\qr5_fresh_build\LibreXpress.exe` (`SHA256: F83AF29D6D3720A6484C52753B95677062FC932943B6E092E6FF77223E7A13B9`)

---

## 1. Executive Summary & GO/NO-GO Recommendation

**Recommendation: GO** for QR-5 owner acceptance and proceeding to QR-6.

All five authorized QR-5 findings (**H12, M1, M2, M3, M4**) were reproduced, fixed, mutation-tested, and verified across both local and clean detached-checkout Release builds (**51/51 CTest**).

---

## 2. Finding Dispositions

| ID | Disposition | Summary of Fix |
|---|---|---|
| **H12** | **Fixed & verified** | `TiffExportBackend::writeBlankPage()` now applies `outputCoverageIsInk(outputCoverageFor(0, polarity), threshold)` and masks unused trailing bits on odd-width 1-bit rows. |
| **M1** | **Fixed & verified** | `TiffExportBackend::exportComposite()` implements 1-bit threshold + MSB packing for `Gray + Bits1`; `ExportForPrintDialog` exposes depth/threshold/photometric/G4 for `Gray` and resets `Bits1` when switching to RGB/CMYK; `CompositeRgb`/`CompositeCmyk + Bits1` and `Gray + Negative` remain rejected. |
| **M2** | **Fixed & verified** | Pinned `libtiff 4.7.2` (`tif_fax3.c::_PutBits` + `tif_write.c`) encodes G4 MSB-first natively; `TiffWriter` and `verifyFile()` now use `FILLORDER_MSB2LSB` (1), verified by `libtiff`, MuPDF `fz_open_faxd` (`reverseStrip=false`), and Pillow 13.0.0. |
| **M3** | **Fixed & verified** | Added cooperative `CancelCheckDevice` (`fz_new_derived_passthrough_device`) in `ExportRasterizer.cpp` (`h_loadPage`, `h_renderBand`) setting `fz_cookie::abort = 1` on the worker thread; FullPage 1200 DPI 4,000-path render cancels in `~51–131 ms` with clean rollback. |
| **M4** | **Fixed & verified** | Composite `inspectDocument()` now runs `h_scanPageInks()` + `h_measurePage()`; `ExportPlanner` and `TiffExportBackend` require `acknowledgeTechnicalInkFold` (`ink.technical_fold_unacknowledged`) when folding technical inks, emit `ink.technical_omitted` when omitted, and fail closed on unknown identity. |

---

## 3. Qualification & Mutation Results

| Check | Local (`release`) | Fresh Detached (`e6adf28`) | Evidence |
|---|---|---|---|
| **Release Build (Compile 4 / Link 1)** | PASS (`[104/104]`) | PASS (`[283/283]`) | `local_build.log`, `fresh_build.log` |
| **Serial CTest (`-j 1`)** | **51/51 PASS** (`283.49 s`) | **51/51 PASS** (`395.40 s`) | `local_ctest.log`, `fresh_ctest.log` |
| **Rendering Goldens (`23/23`)** | **23/23 PASS** | **23/23 PASS** | `local_goldens.log`, `fresh_goldens.log` |
| **Golden Manifest SHA-256** | `8FB4953F...A5F15D9C` | `8FB4953F...A5F15D9C` | `local_golden_sha256.log`, `fresh_golden_sha256.log` |
| **Scanner Equivalence** | **10,634/10,634 PASS** | **10,634/10,634 PASS** | `local_scanner.log`, `fresh_scanner.log` |
| **JPX Concurrency (`5` rounds)** | **41/41 PASS** (`0` crashes) | — | `local_jpx.log` |
| **QR-3B 10x `phase7_7_integration_test`** | **10/10 PASS** (`61` checks/run) | — | `local_phase7_7_10x.log` |
| **Mutations (H12, M2, M4)** | **3/3 DETECTED** (`EXIT=1`) | — | `mutation_h12_blank_polarity.log`, `mutation_m2_g4_fillorder.log`, `mutation_m4_tech_ack.log` |

---

## 4. Remaining Limitations (Out of QR-5 Scope)

- External commercial RIP / CTP hardware validation and real `>4 GiB` BigTIFF file decoding remain unverified outside internal/Pillow tests.
- Screening / AM-FM halftoning remain out of scope.
- QR-6 (`H7`, `H11`, `M10`, `M11`, `M18`, `M19`) and QR-7 (`H10`, `M12–M17`, `M20`) remain open for their respective phases.
