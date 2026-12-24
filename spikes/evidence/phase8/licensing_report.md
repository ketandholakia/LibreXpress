# Phase 8.0 licensing and packaging findings (engineering findings, not legal advice)

## libtiff 4.7.2
Permissive "libtiff licence" (Sam Leffler / SGI): redistribution allowed with the copyright + permission notice retained in
documentation/all copies; names may not be used in advertising. `tif_lzw.c` carries a Berkeley-style notice that must also be kept.
=> Static linking into a closed or open product is fine; ship `LICENSE.md` text in the third-party notices. LZW patents are expired.

## MuPDF 1.28.7 (already in the product)
AGPL-3.0-or-later (project is already built on that basis). Built-in `resources/icc/cmyk.icc` etc. are "Artifex CMYK SWOP Profile";
identical bytes to Ghostscript `default_cmyk.icc` (187,484 bytes). Redistribution terms for these profiles are inherited from the Artifex
distribution (shipped inside MuPDF/Ghostscript, so redistributable together with them), but a standalone licence statement for the profile
files was not found in either tree => D10 stands: do NOT embed these profiles into customer TIFF/PS output until the owner confirms terms.
Embedding the document's OWN OutputIntent profile is a different question (user content) and needs only the validation in plan amendment A8.

## Ghostscript 10.08.1
- Licence: AGPL-3.0 (`doc/COPYING` in the install tree). Commercial licence from Artifex is the alternative.
- Used ONLY as a separate `gswin64c.exe` process, never linked. Combining via command line is "mere aggregation" in common reading,
  but the AGPL obligations for the Ghostscript files themselves still apply when we redistribute them: ship licence text, ship or offer
  the exact corresponding source (version-pinned source tarball URL + our own offer text), and do not remove notices.
  The project is already AGPL via MuPDF, so the obligation set is consistent; if the product is ever relicensed commercially, Ghostscript
  (and MuPDF) would need Artifex commercial licences. Owner/legal to confirm; flagged as risk R-LIC-1.
- Fonts: `Resource/Font` = 35 URW++ Type 1 fonts (NimbusSans, NimbusRoman, C059, P052, ...), distributed under GPLv2 *with an exemption allowing
  embedding in PDF and PostScript output* (Ghostscript `doc/src/Readme.rst`, "URW++ Font Information"). So embedding them into generated PS is permitted.
  Separate PCL5 TrueType fonts are AFPL non-commercial and are NOT in this install (GhostPCL only) => must never be added to a package.
- ICC: `iccprofiles/` (default_cmyk/rgb/gray, ps_*, srgb, a98, lab, ...). Same caveat as above for redistribution inside customer files.
- Package size (extracted, unpacked from official installer; installer itself 65 MB): total ~66 MB: bin 25 MB (gsdll64.dll + 3 exes), Resource 16 MB, lib 1.4 MB,
  iccprofiles 0.24 MB; `doc` (23 MB) and `examples` are NOT required. A minimal portable subset = `gswin64c.exe`, `gsdll64.dll`, `lib/`, `Resource/`, `iccprofiles/`, COPYING.
  Needs MSVC runtime already present on target (the product's own runtime dependency); no registry or system install is required for `gswin64c.exe`
  when run with its sibling directories (verified: ran from an extracted folder from a foreign cwd).
- Windows only so far; `gswin64c.exe` (console build, no GUI window) must be used, never `gswin64.exe`.

## Distribution decision matrix (for owner review; no packaging was created)
| option | effect |
|---|---|
| Bundle Ghostscript subprocess (portable subset) | works offline; adds ~40 MB after dropping docs; AGPL notices + source offer needed |
| Detect user-installed Ghostscript | zero redistribution; weaker reproducibility; version matrix to support |
| Both (bundled default, user override) | recommended: bundled pinned version for deterministic output, advanced override path |
