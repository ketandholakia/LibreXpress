@echo off
setlocal EnableExtensions EnableDelayedExpansion

rem ===========================================================================================================
rem Reproducible, verified build of libtiff for LibreXpress print export (Phase 8.2).
rem
rem   scripts\provision_libtiff.bat [archive.tar.gz] [/download] [/signature]
rem
rem Rules (never relaxed):
rem   * NOTHING is downloaded unless you pass /download. Without it you must supply (or place) the archive yourself.
rem   * The archive is accepted only if its SHA-256 equals the PINNED value below. A mismatch aborts before extraction.
rem   * /signature additionally verifies the detached PGP signature (tiff-4.7.2.tar.gz.sig next to the archive) with
rem     gpg in a THROWAWAY keyring against the pinned signer fingerprint. A checksum is integrity evidence only;
rem     the signature is the publisher-authentication evidence. See docs\prepress\PHASE8_2_DEPENDENCIES.md.
rem   * Output goes to %PDFFIX_DEPS%\libtiff\install (default D:\ketan\github\pdffix_export_deps\libtiff_prod\install),
rem     never into the repository, never system-wide.
rem
rem Environment overrides: PDFFIX_DEPS, PDFFIX_MUPDF_ROOT, PDFFIX_PY_SCRIPTS (cmake/ninja location).
rem ===========================================================================================================

set "TIFF_VERSION=4.7.2"
set "TIFF_ARCHIVE_NAME=tiff-%TIFF_VERSION%.tar.gz"
set "TIFF_SHA256=672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a"
set "TIFF_URL=https://download.osgeo.org/libtiff/%TIFF_ARCHIVE_NAME%"
set "TIFF_SIGNER_FPR=B1FA7D81EEB8E66399178B9733EBBFC47B3DD87D"

if not defined PDFFIX_DEPS set "PDFFIX_DEPS=D:\ketan\github\pdffix_export_deps"
if not defined PDFFIX_MUPDF_ROOT set "PDFFIX_MUPDF_ROOT=C:\src\mupdf"
if not defined PDFFIX_PY_SCRIPTS set "PDFFIX_PY_SCRIPTS=C:\Users\Ketan\AppData\Local\MacroVix\tools\python-3.13.16-x64\Scripts"
set "WORK=%PDFFIX_DEPS%\libtiff_prod"
set "ARCHIVE=%PDFFIX_DEPS%\downloads\%TIFF_ARCHIVE_NAME%"
set "DO_DOWNLOAD=0"
set "DO_SIG=0"

:args
if "%~1"=="" goto args_done
if /I "%~1"=="/download" (set "DO_DOWNLOAD=1" & shift & goto args)
if /I "%~1"=="/signature" (set "DO_SIG=1" & shift & goto args)
set "ARCHIVE=%~1"
shift
goto args
:args_done

if not exist "%ARCHIVE%" (
  if "%DO_DOWNLOAD%"=="1" (
    echo Downloading %TIFF_URL% because /download was given...
    if not exist "%PDFFIX_DEPS%\downloads" mkdir "%PDFFIX_DEPS%\downloads"
    curl -sS -L -o "%ARCHIVE%" "%TIFF_URL%" || (echo ERROR: download failed & exit /b 1)
    curl -sS -L -o "%ARCHIVE%.sig" "%TIFF_URL%.sig"
  ) else (
    echo ERROR: archive not found: %ARCHIVE%
    echo Place the official %TIFF_ARCHIVE_NAME% there, or pass its path, or pass /download to fetch it explicitly.
    exit /b 2
  )
)

rem ---- pinned checksum ----------------------------------------------------------------------------------------
set "GOT="
for /f "skip=1 tokens=*" %%h in ('certutil -hashfile "%ARCHIVE%" SHA256') do if not defined GOT set "GOT=%%h"
set "GOT=%GOT: =%"
if /I not "%GOT%"=="%TIFF_SHA256%" (
  echo ERROR: SHA-256 mismatch for %ARCHIVE%
  echo   expected %TIFF_SHA256%
  echo   actual   %GOT%
  exit /b 3
)
echo SHA-256 matches the pinned value.

rem ---- optional publisher authentication ------------------------------------------------------------------------
rem No parentheses in this text: it is echoed inside a parenthesised batch block that writes PROVENANCE.txt,
rem and an unescaped ')' there would end the block early and leave the stamp incomplete.
set "SIGSTATUS=not requested - checksum only"
if "%DO_SIG%"=="1" (
  if not exist "%ARCHIVE%.sig" (echo ERROR: signature file missing: %ARCHIVE%.sig & exit /b 4)
  set "GPGDIR=%TEMP%\lx_gpg_%RANDOM%%RANDOM%"
  mkdir "!GPGDIR!"
  rem MSYS/Git-for-Windows gpg needs a forward-slash absolute path (C:\x is read as relative); /c/x works
  set "GPGFWD=!GPGDIR:\=/!"
  set "GNUPGHOME=/!GPGFWD:~0,1!!GPGFWD:~2!"
  curl -sS -L -o "!GPGDIR!\key.asc" "https://keys.openpgp.org/vks/v1/by-fingerprint/%TIFF_SIGNER_FPR%" || (echo ERROR: could not fetch the signer key & exit /b 4)
  gpg --batch --import "!GPGDIR!\key.asc" >nul 2>&1
  gpg --batch --status-fd 1 --verify "%ARCHIVE%.sig" "%ARCHIVE%" > "!GPGDIR!\verify.txt" 2>&1
  findstr /C:"[GNUPG:] VALIDSIG %TIFF_SIGNER_FPR%" "!GPGDIR!\verify.txt" >nul
  if errorlevel 1 goto sigfail
  rmdir /s /q "!GPGDIR!"
  set "SIGSTATUS=VALIDSIG for pinned fingerprint %TIFF_SIGNER_FPR%"
  echo Signature verified: !SIGSTATUS!
)

