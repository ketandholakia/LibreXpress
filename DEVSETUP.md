# Windows development setup (verified 2026-12-06)

This is the exact environment and sequence used to produce a working
`build\LibreXpress.exe` (Release x64, MuPDF linked) and a passing `ctest`.

## Versions and paths

| Tool | Version | Location |
|---|---|---|
| Visual Studio Build Tools 2022 | 17.14.45 (17.14.37906.3) | `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools` |
| MSVC toolset | v143, 14.44.35207 (compiler 19.44.35230.0) | `...\VC\Tools\MSVC\14.44.35207` |
| Windows SDK | 10.0.28000.0 (26100 also installed) | `C:\Program Files (x86)\Windows Kits\10` |
| Git | 2.56.1.windows.1 | `C:\Program Files\Git` |
| Python | 3.13.17 | `%LOCALAPPDATA%\Programs\Python\Python313` |
| CMake | 4.5.2 (pip wheel) | `%LOCALAPPDATA%\Programs\Python\Python313\Scripts\cmake.exe` |
| Ninja | 1.13.2 | `%LOCALAPPDATA%\Programs\Python\Python313\Scripts\ninja.exe` |
| aqtinstall | 3.3.0 | installed in the same Python environment |
| Qt | 6.8.3, `msvc2022_64` | `C:\Qt\6.8.3\msvc2022_64` |
| MuPDF | tag `1.28.7` | `C:\src\mupdf` |
| MuPDF static libs | Release x64 | `C:\src\mupdf\platform\win32\x64\Release` |

Qt was installed with:

```bat
python -m pip install cmake ninja aqtinstall
python -m aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 --outputdir C:\Qt
```

Verified: `C:\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe` and
`C:\Qt\6.8.3\msvc2022_64\lib\Qt6Concurrent.lib` (plus the `QtConcurrent` headers) exist.
Qt Concurrent is used through its header-only API here, so the exe does not import
`Qt6Concurrent.dll`.

## Build MuPDF 1.28.7

```bat
git clone --recursive --depth 1 --branch 1.28.7 https://github.com/ArtifexSoftware/mupdf.git C:\src\mupdf
```

The solution's projects declare toolset `v142`; only v143/14.44 is installed here, so
override it on the MSBuild command line. Release x64 in `libmupdf` and `libthirdparty`
already uses `/MD` (`MultiThreadedDLL`). `libresources` was `/MT`, so its three
`<RuntimeLibrary>` entries in `platform\win32\libresources.vcxproj` were changed to
`MultiThreadedDLL` before building. No MuPDF source files were modified.

```bat
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
msbuild C:\src\mupdf\platform\win32\mupdf.sln /m ^
  /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v143 ^
  /t:libmupdf;libthirdparty;libresources /v:minimal
```

MuPDF 1.28 emits several static libraries, not just `libmupdf.lib` + `libthirdparty.lib`.
The libraries produced (and linked below) are:

| File | Size (bytes) |
|---|---:|
| `libmupdf.lib` | 773,614,694 |
| `libharfbuzz.lib` | 335,831,600 |
| `libtesseract.lib` | 190,246,396 |
| `libzxing.lib` | 98,639,056 |
| `libresources.lib` | 48,517,590 |
| `libthirdparty.lib` | 32,042,550 |
| `libleptonica.lib` | 20,991,814 |
| `libextract.lib` | 1,837,826 |
| `libmubarcode.lib` | 888,178 |
| `libpkcs7.lib` | 125,348 |

Headers: `C:\src\mupdf\include\mupdf\fitz.h` (2,980 bytes).

## Configure and build LibreXpress

Use `build.bat` from a normal command prompt:

```bat
build.bat
```

It locates vcvars with `vswhere`, resets `PATH` to the system minimum, calls
`vcvars64.bat`, runs the configure command below, builds, and runs `ctest`.
Override `PDFFIX_QT_PREFIX`, `PDFFIX_MUPDF_ROOT`, `PDFFIX_MUPDF_LIB_DIR`,
`PDFFIX_PY_DIR`, or `PDFFIX_PY_SCRIPTS` in the environment if your paths differ.
`export_app_integration_test` runs `python` from `PATH`, so `build.bat` appends
`PDFFIX_PY_DIR` to `PATH` before `ctest`.

The raw configure command is:

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64 ^
  -DPDFFIX_MUPDF_ROOT=C:\src\mupdf ^
  -DPDFFIX_MUPDF_LIB_DIR=C:\src\mupdf\platform\win32\x64\Release ^
  "-DPDFFIX_MUPDF_LIB_NAMES=libmupdf;libharfbuzz;libtesseract;libmubarcode;libextract;libpkcs7;libthirdparty;libresources;libleptonica;libzxing"
