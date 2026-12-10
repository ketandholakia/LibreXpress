# ICC Rendering Difference Report (Mandatory Approval Gate)

- **Combined branch / worktree**: `integration/phase7-hover-icc` in `D:\ketan\github\pdffix_combined_integration`
- **Provenance**:
  - `main`: `39ed588`
  - Phase 7 checkpoint: `86ad89e` (golden hashes 23/23 unchanged)
  - Mouse Hover Inspector checkpoint: `51d5472` / `3889398` (golden hashes 23/23 unchanged)
  - ICC fix checkpoint: `9455022` (merging `fix/flattened-rgb-icc` `f513d2e`) + `823e1ff` (`ObjectScanner` RAII ICC guard preserving 16,440 PageObjects)
- **Protected golden file**: `testdata/golden/render_hashes.txt` (held at `main` SHA-256 `D4EEAB9F8DF6B301823CC0890C012653C332677684DDC45CA52A44C32B443854` pending project-owner approval)
- **Visual comparison evidence**: `spikes/evidence/phase7_hover_icc_integration/colour_comparison/<case>/{before.png, after.png, diff_abs.png, diff_amp10x.png, side_by_side.png}`

## 1. Root Cause & Mechanism

1. Previously, `PdfSeparationEngine::loadDocument` called `fz_disable_icc(ctx)`, forcing MuPDF to convert flattened RGB transparency tiles and spot-colour alternate-to-RGB swatches with an unprofiled fallback formula.
2. `fix/flattened-rgb-icc` (`f513d2e`) keeps ICC enabled on `PdfSeparationEngine`'s context and renders plates into `plateColorspace(ctx, doc)` (the document's 4-channel CMYK output intent, or `fz_device_cmyk(ctx)` fallback) in `extractPage()` and `extractRegion()`.
3. `ObjectScanner` (`core/ObjectScanner.cpp`) wraps `PdfSeparationEngine::scanObjects` in an RAII `fz_disable_icc` / `fz_enable_icc` guard (`823e1ff`) so `scanner_equivalence_test` (63 files, 261 pages, 16,440 `PageObject`s) remains 100% invariant.

## 2. Separation & Printing-Data Integrity

Comparing raw separation planes (`plane.pixels` FNV-1a hash and `coveragePercent`) between `pdffix_phase7` (`86ad89e`, pre-ICC) and `pdffix_combined_integration` (`436be42`, post-ICC):
- **`cmyk_spot_test.pdf` (6 planes)**: Cyan (`d6a2c07c6625ec70`, 6.373643%), Magenta (`5cd099edb56a9e90`, 5.709826%), Yellow (`8296f4f51fdb1fe9`, 4.282274%), Black (`75cd187b0de51321`, 4.676843%), `PANTONE 300 C` (`8c9df56f4bbfd915`, 1.429348%), `PANTONE 485 C` (`26127a16263c78c8`, 3.061045%) — **100% byte-identical**.
- **`diecut_overprint.pdf` (5 planes)**: C/M/Y/K (`513674bcd9d63383`, 0%) and `DieCut` (`904f97bb87e8fc6d`, 11.109639%) — **100% byte-identical**.
- **`bleed_fix_mirror_spot.pdf` (5 planes)**: C/M/Y (`513674bcd9d63383`, 0%), K (`02ffb39bd27e32a1`, 1.245276%), `SpotBlue` (`3062d8f2f64aeaf1`, 98.753288%) — **100% byte-identical**.
- **`phase3_black_modes.pdf` (4 planes)** & **`phase3_black_overlap.pdf` (4 planes)**: **100% byte-identical**.
- **`image_icc.pdf` (4 planes, RGB/ICC image)**: Intentionally changed from unprofiled fallback (`C=0.000% M=5.720% Y=4.792% K=3.089%`) to ICC-managed separation (`C=0.443% M=6.400% Y=5.864% K=2.553%`).

## 3. Independent Colour Accuracy Evidence

Spot alternate CMYK values converted via `PIL.ImageCms` (LittleCMS2, `testdata/icc/artifex_cmyk_swop.icc` → sRGB) vs MuPDF ICC `stageSpotAppearance`:

