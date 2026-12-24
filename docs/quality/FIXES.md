# LibreXpress: fixes for the six review items

Repository editorial correction: item 3 is **H5** in authoritative `review.md`,
not H2. This remains the supplied uncompiled proposal summary, not a record
of implemented fixes. Original supplied file remains unchanged on Desktop
and in commit `955a1ca`; see `PROPOSED_PATCH_AUDIT.md` before any adoption.

Apply from the project root with `git apply librexpress-review-fixes.patch`, or copy the files in `changed-files/` over yours. Line endings (CRLF) are kept. Nothing here has been compiled or run: MuPDF 1.28.7 and Qt 6 weren't available, so please build and run your tests first.

1. **Blend-mode crash (C1):** `core/PageGeometry.cpp`. `nonNormalBlend` no longer recurses; it checks a `/BM` name or the names in a flat array, so a self-referencing array can't overflow the stack.
2. **Black-text overprint sets OPM 1 (H1):** `core/Fixups.cpp`, `core/Preflight.cpp`. The fix-up's ExtGState now sets `/OPM 1` with `/OP` and `/op`. The restore states also restore OPM, and OPM is tracked through `gs`. Preflight and the fix-up preview count black text as fine only when overprint is on and OPM is 1 (ISO 32000-1 8.6.7).
3. **Text to outlines can't overwrite the source (H5):** `core/TextOutline.cpp`, `app/MainWindow.cpp`. Output goes through `OutputTransaction`: written to a temp folder next to the destination, verified there, then published with a no-replace move. It refuses any path that already exists or resolves to the source (case, UNC, 8.3, hard link). The save dialog no longer offers to overwrite.
4. **Print intent (H6):** new `core/PrintRun.h` (`runPageForPrint`), used in `PdfSeparationEngine.cpp` (plates, regions), `ObjectScanner.cpp`, `export/ExportRasterizer.cpp` (measure and TIFF), and `"Print"` in `ImageIdentityAdapter.cpp`'s hooked page run. Annotations without the Print flag are no longer drawn, and optional content uses its Print state. The viewer uses the same engine, so it now shows print output too.
5. **Crash on close (H8):** `app/MainWindow.cpp`. The destructor sets `docCancel_` and joins `docWatcher_` before members go away.
6. **Hover readout after an all-pages check (H9):** `core/PdfSeparationEngine.h/.cpp`, `core/Preflight.cpp`. `extractPage` takes `cacheForSampling` (default true). The all-pages check passes false, so it no longer replaces the raster that `sampleInk` reads.

Still open from the review: H3 (fix-up assumes default graphics state inside forms, so inherited overprint isn't seen). The existing test `core_test.cpp:1480-1495` (form fixture) should still pass; add a fixture with `/OP true /OPM 0` black text to cover fix 2.