cmake --build build
ctest --test-dir build --output-on-failure
```

The configure output must contain:

```
-- pdffix: MuPDF libraries: .../libmupdf.lib;...
```

and must **not** contain `Building the stub engine`. `PDFFIX_USE_LCMS2` stays `OFF`.

## Release build

`build.bat` links the developer libraries, whose embedded paths fail the package audit.
Make release candidates with:

```powershell
pwsh -File scripts\build_release.ps1
```

It checks the path-remapped libraries against `scripts\release_libs.sha256`, builds and tests in
`build-release` with a fresh CMake cache, stages `dist\LibreXpress-win64-<commit>` and runs the
package audit. `-CheckOnly` verifies the libraries without building. A pass is not a clean-PC test.

## Run and test

```bat
build\LibreXpress.exe testdata\cmyk_spot_test.pdf
```

`testdata\cmyk_spot_test.pdf` is an A4 CMYK page generated with ReportLab 5.1.3
(`PCMYKColorSep`, spot names `PANTONE 485 C` and `PANTONE 300 C`). It has process
patches, a 400 % rich-black patch, both spot patches, and a spot-over-cyan patch.

Verified on this machine:

- `ctest`: 1/1 `core_test` passed.
- The window opens the PDF; the Separations panel lists Cyan, Magenta, Yellow, Black,
  PANTONE 300 C, and PANTONE 485 C with mean coverage.
- Hover over Cyan reads `C 100% ... TAC 100%`; hover over the spot reads
  `PANTONE 485 C 100%`; hover over rich black reads `C 100% M 100% Y 100% K 100% TAC 400%`.
- Unchecking Cyan removes cyan from the preview; Solo on Magenta shows only magenta.
- TAC highlight paints the 400 % patch.
- Closing the window exits with code 0.

## Notes and known issues

- **`vcvars64.bat` failed with "The input line is too long."** The inherited `PATH`
  was ~7.4 KB and vcvars appends enough to cross cmd.exe's 8191-character limit.
  `build.bat` sets `PATH` to `C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem`
  before calling vcvars. If you call vcvars manually from a long environment, do the
  same.
- **`LNK1327: failure during running rc.exe` at the ninja link step** happens when the
  pip-cmake Python `Scripts` directory (`...\Programs\Python\Python313\Scripts`)
  is prepended to `PATH` *after* vcvars — something there shadows a DLL that `rc.exe`
  loads during the manifest embed (reproduced 3/3 with, 0/3 without). `build.bat` does
  it right: minimal `PATH` first, vcvars, and the tool paths are already absolute in the
  CMake cache, so don't add `Scripts` to `PATH` in build wrappers; call
  `cmake.exe`/`ninja.exe`/`ctest.exe` by full path instead. Verified 2026-12-09.
- **CTest requires a user-writable `%TEMP%`.** `core_test` stages Fixups outputs under
  `std::filesystem::temp_directory_path()`. When a build/test is driven from a shell
  whose `TEMP` resolves to a restricted directory (for example a sandboxed shell where
  `TEMP` maps to `C:\Windows\TEMP`), `testFixups` aborts with `0xc0000409`
  (`directory_iterator: Access is denied.`). Set `TEMP`/`TMP` to a user-writable
  directory before running ctest in such environments. Verified 2026-12-09.
- **Parallel LTCG links can die silently on a memory-constrained machine.** The MuPDF
  static libraries are built with `/GL`, so every link restarts under `/LTCG` and spikes
  several GB of commit memory; with ninja's default parallelism several such links run
  concurrently. On a machine with little free RAM the links can fail with
  `0x40010004`/`0xFFFFFFFF` and no diagnostics. Recovery: re-run
  `cmake --build build -j 2` (ninja resumes; no build.bat or code changes needed), then
  run the ctest step of `build.bat`. Verified 2026-12-09.
- **No `/MT` vs `/MD` mismatch.** All MuPDF Release x64 objects used by the app are
  `/MD`, matching Qt and the final link. There is no `LNK2038`.
- **CMake 4.5 prints a CMP0156 deprecation warning** from Qt 6.8's CMake helpers.
  It is harmless. The project's `cmake_minimum_required(VERSION 3.21)` is fine.
- **Spot swatch colour is neutral gray in this build.** `PdfSeparationEngine` calls
  `fz_disable_icc()` when opening the document. For PDFs whose spot alternate space is
  `DeviceCMYK`, `fz_separation_equivalent(..., fz_device_lab, ...)` needs the ICC path,
  which is disabled, so the engine falls back to its gray swatch. Plate separation,
  coverage, toggles, and the hover read-out are unaffected. Fixing the swatch colour
  would require a source change in `core/PdfSeparationEngine.cpp` (for example,
  computing the Lab equivalent in a separate ICC-enabled context); it is not a build
  problem, so `core/` and `app/` were left untouched.
