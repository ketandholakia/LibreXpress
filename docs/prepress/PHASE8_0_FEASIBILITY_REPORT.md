# Phase 8.0 Feasibility Report: Professional Print Export

Date: 2026-12-10. Scope: feasibility spikes only. **No production export code was written; Phase 8.1 has NOT been started and needs owner approval.**
Authoritative detail: `docs/prepress/PHASE8_PRINT_EXPORT_PLAN.md` (Revision 2 and 3) and `spikes/evidence/phase8/`.

## 1. Branch, worktree and commits
Branch `phase8-print-export`, worktree `D:\ketan\github\pdffix_export`, cut from main `60862ce`. Commits (oldest first):
`46b40e8` plan + roadmap, `2acafbe` fixtures + generator, `50d09ae` isolated spikes + optional CMake target, `5cdab48` evidence, plus the commit that adds this report (branch tip).
Not pushed, merged, rebased or tagged. Main and the `pdffix_desktop` worktree (HEAD `c6b3765`, uncommitted barcode work) were not touched by code changes; only that worktree's untracked checklist and DEVELOPMENT_PLAN status lines were edited (see section 16).

## 2. Baseline verification
Fresh build on the branch: 25/25 CTest, `render_golden_test` 23/23 cases, golden file `testdata/golden/render_hashes.txt` SHA-256 `8fb4953f...` unchanged (git clean). Evidence: `baseline_ctest.txt`.

## 3. Owner decisions and amended requirements
D1-D12 answered and recorded in plan Revision 2 with amendments A1-A20; spike results fed back as Revision 3 (F1-F8). Highlights: Print Export is Phase 8, barcodes Phase 9; new files only (never overwrite); ink-is-dark default plates; AA on for composite; ICC embedding only when validated and redistributable; Ghostscript only as an isolated subprocess.

## 4. Tested dependency versions
libtiff 4.7.2 (static, /MD, MSVC 14.44, MuPDF zlib 1.3.2), Ghostscript 10.08.1 (`gswin64c.exe`, extracted not installed), MuPDF 1.28.7 (unchanged), Qt 6.8.3, 7-Zip 23.01 (tool only). Checksums: `dependency_provenance.md`. The libtiff PGP signature was downloaded but not verified (pending for 8.1).

## 5. TIFF feasibility: GO
48/48 matrix cases decode correctly in an independent Python decoder (gray/RGB/CMYK; None, LZW, LZW+predictor, Deflate, PackBits; classic and BigTIFF; 1-bit G4/LZW/PackBits/None in both photometrics; multipage with ICC and InkSet; Unicode and 426-char paths; resolution tags). A 60000x80000 BigTIFF (4.8 GB raw) wrote 4.7 MB. Banded MuPDF->TIFF export verified against a full-page reference: 17/19 exact; the 2 differences (text, interpolated image) are the banding effect in section 7. No genuine 16-bit (MuPDF is 8-bit). Evidence: `libtiff_matrix.txt`, `tiffout_*`.

## 6. Separation and colour accuracy
Export plates equal `PdfSeparationEngine` plates byte-for-byte for spot (9 planes) and overprint fixtures at equal scale; transparency differs by +-1 (banding). Spot folding/omission by per-separation behaviour works (fold 4 comps, all spots 9, disabled omits ink, mixed 5; names preserved). DeviceCMYK values are unaffected by an OutputIntent; RGB/gray to CMYK conversion does depend on it (e.g. (216,153,45,6) vs (227,220,174,0)); CMYK->RGB direct rendering also depends on it and approximates the LUT proof; DeviceGray maps to K only. Direct RGB has no overprint simulation (not separately tested). Evidence: `engine_vs_export_planes.txt`, `spot_folding.txt`, `colour_outputintent.txt`.

