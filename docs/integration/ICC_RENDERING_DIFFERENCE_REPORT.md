# ICC Rendering Difference Report (Mandatory Approval Gate)

- **Integration branch**: `integration/phase7-hover-icc` (`D:\ketan\github\pdffix_combined_integration`)
- **ICC source commit**: `fix/flattened-rgb-icc` (`f513d2e`)
- **Protected golden file**: `testdata/golden/render_hashes.txt` (held at `main` `39ed588` SHA-256 `D4EEAB9F8DF6B301823CC0890C012653C332677684DDC45CA52A44C32B443854` pending project-owner approval)

## 1. Root Cause & Mechanism

Previously, `PdfSeparationEngine::loadDocument` called `fz_disable_icc(ctx)` to prevent CMYK-to-CMYK re-separation. As a result:
1. Flattened RGB transparency tiles were converted to CMYK via MuPDF's unprofiled fallback formula rather than the document's ICC output intent, causing colour mismatch (flat grey-mauve) against surrounding CMYK artwork.
2. Spot-colour alternate-to-RGB swatches used the unprofiled fallback instead of ICC.

`fix/flattened-rgb-icc` (`f513d2e`) keeps ICC enabled on the engine context and renders plates in `plateColorspace(ctx, doc)` (the document's 4-channel CMYK output intent, or `fz_device_cmyk(ctx)` fallback) in `extractPage()` and `extractRegion()`. `DeviceCMYK` values remain on their exact plates (`combined_integration_test` confirms pure Cyan patch stays >99% C, <1% M/Y/K), `DeviceGray` maps to K only, and RGB/Lab/ICC content is colour-managed.

To preserve `ObjectScanner` and `scanner_equivalence_test` (63 files, 261 pages, 16,440 `PageObject`s), `PdfSeparationEngine::scanObjects` wraps its scan in an RAII `fz_disable_icc` / `fz_enable_icc` guard (`823e1ff`).

## 2. Exact Hash Comparison (23 Cases)

**13 of 23 cases are byte-identical** (`icc_transform_lattice`, `spot_simple_solo_magenta`, `spot_proof_no_spots`, `spot_proof_solo_magenta`, `icc_proof_no_spots`, `icc_proof_solo_magenta`, `overprint_black_modes_simple`, `overprint_black_modes_proof`, `overprint_black_overlap_proof`, `overprint_black_overlap_icc`, `before_after_after_simple`, `before_after_after_proof`, `before_after_after_icc`).

**10 of 23 cases changed** (matching `f513d2e:testdata/golden/render_hashes.txt` bit-for-bit; all 10 render visible spot plates whose RGB display swatches are now ICC-converted):

| Case | Protected `main` Hash | Proposed ICC Hash (`f513d2e`) | Reason |
|---|---|---|---|
| `spot_simple_all` | `867cf8e54cae162d` | `d901183b14039664` | Spot plate RGB swatches now ICC-converted |
| `spot_simple_no_black` | `e64453b6f707643b` | `b5f3ccf21c0161ac` | Spot plate RGB swatches now ICC-converted |
| `spot_simple_tac` | `42bfe828f9da1bf4` | `127665ca79943f11` | Spot plate RGB swatches now ICC-converted |
| `spot_proof_all` | `4624269cccdcb143` | `af91b1f9a4603dba` | Spot plate RGB swatches now ICC-converted |
| `icc_proof_all` | `a5c57074674477ed` | `f6998c85e10cdeb3` | Spot plate RGB swatches + ICC RGB image |
| `icc_proof_tac` | `ebb0dc66f6bcba5a` | `33fc2ded63e1708c` | Spot plate RGB swatches + ICC RGB image |
| `overprint_dieline_simple` | `a151360abd6ca2d5` | `99ee1d3f8c6d1bb5` | Spot dieline plate RGB swatch |
| `overprint_dieline_proof` | `a151360abd6ca2d5` | `99ee1d3f8c6d1bb5` | Spot dieline plate RGB swatch |
| `spot_mirror_edges_simple` | `0b7124fbdf11c558` | `da011afa44460e39` | Spot plate RGB swatches |
| `before_after_before_icc` | `a5c57074674477ed` | `f6998c85e10cdeb3` | Same as `icc_proof_all` |

**Status**: **Pending project-owner approval**. `testdata/golden/render_hashes.txt` and `kHashFileSha256` (`D4EEAB9F...`) remain unchanged until authorized.
