# Windows x64 portability assessment (Phase 8.2)

The composite TIFF backend is part of the Qt-free `pdffix_core` library. libtiff 4.7.2 is linked statically with the same `/MD` MSVC runtime as LibreXpress. Its Deflate calls use the zlib already linked through MuPDF's `libthirdparty.lib`; no `tiff.dll` or second `zlib.dll` is required. The static-symbol audit is in `libtiff_symbol_audit.txt`; the final link warning check is recorded separately.

`build.bat` uses a locally provisioned, provenance-stamped `PDFFIX_LIBTIFF_ROOT`. CMake does not fetch dependencies. Without the stamp it builds the Qt-free core with a backend that explicitly reports `unsupported.no_libtiff`, and does not register `tiff_composite_export_test`; this is a disabled feature, not a passing TIFF test.

No Ghostscript executable, ICC profile or font is added by this stage. The development-only `phase8_2_export_probe.exe` is excluded by the Windows packaging scripts: `package_windows.bat` copies `LibreXpress.exe` and its Qt runtime, and `package_zip.ps1` rejects `*probe*.exe`. No release package was made during this work. A fresh checkout build and an actual clean portable-launch test must be recorded separately; neither is implied by a successful in-tree build.