| Spot Ink | CMYK Alternate | Before (No-ICC) | After (MuPDF ICC) | Independent `ImageCms` SWOP→sRGB |
|---|---|---|---|---|
| `PANTONE 300 C` | `100/45/0/0` | `(0, 140, 255)` | `(0, 119, 192)` | `(0, 121, 193)` |
| `PANTONE 485 C` | `0/91/76/0` | `(255, 23, 61)` | `(239, 61, 66)` | `(239, 66, 71)` |
| `DieCut` | `0/100/0/0` | `(255, 0, 255)` | `(236, 0, 140)` | `(236, 20, 141)` |
| `SpotBlue` | `100/70/0/0` | `(0, 77, 255)` | `(0, 90, 170)` | `(0, 93, 171)` |

## 4. All 23 Golden Rendering Cases

### 13 Unchanged Cases (Byte-Identical)
`icc_transform_lattice` (`32eb1b9681944098`), `spot_simple_solo_magenta` (`9eada3841a879694`), `spot_proof_no_spots` (`56c78b251a4d75c5`), `spot_proof_solo_magenta` (`b310231d6029a9d5`), `icc_proof_no_spots` (`faedbe5f98db43cf`), `icc_proof_solo_magenta` (`8a7ad9335a54c0c0`), `overprint_black_modes_simple` (`eb95515db7a08af4`), `overprint_black_modes_proof` (`41ba5b3563e99934`), `overprint_black_overlap_proof` (`90450a054bc527ac`), `overprint_black_overlap_icc` (`8433d6bd4da26af2`), `before_after_after_simple` (`1fc97963b2a13c7a`), `before_after_after_proof` (`b93e28db1fd6641f`), `before_after_after_icc` (`249dee6f58da0f19`).

### 10 Changed Cases (Expected ICC Spot-Swatch Differences)

| Case | Fixture | Old Hash (`main`) | Proposed Hash (`f513d2e`) | Changed Pixels | Max Ch Diff | Mean Ch Diff | Recommendation |
|---|---|---|---|---:|---:|---:|---|
| `spot_simple_all` | `cmyk_spot_test.pdf` | `867cf8e54cae162d` | `d901183b14039664` | 42,622 / 904,800 (4.71%) | 63 | 0.997 | **Approve** |
| `spot_simple_no_black` | `cmyk_spot_test.pdf` | `e64453b6f707643b` | `b5f3ccf21c0161ac` | 42,622 / 904,800 (4.71%) | 63 | 1.002 | **Approve** |
| `spot_simple_tac` | `cmyk_spot_test.pdf` | `42bfe828f9da1bf4` | `127665ca79943f11` | 42,622 / 904,800 (4.71%) | 63 | 0.997 | **Approve** |
| `spot_proof_all` | `cmyk_spot_test.pdf` | `4624269cccdcb143` | `af91b1f9a4603dba` | 42,622 / 904,800 (4.71%) | 63 | 0.998 | **Approve** |
| `icc_proof_all` | `cmyk_spot_test.pdf` | `a5c57074674477ed` | `f6998c85e10cdeb3` | 42,622 / 904,800 (4.71%) | 63 | 0.998 | **Approve** |
| `icc_proof_tac` | `cmyk_spot_test.pdf` | `ebb0dc66f6bcba5a` | `33fc2ded63e1708c` | 42,622 / 904,800 (4.71%) | 63 | 0.998 | **Approve** |
| `overprint_dieline_simple` | `diecut_overprint.pdf` | `a151360abd6ca2d5` | `99ee1d3f8c6d1bb5` | 71,824 / 640,000 (11.22%) | 115 | 4.962 | **Approve** |
| `overprint_dieline_proof` | `diecut_overprint.pdf` | `a151360abd6ca2d5` | `99ee1d3f8c6d1bb5` | 71,824 / 640,000 (11.22%) | 115 | 4.962 | **Approve** |
| `spot_mirror_edges_simple` | `bleed_fix_mirror_spot.pdf` | `0b7124fbdf11c558` | `da011afa44460e39` | 633,006 / 640,000 (98.91%) | 85 | 32.241 | **Approve** |
| `before_after_before_icc` | `cmyk_spot_test.pdf` | `a5c57074674477ed` | `f6998c85e10cdeb3` | 42,622 / 904,800 (4.71%) | 63 | 0.998 | **Approve** |

**Status**: **Pending project-owner approval**. `testdata/golden/render_hashes.txt` and `kHashFileSha256` remain unchanged until authorized.
