# Phase 8.4B dependency rebuild verification

Date: 2026-12-12. All rebuilt artifacts were written outside the repository and outside the
previously qualified dependency output locations.

## MuPDF

- Version: **1.28.7**.
- Source identity: Git commit `7f219ad862f17bb33eb1f4f716a8c03c1b588d9e`, exact tag `1.28.7`.
- Source origin was detached clone
  `D:\ketan\github\pdffix_export_deps\phase8_4b_mupdf_src`. The pinned third-party submodule commits
  were copied from the shared source checkout; their commit IDs matched the initialized submodules
  in `C:\src\mupdf`. No MuPDF C/C++ source or feature switch was changed.
- Exact pinned submodule source IDs:
  - brotli `05d2263409056fde56805e9cdabd2d31a1f1d427`
  - cmark-gfm `74e0f5b6b62bbdd1e262c92f4bb2c6c871c6307e`
  - curl `f43c6fbb2dbdf68dfdd0f0c3399e3711a621614a`
  - extract `8750ac39c30a0d65119b426b5a491c5b8e8bf674`
  - freeglut `d5e2256d571b3ef66fb60716c99e35e9d3e570a2`
  - freetype `0a0221a1347e2f1e07c395263540026e9a0aa7c7`
  - gumbo-parser `61bd4e736c3b342e592f65be0d65ec6a0acd8dcb`
  - harfbuzz `c28ba35a1e6dc4b6b32e2b1d11fd2a408f6c86bb`
  - jbig2dec `dc15c39bbbddc90f79c14563d2eb5a794106be8f`
  - lcms2 `d69c64417c4a33a4629957fc0e08f4f4c5abcc3d`
  - leptonica `7fbe9ea76d1e0c48a02b2ed371d24f92c7bac40c`
  - libjpeg `627faae398468d5d11e3d694dc325432f734b5c4`
  - mujs `2c61a7bed7e7625c03c6e82e644a711ac4471c1e`
  - openjpeg `957029eb875eee1118743f200cb86da9d8289de2`
  - tesseract `ad0f76d971946512a62c933f490c8111877eddaa`
  - zint `7a9fdd6cd00cd5bfd0082705d934c13ef84f25e1`
  - zlib `da607da739fa6047df13e66a2af6b8bec7c2a498`
  - zxing-cpp `742aef959e12a41eda494df78fd567c2e715ff57`
- The copied Windows project files changed only build placement/path metadata and the pre-existing
  Release `/MD` compatibility setting for `libresources`: unique isolated `IntDir`, MSVC
  deterministic `/pathmap` for source/dependency paths, and no change to optimization, project
  selection, or MuPDF feature configuration. The old failed intermediate build log is retained
  outside the repo as `build.log`; it records missing copied zxing sources and is superseded by the
  complete `build-final.log`.
- Compiler/linker: MSVC compiler 19.44.35230.0 and linker 14.44.35230.0 from toolset files
  14.44.35207; x64 Release static-library projects (`PlatformToolset=v142` in the pinned project
  files), `/MD` (dynamic CRT), `/Zi` PDB generation. Path mapping changes debug/source diagnostics,
  not renderer options. Linker used the 64-bit linker retry for the large `libmupdf.lib`.
- `build-final.log` records successful output for all ten configured project libraries and no
  compiler/linker errors. The app's fresh Release link and rendering/regression gates below consume
  these outputs.
- Isolated output directory:
  `D:\ketan\github\pdffix_export_deps\phase8_4b_mupdf_final_libs`.