rem ---- toolchain ----------------------------------------------------------------------------------------------
set "PATH=C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem"
set "VSINSTALL="
rem MSYS/Git-bash strips variables whose names contain parentheses, so do not rely on %%ProgramFiles(x86)%%
set "PF86=%ProgramFiles(x86)%"
if not defined PF86 set "PF86=C:\Program Files (x86)"
set "ProgramFiles(x86)=%PF86%"
set "PATH=%PATH%;%PF86%\Microsoft Visual Studio\Installer"
set "VSWHERE=%PF86%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (echo ERROR: Visual Studio C++ tools not found & exit /b 5)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 5
set "CMAKE=%PDFFIX_PY_SCRIPTS%\cmake.exe"
set "NINJA=%PDFFIX_PY_SCRIPTS%\ninja.exe"
if not exist "%CMAKE%" set "CMAKE=cmake"
if not exist "%NINJA%" set "NINJA=ninja"
if not exist "%PDFFIX_MUPDF_ROOT%\thirdparty\zlib\zlib.h" (echo ERROR: MuPDF zlib headers not found under %PDFFIX_MUPDF_ROOT% & exit /b 5)
set "MUPDF_LIBDIR=%PDFFIX_MUPDF_ROOT%\platform\win32\x64\Release"
if not exist "%MUPDF_LIBDIR%\libthirdparty.lib" (echo ERROR: libthirdparty.lib not found & exit /b 5)

rem ---- extract (fresh) + build --------------------------------------------------------------------------------
if exist "%WORK%\src" rmdir /s /q "%WORK%\src"
if exist "%WORK%\build" rmdir /s /q "%WORK%\build"
if exist "%WORK%\install" rmdir /s /q "%WORK%\install"
mkdir "%WORK%\src" || exit /b 6
tar -xzf "%ARCHIVE%" -C "%WORK%\src" || (echo ERROR: extraction failed & exit /b 6)

rem zlib is MuPDF's own bundled zlib (libthirdparty.lib) so that exactly ONE zlib is linked into the program.
rem Only LZW, PackBits, Deflate and CCITT G4 are compiled in. Everything else is off.
"%CMAKE%" -S "%WORK%\src\tiff-%TIFF_VERSION%" -B "%WORK%\build" -G Ninja -DCMAKE_MAKE_PROGRAM="%NINJA%" ^
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL -DBUILD_SHARED_LIBS=OFF ^
  -DCMAKE_INSTALL_PREFIX="%WORK%\install" ^
  -Dtiff-tools=OFF -Dtiff-tests=OFF -Dtiff-contrib=OFF -Dtiff-docs=OFF -Dtiff-opengl=OFF -Dcxx=OFF ^
  -Dzlib=ON -DZLIB_INCLUDE_DIR="%PDFFIX_MUPDF_ROOT:\=/%/thirdparty/zlib" -DZLIB_LIBRARY="%MUPDF_LIBDIR:\=/%/libthirdparty.lib" ^
  -Dlzw=ON -Dpackbits=ON -Dccitt=ON -Dmdi=OFF ^
  -Dlibdeflate=OFF -Djpeg=OFF -Djpeg12=OFF -Djbig=OFF -Dlerc=OFF -Dlzma=OFF -Dzstd=OFF -Dwebp=OFF -Dpixarlog=OFF ^
  -Dold-jpeg=OFF -Dlogluv=OFF -Dthunder=OFF -Dnext=OFF > "%WORK%\configure.log" 2>&1
if errorlevel 1 (type "%WORK%\configure.log" & exit /b 7)
"%CMAKE%" --build "%WORK%\build" -j 2 > "%WORK%\build.log" 2>&1
if errorlevel 1 (type "%WORK%\build.log" & exit /b 7)
"%CMAKE%" --install "%WORK%\build" >> "%WORK%\build.log" 2>&1
if errorlevel 1 (type "%WORK%\build.log" & exit /b 7)

rem ---- provenance stamp: build/CMake refuses a libtiff root without a matching stamp --------------------------
(
  echo libtiff_version=%TIFF_VERSION%
  echo archive_sha256=%TIFF_SHA256%
  echo signature=%SIGSTATUS%
  echo signer_fingerprint=%TIFF_SIGNER_FPR%
  echo codecs=lzw,packbits,zlib^(deflate^),ccitt
  echo zlib=MuPDF bundled libthirdparty.lib
  echo runtime=/MD static
) > "%WORK%\install\PROVENANCE.txt"
echo libtiff %TIFF_VERSION% provisioned at %WORK%\install
exit /b 0

:sigfail
type "%GPGDIR%\verify.txt"
rmdir /s /q "%GPGDIR%"
echo ERROR: signature NOT verified against the pinned fingerprint.
exit /b 4
