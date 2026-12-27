@echo off
setlocal EnableExtensions

rem ============================================================================
rem Stage a LibreXpress Windows release-candidate distribution folder.
rem
rem Usage (from any directory):
rem   scripts\package_windows.bat [BUILD_DIR] [DEST_DIR]
rem
rem BUILD_DIR defaults to <repo>\build   DEST_DIR defaults to <repo>\dist\LibreXpress-win64
rem
rem The staged folder contains the executable, the Qt runtime deployed next to it
rem (windeployqt output), and the applicable license notices. Launch it from
rem outside the source tree to verify the bundle.
rem ============================================================================

set "SCRIPT_DIR=%~dp0"
set "ROOT=%SCRIPT_DIR%..\"
set "BUILD=%~1"
if "%BUILD%"=="" set "BUILD=%ROOT%build"
set "DEST=%~2"
if "%DEST%"=="" set "DEST=%ROOT%dist\LibreXpress-win64"

if not exist "%BUILD%\LibreXpress.exe" (
  echo ERROR: %BUILD%\LibreXpress.exe not found. Run build.bat first.
  exit /b 1
)

echo Staging distribution from "%BUILD%" to "%DEST%" ...
if exist "%DEST%" (
  echo ERROR: refusing to replace existing staging directory "%DEST%".
  exit /b 1
)
mkdir "%DEST%" >nul 2>&1
if errorlevel 1 exit /b 1

rem --- Application executable -------------------------------------------------
copy /y "%BUILD%\LibreXpress.exe" "%DEST%\" >nul || exit /b 1

rem --- Explorer preview handler (registered only by the installer) -------------
copy /y "%BUILD%\librexpress_preview.dll" "%DEST%\" >nul || exit /b 1

rem --- Qt runtime DLLs deployed by windeployqt --------------------------------
for %%F in ("%BUILD%\*.dll") do copy /y "%%F" "%DEST%\" >nul

rem --- Qt plugin directories ---------------------------------------------------
rem The excluded image formats come from the optional Qt Image Formats add-on; the app does not use them.
for %%D in (platforms styles imageformats iconengines tls networkinformation generic) do (
  if exist "%BUILD%\%%D" (
    robocopy "%BUILD%\%%D" "%DEST%\%%D" /e /xf qicns.dll qtga.dll qtiff.dll qwbmp.dll qwebp.dll /njh /njs /ndl /nc /ns >nul
    if errorlevel 8 exit /b 1
  )
)

rem --- License notices and user documentation -----------------------------------
copy /y "%ROOT%LICENSE" "%DEST%\" >nul
copy /y "%ROOT%NOTICE" "%DEST%\" >nul
copy /y "%ROOT%THIRD_PARTY_NOTICES.md" "%DEST%\" >nul
robocopy "%ROOT%licenses" "%DEST%\licenses" *.txt /njh /njs /ndl /nc /ns >nul
if errorlevel 8 exit /b 1
copy /y "%ROOT%docs\deployment\TIFF_EXPORT_USER_GUIDE.md" "%DEST%\TIFF_EXPORT_USER_GUIDE.md" >nul || exit /b 1

echo Done. Staged distribution: "%DEST%"
echo Verify it by launching "%DEST%\LibreXpress.exe" from outside the source tree.
endlocal