| Static library | SHA-256 |
|---|---|
| `libextract.lib` | `041f644261b124f068624bed4a0475e56d4970e00581799fb5f5214bd554599b` |
| `libharfbuzz.lib` | `529391a9efcea6fe7b14b621b472e8c1ba0db415ff3e6b561836d497efdbA41b` |
| `libleptonica.lib` | `4b3f96c3de75fd0662b0f0069c493d6c3457ec812c88006364bff9cc97d4f83c` |
| `libmubarcode.lib` | `6c62eb74c392d502bf614471c10d79458a6956ec86ac14ede72dcbbf16d88370` |
| `libmupdf.lib` | `8fad25bcdbcbeFA31690c3bd986b340c9caf91f2960cdf70518c237c5bca814a` |
| `libpkcs7.lib` | `3d24fce0ce5a4be6bcd87c5332917924bf7578db13e4a6fefeaaB3c5341cfb74` |
| `libresources.lib` | `44ea8a2f2c7fb8809a0006c5970a484397f6f12634cd52f596f1993fa89dc442` |
| `libtesseract.lib` | `2dd67d5f170407afde38bed39a9fa54a0233d31039e228f4fa815e88616984f9` |
| `libthirdparty.lib` | `0e0ec6f7f9c00044c43610a739dbf2e2e566763ab2c58d7bd13e1a1932cf5346` |
| `libzxing.lib` | `a09738b15812671eba5ea945f0ebd5e1a47c8f5273f927f147b0b6db598ad700` |

## libtiff

- Version: **4.7.2**, from the already pinned local archive; archive SHA-256
  `672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a`; detached signature
  verified as `VALIDSIG` for fingerprint `B1FA7D81EEB8E66399178B9733EBBFC47B3DD87D`.
- Configuration: CMake/Ninja x64 Release; static libtiff (`BUILD_SHARED_LIBS=OFF`,
  `tiff-static=ON`); `/MD`, zlib enabled; JPEG, WebP, ZSTD, LZMA, tests/tools/contrib disabled as in
  the pinned production feature set. No dependency upgrade or codec feature was introduced.
- Isolated prefix:
  `D:\ketan\github\pdffix_export_deps\phase8_4b_libtiff\install`.
- `tiff.lib` SHA-256:
  `b9c17c96931209219c9e07e8208a7aaa72443618ce5e8fd8f1bae2805b5d712a`.
- `tiffxx.lib` SHA-256:
  `ac51357c0202f84969ab66dfbc978220dc10a1d2bb37f3c0e5edde15d188b1ae`.
- Provenance enables LZW, PackBits, Deflate, and CCITT. libtiff is static. Its CMake cache points to
  the existing shared zlib archive for configuration, but the static `tiff.lib` does not embed
  zlib; the actual LibreXpress link line explicitly resolves zlib through the isolated rebuilt
  `libthirdparty.lib`. That archive contains zlib symbols (including `zlibVersion`, `inflate`, and
  `uncompress`); no zlib DLL is in the package or executable import table. The executable's
  imported runtime DLLs are Qt, Windows, and VC runtime components.

## Comparison and shared-install protection

The prior shared source checkout is still at MuPDF commit
`7f219ad862f17bb33eb1f4f716a8c03c1b588d9e` / tag `1.28.7`. Its pre-existing tracked
`platform/win32/libresources.vcxproj` `/MD` customization was observed and copied to the isolated
clone; no write/build was run in `C:\src\mupdf`. The shared Release archive timestamps remain
2026-12-06 and their recorded final hashes are:

| Shared library (C:\src\mupdf) | SHA-256 |
|---|---|
| `libmupdf.lib` | `4659ac0f2778275ead2510943f2ea0f3fd6b93ca8a0f7aaf31b1e986d94d0db7` |
| `libresources.lib` | `cd31e46d06be46a213d535014a87f880ba41993236b56eb057ad36fc013b026c` |
| `libthirdparty.lib` | `c0a1cb8850b3ca33568d96ed716ee40e4e1bce44e774f988d450ca1363d24012` |

The isolated archives differ bytewise, as expected for a rebuild with remapped debug/source paths
and unique intermediates. They are not represented as bit-identical. The complete fresh app build,
all 23 golden render cases with unchanged hash file, full TIFF regression suites, strict adaptive
fidelity checks, and JPX concurrency matrix are the behavioral comparison evidence. These pass for
the tested cases; they do not establish equivalence for every possible PDF.

No changes were made to the shared MuPDF build outputs, the previous libtiff install, or any other
worktree.
