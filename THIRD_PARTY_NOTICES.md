# Third-party notices

LibreXpress is licensed under the GNU AGPL v3 or later (see `LICENSE` and `NOTICE`). This file lists
what it builds on and what each license asks of you if you redistribute a build. It is a practical
summary, not legal advice; check the license texts shipped with each component. Copies of those texts
are in `licenses/`, which the packaging scripts include in every build. Released Windows builds use
Qt 6.8.3; its source is at https://download.qt.io/archive/qt/6.8/6.8.3/single/.

## MuPDF (Artifex Software, Inc.) - AGPL-3.0-or-later

- Used for PDF parsing, rendering, separations, barcodes and the content filters. Not included in
  this repository: you build against your own MuPDF checkout (`PDFFIX_MUPDF_ROOT`).
- License: GNU AGPL v3 or later, or a commercial license from Artifex.
- Consequence: any LibreXpress binary you give to someone else, or let people use over a network,
  must come with the complete corresponding source under the AGPL (this repository satisfies that
  if the version you ship matches it). Using it only inside your own company, without giving
  copies to others, does not trigger distribution. If you want to ship LibreXpress without
  publishing its source, you need a commercial license from Artifex.
- Source and license text: https://mupdf.com and the `COPYING` file in the MuPDF source tree.

## Components bundled inside MuPDF

MuPDF's own build includes these libraries (see `thirdparty/` in the MuPDF tree for their license
texts). They are linked into the program through the MuPDF static libraries listed in
`build.bat`, so their notices belong with any binary you distribute:

| Component | License (check the file in the MuPDF tree) |
|---|---|
| zxing-cpp (barcode decode and encode) | Apache-2.0 |
| zint (barcode encoder backend) | BSD-style; originally GPL, relicensed (see its `LICENSE`) |
| HarfBuzz | MIT |
| FreeType | FreeType License or GPLv2 (MuPDF uses the FreeType License) |
| Little CMS (lcms2mt) | MIT |
| Tesseract | Apache-2.0 |
| Leptonica | BSD-style (see its own license in its source) |
| OpenJPEG, JBIG2Dec, libjpeg, zlib, Brotli, Gumbo, cmark-gfm, extract, MuJS | their own permissive licenses |

## Qt 6 (The Qt Company) - LGPL-3.0

- Used for the user interface: Qt Widgets, Concurrent and PrintSupport, plus the Core, Gui, Network
  and Svg libraries that `windeployqt` copies next to the program.
- Used under the GNU LGPL v3. LGPLv3 combined with an AGPLv3 program is allowed.
- If you distribute a build, you must:
  - link Qt dynamically (this project's CMake does) so users can replace the Qt DLLs with their own
    build of the same Qt version;
  - include the LGPLv3 and GPLv3 license texts and a notice that the program uses Qt;
  - provide the Qt source for the version you ship, or a written offer or link to it
    (https://download.qt.io), and say which Qt version you used.
- Do not use Qt modules that are available only under the GPL or a commercial license unless you
  have checked that they fit.

## Lucide Icons - ISC (portions from Feather under MIT)

- Used for embedded toolbar and menu SVG icons (`app/resources/icons/lucide/`, pinned to upstream
  tag `0.469.0`, commit `ea0ac2f92b073b82ef851e11d6d179a9a419e640`).
- License: ISC License (portions Copyright (c) Cole Bemis 2013–2022 as part of Feather under MIT;
  all other Copyright (c) Lucide Contributors 2022). Compatible with AGPL-3.0-or-later.
- Full license text: `app/resources/icons/lucide/LICENSE` and https://lucide.dev/license.

## Windows runtime files copied by windeployqt

`windeployqt` can also copy `vc_redist.x64.exe`, `opengl32sw.dll`, `d3dcompiler_47.dll`,
`dxcompiler.dll` and `dxil.dll`. These carry their own redistribution terms (Microsoft and Mesa
licenses); leave them out of what you publish, or read their terms first.

## Color profiles

The application ships no ICC profile. One test fixture, `testdata/image_icc.pdf`, embeds the sRGB
profile `sRGB Color Space Profile.icm` copied from a Windows installation by
`testdata/generate_phase1_followup.py`; that profile is the widely redistributed sRGB profile
(originally from HP and Microsoft) and carries its own permissive copyright notice inside the file.
If you want to avoid shipping it, regenerate that fixture with a profile you can redistribute.
If you add an output ICC profile later (for example FOGRA39), check that its license allows
redistribution before putting it in the repository or an installer. Pantone color names that
appear in test files are names only; no Pantone library data is included.

## libtiff 4.7.2 (static) - libtiff licence

Used by the composite TIFF exporter. Linked statically with the MSVC /MD runtime and MuPDF's bundled zlib. Source archive and signature provenance are recorded in docs/prepress/PHASE8_2_DEPENDENCIES.md. The following is the upstream LICENSE.md text, including its LZW notice.

# LibTIFF license

Copyright © 1988-1997 Sam Leffler\
Copyright © 1991-1997 Silicon Graphics, Inc.

Permission to use, copy, modify, distribute, and sell this software and
its documentation for any purpose is hereby granted without fee, provided
that (i) the above copyright notices and this permission notice appear in
all copies of the software and related documentation, and (ii) the names of
Sam Leffler and Silicon Graphics may not be used in any advertising or
publicity relating to the software without the specific, prior written
permission of Sam Leffler and Silicon Graphics.

THE SOFTWARE IS PROVIDED "AS-IS" AND WITHOUT WARRANTY OF ANY KIND,
EXPRESS, IMPLIED OR OTHERWISE, INCLUDING WITHOUT LIMITATION, ANY
WARRANTY OF MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.

IN NO EVENT SHALL SAM LEFFLER OR SILICON GRAPHICS BE LIABLE FOR
ANY SPECIAL, INCIDENTAL, INDIRECT OR CONSEQUENTIAL DAMAGES OF ANY KIND,
OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
WHETHER OR NOT ADVISED OF THE POSSIBILITY OF DAMAGE, AND ON ANY THEORY OF
LIABILITY, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE
OF THIS SOFTWARE.

# Lempel-Ziv & Welch Compression (tif_lzw.c) license
The code of tif_lzw.c is derived from the compress program whose code is
derived from software contributed to Berkeley by James A. Woods,
derived from original work by Spencer Thomas and Joseph Orost.

The original Berkeley copyright notice appears below in its entirety:

Copyright (c) 1985, 1986 The Regents of the University of California.
All rights reserved.

This code is derived from software contributed to Berkeley by
James A. Woods, derived from original work by Spencer Thomas
and Joseph Orost.

Redistribution and use in source and binary forms are permitted
provided that the above copyright notice and this paragraph are
duplicated in all such forms and that any documentation,
advertising materials, and other materials related to such
distribution and use acknowledge that the software was developed
by the University of California, Berkeley.  The name of the
University may not be used to endorse or promote products derived
from this software without specific prior written permission.
THIS SOFTWARE IS PROVIDED ``AS IS'' AND WITHOUT ANY EXPRESS OR
IMPLIED WARRANTIES, INCLUDING, WITHOUT LIMITATION, THE IMPLIED
WARRANTIES OF MERCHANTIBILITY AND FITNESS FOR A PARTICULAR PURPOSE.

## This repository's own files

Everything in this repository that is not listed above, including the test PDFs generated by the
scripts in `testdata/`, is part of LibreXpress and is covered by the AGPL-3.0-or-later license.
