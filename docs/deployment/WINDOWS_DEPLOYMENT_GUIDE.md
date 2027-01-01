# LibreXpress Windows Deployment Guide (v0.1.0)

## Phase 8.4B internal QA2 candidate (not for distribution)

The replacement artifact passed the strict package audit and a same-host staged minimal-PATH
launch/open/normal-close check. It has **not** passed the actual application TIFF export matrix or
independent app-output decoding. It is not production qualified and must remain internal.

| Artifact | Path | Size (bytes) | SHA-256 |
|---|---|---:|---|
| Staged folder | `dist/LibreXpress-win64-tiff-qa2/` | — | — |
| Internal QA ZIP | `dist/LibreXpress-0.1.0-win64-portable-tiff-qa2.zip` | 61,554,705 | `bd2eabf2b14be3a32e967e744f9a402ca12c6a2023d7b482beccf74a06c83d5a` |

See `docs/prepress/PHASE8_4B_DEPLOYMENT_REPORT.md` for disposition and the remaining acceptance
gaps. The prior `...-qa.zip` remains quarantined and unchanged.

## Phase 8.4A internal TIFF QA candidate (not a release)

Candidate built with `scripts/package_zip.ps1` from the current Release build:

| Artifact | Path | Size (bytes) | SHA-256 |
|---|---|---:|---|
| Staged folder | `dist/LibreXpress-win64-tiff-qa/` | — | — |
| Internal QA ZIP | `dist/LibreXpress-0.1.0-win64-portable-tiff-qa.zip` | 66,179,392 | `2a7f209b03925478eb1c1ca6d892844092f617a0704e3969afe9606ce73b087f` |

This artifact is an internal QA candidate only, not a release, and is **quarantined / not for
distribution**: a byte-string audit found development paths in the executable and developer README.
Its repository-side ZIP hash does not imply clean-PC, TIFF export-matrix, accessibility, or external
RIP qualification. It contains the application, Qt runtime/plugins, and repository license notices,
without test executables, PDF fixtures, ICC profiles, local dependency archives, Ghostscript binaries,
or a separate libtiff DLL. The static libtiff/CCITT claim is based on the pinned dependency/build
configuration and runtime codec query, not on a clean-PC execution. See `CLEAN_PC_QA_REPORT.md`.

## 1. Distribution Artifacts

| Artifact | Path | Size (bytes) | SHA-256 |
|---|---|---:|---|
| Staged distribution folder | `dist/LibreXpress-win64/` | — | — |
| Portable ZIP archive | `dist/LibreXpress-0.1.0-win64-portable.zip` | `60,352,988` | `a62006ee8a22dc07329df1cbb8fbb30984b7c7be3e201adb27809627270ffaa3` |
| Portable ZIP checksum file | `dist/LibreXpress-0.1.0-win64-portable.zip.sha256` | — | — |
| VC++ Runtime Prerequisite (x64) | `build/vc_redist.x64.exe` | `25,635,768` | `cc0ff0eb1dc3f5188ae6300faef32bf5beeba4bdd6e8e445a9184072096b713b` |

## 2. Included & Excluded Contents

- **Included in `dist/LibreXpress-win64/`**:
  - `LibreXpress.exe` (44,555,264 bytes)
  - Qt 6.8.3 runtime DLLs (`Qt6Core.dll`, `Qt6Gui.dll`, `Qt6Network.dll`, `Qt6PrintSupport.dll`, `Qt6Svg.dll`, `Qt6Widgets.dll`)
  - ANGLE / software OpenGL / shader DLLs (`opengl32sw.dll`, `d3dcompiler_47.dll`, `dxcompiler.dll`, `dxil.dll`)
  - Qt plugin directories (`platforms/`, `styles/`, `imageformats/`, `iconengines/`, `tls/`, `networkinformation/`, `generic/`)
  - Documentation and legal notices (`LICENSE`, `NOTICE`, `THIRD_PARTY_NOTICES.md`, `README.md`, `USER_GUIDE.md`, `RELEASE_QA_CHECKLIST.md`)
- **Excluded (enforced by `scripts/package_zip.ps1`)**:
  - Test executables (`*_test.exe`), spike/probe executables, build intermediates, test PDFs (`*.pdf`), screenshot baselines, restricted ICC fixtures (`*.icc`, `*.icm`), and private user settings.
- The current candidate's executable/README path-string scan failed; package file-type exclusions do
  not establish that binaries are free of embedded build paths.

## 3. Target PC Prerequisites

- **OS**: Windows 10 / 11 x64.
- **No SDKs required**: Does **not** require Qt SDK, Visual Studio, MuPDF SDK, CMake, or CorelDRAW.
- **Microsoft Visual C++ 2015–2022 Redistributable (x64)**: `LibreXpress.exe` dynamically links `MSVCP140.dll`, `VCRUNTIME140.dll`, and `VCRUNTIME140_1.dll`. On clean Windows PCs without the VC++ x64 runtime installed, run `vc_redist.x64.exe` before launching the portable executable (the Inno Setup installer checks `HKLM\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64\Installed` and installs it automatically when needed).

## 4. Settings Storage & Portability

- Application settings (window layout, workspace presets, recent files, ICC profile path, preflight settings) are stored via `QSettings` in the Windows Registry under `HKEY_CURRENT_USER\Software\LibreXpress\LibreXpress`.
- Because settings live in the user's Windows Registry rather than an `.ini` file beside `LibreXpress.exe`, **settings are per-user on the machine, not portable across PCs**.

## 5. ICC Profile Availability & Fallback

- No hardcoded development-machine or CorelDRAW ICC paths are embedded in the binary.
- When no external ICC profile is configured or a previously configured profile file is missing/unreadable on a target PC:
  - Embedded PDF `/OutputIntents` and embedded image ICC profiles are still honoured by MuPDF.
  - Unprofiled/fallback CMYK display and plate rendering fall back safely to MuPDF's built-in `fz_device_cmyk(ctx)` (SWOP), and missing external soft-proof profiles do not masquerade as active external ICC soft proofing.

## 6. Licensing & Public Redistribution Obligations

- LibreXpress links **MuPDF (AGPL-3.0)** and **Qt 6.8.3 (LGPL-3.0)** and bundles `LICENSE`, `NOTICE`, and `THIRD_PARTY_NOTICES.md`.
- Local internal packaging is authorized. **Public binary distribution** requires fulfilling all applicable AGPL-3.0 / LGPL-3.0 corresponding-source and written-offer obligations and confirming no restricted third-party ICC profiles are redistributed.