## 7. High-resolution and banded rendering
Single-band renders at 2400/4800/9600 dpi work (A4 at 9600 dpi = 79370x112252 px, 35.6 GB raw CMYK; 211 rows per 64 MiB band). Banded vs full-page: identical for flat CMYK/spot/overprint in all modes; NOT identical for transparency (+-1), shadings (+-2), interpolated images (+-2) and text at seams (+-5 at AA 8; edge flips at AA 0). A 16 px overlap margin fixes text only. **Byte-exact band==full cannot be guaranteed**: production must accept <=2/255 for shading/image/transparency and use margins for text. Evidence: `band_equivalence*.txt`, `outside_cropbox_and_extreme_dpi.txt`, `limits_planning.txt`.

## 8. Geometry and page-box correctness
Rects relative to CropBox origin; non-zero origin, /Rotate 90 and UserUnit 2 are correct (UserUnit applied once). Artwork outside the CropBox is NOT rendered when a larger box is requested; fixed by a temporary PDF with CropBox := selected box (source SHA verified unchanged). Boxes beyond MediaBox remain unsupported. Evidence: `page_boxes_rotation.txt`.

## 9. EPS vector conversion feasibility (Ghostscript eps2write)
Valid single-page DSC EPS (`%!PS-Adobe-3.0 EPSF-3.0`, BoundingBox, HiRes box, `%%EOF`). Box options work per page (-dUseCrop/Trim/Bleed/ArtBox give 360x460/320x420/340x440/280x380). Caveats: BoundingBox is cropped to the artwork, `%%LanguageLevel: 2` always, flattened transparency, imperfect overprint/shading fidelity (section 11/12). Evidence: `ghostscript_matrix.md`, `eps_readback_ink_totals.txt`.

## 10. PostScript conversion feasibility (Ghostscript ps2write)
Valid multi-page PS, per-page `%%PageBoundingBox` correct for all box options and page ranges; the document-level `%%BoundingBox` stays 612x792. LanguageLevel 2 and 3 requests give identical output. Read-back (tiffsep) plate sets match the source for all fixtures; exact for CMYK, spot, image, text. Real fonts embedded (URW fonts allowed by exemption). Output is not byte-stable (creation date, invocation line).

## 11. Spot and overprint preservation
Spot inks (PANTONE, White, Varnish, DieCut) survive with names and plates exact (ink ratio 0.99-1.01). **Overprint is not preserved faithfully**: K/Y/M/C lose 8-37 % ink on the overprint fixture (spot exact). **Shadings/patterns**: black plate collapses to 0.04 of source (K via CMY). Therefore vector PS/EPS must warn on overprint and shading content.

## 12. Transparency flattening limitations
Transparency is flattened (PostScript has none): CMY +50-80 %, K -25 %, mean plate difference up to 11/255, file 3.2 MB. Never presented as lossless. Raster fallback is the faithful route.

## 13. Cancellation and subprocess safety
MuPDF export cancels at band boundaries in ~0.28-0.39 s at 64 MiB bands (smaller bands lower it); `cookie.abort` cross-thread write is a formal data race and gave no benefit. Ghostscript: TerminateProcess ends in ~300 ms, leaving a partial file that the caller deletes; timeout works; truncated PDF returns exit 0 with output present (validate output); missing input/unwritable dir/invalid device return rc 1; Unicode paths work in all 3 combinations; `-dSAFER` blocks file access. Concurrent export on a separate context ran beside the viewer engine (671 viewer extractions, unchanged results). Publishing: new-file-only reservation, no-replace move, 3-file rollback, cancel mid-publish rollback, 8-process races (5 trials, exactly one winner), stale temp dir detection after kill, ENOSPC injection detected, long Unicode paths. Evidence: `cancellation_and_concurrency.txt`, `file_safety_*.txt`, matrix section 5.

## 14. Performance and memory (A4 simple fixture; real artwork slower)
CMYK LZW: 300 dpi 0.3 s, 600 dpi 1.2 s, 1200 dpi 4.2 s, 2400 dpi 15 s, 2540 dpi 17 s (render ~1/6 of time at 2400; compress+IO dominates). Peak working set ~213 MB with a 64 MiB band (~3.2x; design must avoid copies). Sizes at 600 dpi: none 139 MB, PackBits 56 MB, LZW 1.6 MB, Deflate 0.9 MB. Ghostscript conversions of the fixtures take 0.3 s (3 s for transparency). Evidence: `performance.txt`.

