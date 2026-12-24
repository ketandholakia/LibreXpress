# Phase 8.0 dependency provenance (tested versions)

All downloads were placed OUTSIDE the repository in `D:\ketan\github\pdffix_export_deps\` (never installed system-wide;
`C:\src\mupdf` untouched). Nothing here is a production dependency yet; production adoption needs owner approval after this report.

| component | version | source | SHA | how used in 8.0 |
|---|---|---|---|---|
| libtiff | 4.7.2 | tiff-4.7.2.tar.gz (download.osgeo.org/libtiff; .sig also fetched) | SHA-256 `672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a` | built static, /MD, MSVC 14.44; only zlib/LZW/PackBits/CCITT enabled (JPEG, JBIG, LERC, LZMA, ZSTD, WebP, libdeflate off); zlib = MuPDF's bundled zlib 1.3.2 |
| Ghostscript | 10.08.1 | gs10081w64.exe + SHA512SUMS from the official release | SHA-512 `495f06bd98760fc35eb37fc9...` matches SHA512SUMS entry; SHA-256 of installer `e661bfbbbbbd3935a5b6f26dd5e5856e3b1434288178a1132be1cdd5fc28adb8` | NSIS installer unpacked (not run) with local 7-Zip; `gswin64c.exe` run as isolated subprocess |
| 7-Zip (tool only) | 23.01 | 7z2301-x64.msi, extracted with `msiexec /a` into a private dir | SHA-256 `0ba639b6dacdf573d847c911bd147c6384381a54dac082b1e8c77bc73d58958b` | unpack the Ghostscript installer; not shipped |
| MuPDF | 1.28.7 | existing `C:\src\mupdf` | n/a | unchanged; no TIFF writer, no vector PS/EPS writer |
| Qt | 6.8.3 | existing | n/a | unchanged |
| Python | 3.13.x (existing tool) | existing | n/a | independent TIFF decoder and test harness only (not shipped) |

Reproduction scripts: `spikes/phase8/build_libtiff.bat`, `build_tiff_spike.bat`, `build_raster_spike.bat`, `build_publish_spike.bat`.
Detached PGP signature for libtiff was downloaded but NOT verified (no key import performed); SHA-256 is recorded instead. Pending item for 8.1: verify the signature before adoption.
