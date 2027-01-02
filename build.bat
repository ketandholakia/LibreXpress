@echo off
setlocal EnableExtensions

rem LibreXpress one-command Release build (Ninja + MSVC 2022 x64).
rem Override these variables before running, or edit the defaults.
if not defined PDFFIX_QT_PREFIX set "PDFFIX_QT_PREFIX=C:\Qt\6.8.3\msvc2022_64"
if not defined PDFFIX_MUPDF_ROOT set "PDFFIX_MUPDF_ROOT=C:\src\mupdf"
if not defined PDFFIX_MUPDF_LIB_DIR set "PDFFIX_MUPDF_LIB_DIR=%PDFFIX_MUPDF_ROOT%\platform\win32\x64\Release"
if not defined PDFFIX_PY_DIR set "PDFFIX_PY_DIR=%LOCALAPPDATA%\Programs\Python\Python313"
if not defined PDFFIX_PY_SCRIPTS set "PDFFIX_PY_SCRIPTS=%PDFFIX_PY_DIR%\Scripts"

rem Optional libtiff for print export (Phase 8.2). NEVER downloaded here: run scripts\provision_libtiff.bat once.
if not defined PDFFIX_DEPS set "PDFFIX_DEPS=D:\ketan\github\pdffix_export_deps"
if not defined PDFFIX_LIBTIFF_ROOT if exist "%PDFFIX_DEPS%\libtiff_prod\install\PROVENANCE.txt" set "PDFFIX_LIBTIFF_ROOT=%PDFFIX_DEPS%\libtiff_prod\install"
set "LIBTIFF_ARG="
if defined PDFFIX_LIBTIFF_ROOT set "LIBTIFF_ARG=-DPDFFIX_LIBTIFF_ROOT=%PDFFIX_LIBTIFF_ROOT%"
set "LIBTIFF_SRC_ARG="
if defined PDFFIX_LIBTIFF_SOURCE_ROOT set "LIBTIFF_SRC_ARG=-DPDFFIX_LIBTIFF_SOURCE_ROOT=%PDFFIX_LIBTIFF_SOURCE_ROOT%"
if not defined PDFFIX_LIBTIFF_ROOT echo NOTE: libtiff not provisioned - TIFF export will be DISABLED in this build ^(see scripts\provision_libtiff.bat^).

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
if not defined PDFFIX_BUILD_DIR set "PDFFIX_BUILD_DIR=%ROOT%\build"

rem vcvars64 appends to PATH. The inherited PATH on this machine is already
rem near cmd.exe's 8191-character limit, so start from the system minimum.
set "PATH=C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
  echo ERROR: vswhere.exe not found. Install VS 2022 Build Tools with the C++ workload.
  exit /b 1
)
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (
  echo ERROR: no Visual Studio install with the MSVC x64 tools was found.
  exit /b 1
)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1

rem Do not add PDFFIX_PY_SCRIPTS to PATH: it breaks rc.exe at link time (see DEVSETUP.md).
rem The tools below are called by full path instead.
set "CMAKE=cmake"
set "CTEST=ctest"
set "NINJA=ninja"
if exist "%PDFFIX_PY_SCRIPTS%\cmake.exe" set "CMAKE=%PDFFIX_PY_SCRIPTS%\cmake.exe"
if exist "%PDFFIX_PY_SCRIPTS%\ctest.exe" set "CTEST=%PDFFIX_PY_SCRIPTS%\ctest.exe"
if exist "%PDFFIX_PY_SCRIPTS%\ninja.exe" set "NINJA=%PDFFIX_PY_SCRIPTS%\ninja.exe"

if not exist "%PDFFIX_QT_PREFIX%\bin\windeployqt.exe" (
  echo ERROR: Qt not found at "%PDFFIX_QT_PREFIX%".
  exit /b 1
)
if not exist "%PDFFIX_MUPDF_ROOT%\include\mupdf\fitz.h" (
  echo ERROR: MuPDF headers not found under "%PDFFIX_MUPDF_ROOT%".
  exit /b 1
)
if not exist "%PDFFIX_MUPDF_LIB_DIR%\libmupdf.lib" (
  echo ERROR: libmupdf.lib not found in "%PDFFIX_MUPDF_LIB_DIR%".
  exit /b 1
)

rem MuPDF 1.28 splits its dependencies into separate static libraries.
set "MUPDF_LIBS=libmupdf;libharfbuzz;libtesseract;libmubarcode;libextract;libpkcs7;libthirdparty;libresources;libleptonica;libzxing"

"%CMAKE%" -S "%ROOT%" -B "%PDFFIX_BUILD_DIR%" -G Ninja %PDFFIX_CMAKE_ARGS% ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_MAKE_PROGRAM="%NINJA%" ^
  -DCMAKE_PREFIX_PATH="%PDFFIX_QT_PREFIX%" ^
  -DPDFFIX_MUPDF_ROOT="%PDFFIX_MUPDF_ROOT%" ^
  -DPDFFIX_MUPDF_LIB_DIR="%PDFFIX_MUPDF_LIB_DIR%" ^
  "-DPDFFIX_MUPDF_LIB_NAMES=%MUPDF_LIBS%" ^
  %LIBTIFF_ARG% %LIBTIFF_SRC_ARG%
if errorlevel 1 exit /b 1

"%CMAKE%" --build "%PDFFIX_BUILD_DIR%"
if errorlevel 1 exit /b 1

rem export_app_integration_test runs "python" from PATH. Appended only now, after the build.
if exist "%PDFFIX_PY_DIR%\python.exe" set "PATH=%PATH%;%PDFFIX_PY_DIR%"
if not exist "%PDFFIX_PY_DIR%\python.exe" echo NOTE: python.exe not found in "%PDFFIX_PY_DIR%" - set PDFFIX_PY_DIR, or export_app_integration_test may fail.

"%CTEST%" --test-dir "%PDFFIX_BUILD_DIR%" --output-on-failure
exit /b %errorlevel%