## 15. Licensing and packaging findings
libtiff: permissive, keep notices. Ghostscript: AGPL-3.0 as a separate process; ship licence, source offer; URW fonts GPLv2 + embedding exemption; PCL fonts (AFPL, non-commercial) are not in the install and must never be added. Bundled subset ~40 MB (bin, lib, Resource, iccprofiles, COPYING; drop doc/examples). MuPDF/Ghostscript Artifex ICC redistribution terms unverified -> do not embed (D10). Engineering findings, not legal advice. Evidence: `licensing_report.md`.

## 16. Test and golden rendering results
Final gate on the branch tip with the spike target disabled: build ok, **25/25 CTest, 23/23 golden cases, golden hash file unchanged**, no changes under `core/` or `app/` versus main, JPX concurrency protection untouched (no source changes). ICC, image inventory/preflight, hover, selection, fix-ups, Before/After and workspace tests are part of the 25 and pass. `pdffix_desktop` unchanged apart from untracked status/roadmap lines in `prepress-feature-checklist.md` and `DEVELOPMENT_PLAN.md` (no checklist item ticks: nothing implemented). No production dependency added (CMake spike target requires an explicit cache path). Evidence: `final_build_and_ctest.txt`.

## 17. Remaining risks
- R1 No tolerance-based band acceptance exists yet (must be defined and tested in 8.1).
- R2 RIP/CorelDRAW/Distiller acceptance of Ghostscript PS/EPS unverified (PENDING, owner RIP and CorelDRAW not available here). Same-interpreter read-back is not RIP proof.
- R3 Ghostscript AGPL/bundling and ICC redistribution need owner/legal sign-off.
- R4 Vector PS/EPS fidelity limits (overprint, shading K, transparency) require user-visible warnings.
- R5 Raster EPS/PS writer was not spiked (design only; MuPDF output-ps is process-only and date-fixed, so we write our own).
- R6 Memory copies (3.2x band) and CPU time at >=2400 dpi on real artwork unmeasured.
- R7 Disk-full was injected at the libtiff layer, not on a real full volume.
- R8 libtiff signature unverified; Windows-only; stale-temp sweeper needs process start time (PID reuse).
- R9 Direct-RGB overprint simulation not tested; PDF/X and ICC output-profile embedding unvalidated.

## 18. GO / NO-GO
| deliverable | decision | condition |
|---|---|---|
| Composite TIFF | **GO** | tolerance-based band acceptance; BigTIFF auto |
| Separation TIFF | **GO** | same; ink inventory, polarity D5, 1-bit G4 |
| Vector EPS | **CONDITIONAL GO** | Ghostscript only, labelled "limited"; pre-flight warnings for overprint/shading/transparency; BoundingBox note; RIP acceptance pending |
| Vector PS | **CONDITIONAL GO** | same; multi-page OK; document BoundingBox caveat |
| Raster fallback (EPS/PS) | **GO (design)** | own writer, explicit label, built on the verified raster path; writer not yet prototyped |

## 19. Revised roadmap (proposal; nothing started)
- 8.1 Core export model + band renderer + publishing layer (new-file-only, temp dir, rollback), tolerance tests.
- 8.2 Composite TIFF (libtiff adoption approved first; BigTIFF, resolution, compression presets).
- 8.3 Separation TIFF (ink inventory, spot policy, 1-bit, mirror/negative).
- 8.4 Qt dialog + preflight warnings + progress/cancel.
- 8.5 Raster EPS/PS fallback writer.
- 8.6 Ghostscript subprocess backend (detect/bundle decision, hardening, validation of output) for vector PS/EPS.
- 8.7 Interop testing: CorelDRAW, owner's RIP, Distiller; ICC embedding decision.
- 8.8 Packaging, licences/source offer, final regression and release readiness.
Each step requires owner approval before starting.
