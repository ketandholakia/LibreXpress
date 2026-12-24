# Phase 8.2 composite TIFF implementation and acceptance notes

Status: **Phase 8.2A fidelity, resource estimation, unsafe-publication, and fresh-checkout verification complete (2026-12-11); ready for owner review.** See `PHASE8_2A_RENDERING_FIDELITY_REPORT.md` for full Phase 8.2A measurements. Phase 8.3 remains unauthorized until owner sign-off. Worktree `D:\ketan\github\pdffix_export`, branch `phase8-print-export`, starting commit `1790d2b`; Phase 8.2 commits `f30a919`, `f2a4fb2`, `cd6bcb5`, `2a64657`; Phase 8.2A commits `e28d11e`, `b8f0c88`, `8b6e29e`, `c0f6668` (plus fresh-checkout closure).

## 1. Phase 8.1 closure and dependency

The independent `fresh81` clone at `1790d2b` built in Release and passed 28/28 CTest targets and 23/23 golden rendering cases. Its golden hash was `8fb4953f837a141b173645c30b33c2f2345e8f1f9ca63cf331c0be28a5f15d9c`. See `spikes/evidence/phase8_2/fresh81_result_summary.txt`.

libtiff 4.7.2 is built statically with `/MD`, LZW, PackBits and zlib enabled, and all other optional codecs disabled. Its pinned archive SHA-256 and detached signature were checked; signer fingerprint `B1FA7D81EEB8E66399178B9733EBBFC47B3DD87D`. The signer attribution has independent public corroboration, but no web-of-trust or out-of-band project confirmation. The library defines no zlib symbols and uses MuPDF's existing zlib. `scripts/provision_libtiff.bat` is opt-in; CMake never downloads it. The reproducible procedure and licence evidence are in `PHASE8_2_DEPENDENCIES.md` and `THIRD_PARTY_NOTICES.md`.

## 2. Changed architecture and pixel formats

The Qt-free core adds `IccProfile`, `MupdfRasterizer`, `TiffWriter` and `TiffExportBackend` under `core/export/`. `ExportJob` still owns the source snapshot and output transaction; the backend owns a separate MuPDF context created by `newMupdfContext`. It does not borrow the viewer context, zoom, cache or proof settings. Composite CMYK is four 8-bit C/M/Y/K samples, `PHOTOMETRIC_SEPARATED`, `InkSet=1`, zero = no ink, no alpha. Direct RGB is three 8-bit samples with white paper; gray is one 8-bit sample with an explicit photometric tag. None, LZW, Deflate, PackBits and predictor variants are written in strips. Classic and BigTIFF, one file per page and multi-page files are implemented. Orientation is 1; horizontal and vertical mirror transforms are baked into the final pixel coordinates.

The writer emits dimensions, sample depth/count, photometric, compression, planar, orientation, X/Y resolution in inches, RowsPerStrip, Software, PageName, multi-page PageNumber and InkSet (CMYK only). It emits an ICC tag only for a validated output profile actually used to produce the pixels. `readTiffBack` decodes every strip and checks tags and sample SHA-256 before publication. The CTest also has its own IFD and strip decoder; the separate Python decoder in `spikes/phase8/tiff_check.py` provides another implementation, with shared TIFF specification assumptions as its independence limit.

## 3. Colour policy and current limits

DeviceCMYK patch values are checked analytically and remain unchanged. A valid document CMYK OutputIntent can control conversion of other sources; device CMYK numbers stay unchanged. Direct RGB and gray are separate from RGB proof. A user-supplied RGB or gray output profile is validated before conversion and may be embedded when it describes the written pixels. Missing, malformed or incompatible OutputIntents are warned about; unsupported destination-CMYK conversion, RGB proof, intent override and negative composite options are refused rather than silently substituted. Built-in Artifex profiles are neither bundled nor embedded. Untagged output is explicit when embedding cannot be justified.

Spot inks use MuPDF separation behaviour to fold into CMYK or omit, with a separate technical-ink policy; RGB display swatches are never used to reconstruct process values. Tests cover ordinary and technical spots, CMYK overprint and knockout, transparency, gradients and patterns. ICCBased CMYK, Lab, DefaultCMYK and ICC-tagged RGB images have smoke/plausibility checks rather than independent reference-value proofs. A one-color DeviceN fixture checks its analytic CMYK alternate; broader DeviceN conversion accuracy remains to be established.

## 4. Geometry, limits and file safety

The selected Media/Crop/Trim/Bleed/Art box determines the raster extent. When the chosen box extends beyond the original CropBox, the backend writes an owned temporary PDF with an adjusted CropBox, reopens it, checks the size, and leaves the source PDF untouched. Tests cover non-zero origin, rotation, UserUnit, asymmetric boxes, missing-box warnings and mixed page dimensions. The planner checks dimensions, byte arithmetic, band memory, strip tables and cumulative temporary storage; 4800 and 9600 dpi A4 planning selects BigTIFF without allocating those pages.

Snapshots keep the source stable. Output is staged in an owned directory, fully verified and published with new-file-only renames; existing destinations are not overwritten. Multi-file publication is not atomic, and the last successful rename is the commit point. Failure injection covers write/finalize/verify errors, collision, rollback and simulated disk full. Genuine full-volume testing was not performed. Cancellation is polled at band and write checkpoints; no other thread writes `fz_cookie`. In the recorded hook tests cancellation returned in 3.7–4.9 ms after the chosen band, with cleanup; that is not a worst-case latency bound for a long active render or compression operation.

