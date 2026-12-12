# Phase 8.4B Stage A — path audit and isolated rebuild plan

Date: 2026-12-12
Starting source HEAD: `b47ba22f1657ffcf88ecf65e8f78d42595dd0c4d`
Quarantined ZIP: `dist/LibreXpress-0.1.0-win64-portable-tiff-qa.zip`

## Baseline artifact

The quarantined archive exists, is **66,179,392 bytes**, and has SHA-256
`2a7f209b03925478eb1c1ca6d892844092f617a0704e3969afe9606ce73b087f`. It will not be overwritten,
renamed as the new candidate, or distributed.

## Findings and origin

| Affected file / offset or content | Path category and origin | Runtime access? | Information exposure | Remediation / acceptance |
|---|---|---|---|---|
| `LibreXpress.exe`, byte offset `0xE46D40` in the prior staged image | `D:\ketan\github\pdffix_export_deps\libtiff_prod\src\tiff-4.7.2\libtiff\tif_dir.c`; the file name occurs adjacent to libtiff error/diagnostic strings in the statically linked library | No path-based file access was found; it is source-location diagnostic metadata, not a runtime dependency | Reveals developer workspace and dependency layout if that diagnostic is emitted | Rebuild only into a new isolated dependency prefix with MSVC source-path mapping; preserve old prefix |
| `LibreXpress.exe`, repeated strings beginning near `0x1109C20` | `C:\src\mupdf\...`; source-location strings from MuPDF / bundled third-party diagnostics in the prebuilt static libraries | No dependency lookup at that path; diagnostics/assertion locations only | Reveals source checkout location and project dependency structure | Controlled rebuild of the same pinned MuPDF source and Release libraries into a private output root with tested `/pathmap`; do not edit the shared checkout or its Release libraries |
| `LibreXpress.exe`, RSDS debug record near `0x11A6CC8` | `D:\ketan\github\pdffix_export\build\LibreXpress.pdb`; linker-recorded PDB path | Not an application data-file dependency; used by a debugger for symbol lookup | Reveals repository and build folder | Link with documented MSVC `/PDBALTPATH:%_PDB%`; keep local PDB output for development |
| Staged `README.md` | Developer setup steps include `C:\src\mupdf`, Qt and local build instructions | Not read by application | Exposes machine paths and is not appropriate end-user documentation | Exclude developer README from portable staging; package dedicated TIFF user guide |
| Runtime settings code (`QSettings`, `QStandardPaths`) | Uses per-user registry/app settings and standard Documents location; no source/build/SDK hardcoded runtime path was found in the reviewed export code | Yes, but via OS/user configuration rather than the flagged developer paths | No machine-specific source path is embedded by these lookups | Preserve the existing standard locations; regression-test presets and output folder |

The raw PE scan also found many MuPDF and Tesseract `__FILE__`/assertion source locations under
`C:\src\mupdf`. This is a collection of diagnostic strings, not evidence that the app opens source
files there. Runtime validation must test on a host where the source and SDK paths are unavailable.
No runtime DLL or Qt deployment metadata was observed to contain the specifically reported roots in
the first candidate scan; Stage C's audit scans every staged runtime binary and text file.

## Toolchain mechanism and verification

The installed compiler is MSVC 19.44.35230.0 / toolset 14.44.35207. Its own `cl /?` does not list
`/pathmap`; an initial probe without deterministic mode warned `D9007` and ignored that option.
The actual supported experimental combination was then exercised on a test translation unit:
`/experimental:deterministic /pathmap:<absolute-prefix>=/_/` changed `__FILE__` from an absolute
drive path to a stable mapped path. Do not use `/pathmap` without the required deterministic option.
The Microsoft linker documentation for `/PDBALTPATH` explicitly documents `%_PDB%` as a supported
basename substitution. The production executable will be checked for its RSDS path after linking.

## Controlled third-party rebuild requirement and impact (documented before rebuild)

The source-location strings reside in prebuilt static dependencies and cannot be removed from the
executable by changing LibreXpress CMake or by editing the final PE. A controlled rebuild is needed
to remap these compile-time diagnostic paths. To contain the impact:

- Keep `C:\src\mupdf` and the existing `libtiff_prod` install read-only.
- Rebuild the already-pinned MuPDF 1.28.7 source and its same ten static libraries into a new,
  uniquely named private output directory; reproduce the existing `/MD` compatibility setting for
  `libresources`. No source changes, version changes, dependency downloads, or feature toggles.
- Rebuild pinned libtiff 4.7.2 from its already-verified local archive into a separate install
  prefix, using the same codec/zlib configuration and provenance checks.
- Estimated impact: a multi-library Release rebuild, additional disk space for object files and
  static archives, and a need to rerun the complete LibreXpress regression/golden gates because
  linker inputs changed. Keep old outputs intact for comparison and immediate rollback.

## Packaging audit design

`scripts/audit_portable_package.ps1` is intentionally strict. It scans every staged executable,
runtime DLL and package text file against the actual source, build, dependency and Qt roots plus
the reported developer-root categories. There is no residual-path exception planned. It also
checks the exact runtime DLL allowlist, app icon resource IDs, notices, Qt platform/image plugins,
and forbidden test/debug/build/archive/ICC/Ghostscript content. New runtime files require a
conscious exact allowlist review.
