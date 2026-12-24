# Phase 8.0 known limitations and failure cases (evidence-backed)

1. **Band tiling is not byte-identical to a full-page render** for transparency (+-1), shading (+-2), interpolated images (+-2) and text at band seams
   (+-5 at AA 8, edge flips at AA 0). A 16 px overlap margin makes text identical; others stay within 2/255. Single-band renders are exact.
   Production acceptance must be tolerance-based (<=2/255, text exact with margin). See `band_equivalence*.txt`.
2. **MuPDF cannot render artwork outside the CropBox** even with a larger box requested; solution validated: temporary adjusted PDF with CropBox := selected box
   (`adjust` subcommand, source SHA verified unchanged). Boxes outside MediaBox remain a documented limit.
3. **No genuine 16-bit output**: MuPDF pixmaps are 8-bit per component. 16-bit TIFF would only be up-converted 8 bit (must not be offered).
4. **cookie.abort is a plain int** (formal data race when written cross-thread); cancellation is band-boundary cooperative (280-390 ms latency at 64 MiB bands).
5. **Peak memory ~3.2x the band size** in the spike (copies); production design must stream plane-by-plane.
6. **Ghostscript PS/EPS output is not byte-stable**: `%%CreationDate` is real time and `%%Invocation` embeds the command line => golden comparisons must normalise or exclude them.
7. **`-dLanguageLevel=2` and `=3` produce byte-identical ps2write output (apart from Invocation)**; ps2write always emits `%%LanguageLevel: 2`. LL3 cannot be requested for features;
   anything that needs LL3 (e.g. DeviceN) is not produced - see ghostscript_matrix.md.
8. **Transparency is flattened by ps2write/eps2write** (PostScript has no transparency): `p8_transparency` read-back differs up to 11/255 mean (6-14 % pixels >16) and the file is 3.2 MB vs ~0.17 MB for simple fixtures (mix of vector paths and flattened/large resources; exact split not analysed);
   gradient and overprint fixtures also drift (up to 4/255 mean). Must be disclosed to the user; never presented as a lossless vector conversion.
9. **eps2write crops the BoundingBox to the artwork** (not the page/box): fixtures that do not fill the page get a smaller bbox (e.g. 639x667 vs 826x1169 px). A page-box-exact EPS needs a post-process or a frame object; for exact box geometry use PS or the raster fallback.
10. **ps2write ignores per-page selection of different boxes per page with `%%BoundingBox`**: document BoundingBox is 612x792 default while `%%PageBoundingBox` per page is correct; consumers that read only the document box see the wrong size.
11. **Ghostscript failure reporting**: truncated PDF returns exit code 0 and leaves an output file; a failed run leaves partial output => success must be judged by exit code AND output validation (DSC trailer `%%EOF`, expected page count), and partial outputs deleted by the caller.
12. **Kill latency** of the subprocess is ~300 ms; it leaves partial files that the caller must delete.
13. Libtiff: a 60000x80000 BigTIFF (4.8 GB raw) writes fine; classic TIFF has a 4 GiB offset ceiling => BigTIFF automatically when estimated size could exceed ~3.5 GiB.
14. Read-back used the SAME interpreter (Ghostscript tiffsep); it proves self-consistency, not acceptance by the owner's RIP, CorelDRAW, Acrobat Distiller or other consumers => **pending** (cannot be tested here).
15. **Ink-plate fidelity (Ghostscript PS/EPS read-back, ink totals, see `ghostscript_matrix.md` and `eps_readback_ink_totals.txt`)**:
    - exact (mean |d| 0.00/255): CMYK steps, spot (all 9 inks incl. White/Varnish/DieCut, names preserved), image, text (<=0.02).
    - **overprint**: spot plate exact but K/Y/M/C plates lose 8-37 % ink (K 0.69, Y 0.63 of source) => overprint/knockout behaviour is NOT faithfully preserved by ps2write/eps2write+tiffsep read-back; must be reported as a limitation.
    - **gradient/pattern**: black plate collapses (0.04 of source) with CMY slightly gained => colour is being converted (K reproduced via CMY) for shading/pattern content.
    - **transparency**: CMY +50-80 %, K -25 % (flattening in a different blend space).
    - Therefore Ghostscript vector PS/EPS is acceptable for simple/opaque CMYK+spot artwork, but not for overprint-, gradient- or transparency-critical jobs without warning; raster fallback is the safe route for those.
16. EPS read-back pixel comparison is by ink totals only (EPS BoundingBox crops to artwork so plate sizes differ by design); PS read-back is full-plane pixel comparison.