MuPDF's own recoverable warnings and errors are counted on the export context and reported as `render.source_diagnostics`. A damaged image stream that MuPDF pads can therefore complete with a warning rather than being silently accepted. This does not prove that every recoverable PDF defect is detectable or that the padded pixels are faithful; such jobs require source/output review.

## 5. Adaptive rasterization and strict band fidelity (Phase 8.2A)

Phase 8.2A replaces unrestricted production banding with three `RenderStrategy` modes:
- `Automatic` (default): selects `FullPage` when `fullPageMemory.totalWorkingSetBytes <= maxMemoryBytes`, otherwise `VerifiedBanded` when `bandedMemory <= maxMemoryBytes`.
- `FullPage`: renders once and encodes through 256 KiB TIFF strips (`0/255` banding difference across all content).
- `VerifiedBanded`: bounded-memory banding (`overlapRows >= 16`) restricted to the demonstrated safe operating envelope (flat process, solid/tinted spots, flat overprint, filled text, transparency, tiling patterns without strokes/images, gradients, and softmask groups). Pages with `stroke_path`, `clip_stroke_path`, `stroke_text`, `clip_stroke_text`, or any raster image (`fill_image`, `fill_image_mask`, `clip_image_mask` — including axis-aligned interpolated images, which reached `4/255` at 600 dpi) are refused pre-publication with `render.banding_unsupported_content` when `FullPage` cannot fit.

Unrestricted diagnostic banding (`TiffExportBackend::Options::allowDiagnosticBanding`) is development/test-only. All relaxed CTest bounds (`17/255` hairlines, `< 10%` image pixels) were removed. Under production `Automatic`, `tiff_composite_export_test` enforces `0/255` for `FullPage`, `0/255` for exact `VerifiedBanded` classes, `<= 2/255` for safe complex `VerifiedBanded` classes, and pre-publication refusal for unsafe content or damaged PDF streams (`render.content_errors`).

## 6. Performance and container evidence

The development-only `phase8_export_probe` measured a simple A4 CMYK/LZW fixture. These figures include rendering, encoding, verification and the snapshot/job overhead in the wall time; they are not representative of complex artwork.

| DPI | Pixels | Bands | Peak working set | TIFF bytes | Wall time |
|---:|---:|---:|---:|---:|---:|
| 300 | 2481 x 3508 | 1 | 89.8 MiB | 3,908,446 | 0.66 s |
| 600 | 4961 x 7016 | 3 | 176.4 MiB | 13,013,726 | 2.35 s |
| 1200 | 9922 x 14032 | 9 | 221.7 MiB | 42,463,166 | 7.93 s |
| 2400 | 19843 x 28064 | 34 | 225.7 MiB | 135,156,246 | 31.83 s |
| 2540 | 21001 x 29701 | 38 | 226.1 MiB | 147,196,870 | 35.49 s |

At 600 dpi the RGB and gray runs peaked at 267.3 and 342.2 MiB respectively, despite smaller pixel bands: MuPDF caches and intermediate allocations matter. Mixed-size, three-page output was measured at 300 and 600 dpi in both multi-page and separate-file layouts. The 600 dpi multi-page run wrote 153,899,410 bytes in 37.7 s with 229.3 MiB peak working set. Raw measurements are in `spikes/evidence/phase8_2/performance_a4.log` and `performance_modes_and_mixed.log`.

`adjustedPdfBytes` is now populated from the actual temporary box-adjusted PDF size before cleanup (`TiffExportBackend.cpp`), and `ExportPlanner` uses a decomposed `MemoryEstimate` with MuPDF's store bounded to `limits.mupdfStoreBytes` (64 MiB default). See `PHASE8_2A_RENDERING_FIDELITY_REPORT.md` for the resolved grayscale 342.2 MiB investigation and updated probe measurements.

A real BigTIFF file was written and read through libtiff and the independent test parser; it was small by design. Automatic BigTIFF selection for multi-gigabyte output is tested by arithmetic only, not by a >4 GiB completed output. A full 4800/9600 dpi export was not run.

The separate pure-Python TIFF decoder also fully decoded a 600 dpi LZW BigTIFF, a Deflate+predictor BigTIFF and a three-page classic TIFF with mixed dimensions. Both BigTIFF compressors produced the same decoded 139,225,504-byte pixel SHA-256. Sampled cyan, magenta and paper pixels matched their known CMYK values (`spikes/evidence/phase8_2/python_crosscheck.log`).

## 7. Verification status and recommendation

In Phase 8.2A, the full Release CTest suite passed **29/29 targets** (`spikes/evidence/phase8_2a/ctest_release.log`, 147.46 s), including `tiff_composite_export_test` (**6,539 checks, 0 failed**), `render_golden_test` (23/23 cases; `render_hashes.txt` SHA-256 `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` unchanged), `validate_tiff_suite.py` (**21/21 checks passed**), and fresh-checkout verification of `c0f6668` (**29/29 CTest**, **23/23 goldens**, **21/21 TIFF validation**).

Real RIP, CorelDRAW and other prepress interoperability testing, genuine disk-full testing, ICC redistribution, and libtiff signer-key out-of-band confirmation remain pending. Vector EPS/PS remains on hold due the Phase 8.0 colour-loss findings; raster EPS/PS has its own future feasibility gate.

**Recommendation for Phase 8.3: GO (conditional on owner review).**

Suggested updates for the protected `pdffix_desktop` worktree (not applied): set the checklist's Phase 8 roadmap line to "Composite TIFF implementation under fidelity verification; Phase 8.3 not started" and leave all production-export feature checkboxes unticked until the band gate is met. Add the same status and the image-band mismatch to `DEVELOPMENT_PLAN.md`; keep `README.md` aligned. No checklist items were changed in that worktree during this stage.
