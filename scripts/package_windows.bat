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
if exist "%DEST%" rmdir /s /q "%DEST%"
mkdir "%DEST%" >nul 2>&1
if errorlevel 1 exit /b 1

rem --- Application executable -------------------------------------------------
copy /y "%BUILD%\LibreXpress.exe" "%DEST%\" >nul || exit /b 1

rem --- Qt runtime DLLs deployed by windeployqt --------------------------------
for %%F in ("%BUILD%\*.dll") do copy /y "%%F" "%DEST%\" >nul

rem --- Qt plugin directories ---------------------------------------------------
for %%D in (platforms styles imageformats iconengines tls networkinformation generic multimedia) do (
  if exist "%BUILD%\%%D" robocopy "%BUILD%\%%D" "%DEST%\%%D" /e /njh /njs /ndl /nc /ns >nul
)

rem --- License notices and documentation ---------------------------------------
copy /y "%ROOT%LICENSE" "%DEST%\" >nul
copy /y "%ROOT%NOTICE" "%DEST%\" >nul
copy /y "%ROOT%THIRD_PARTY_NOTICES.md" "%DEST%\" >nul
copy /y "%ROOT%README.md" "%DEST%\" >nul
if exist "%ROOT%docs\USER_GUIDE.md" (
  copy /y "%ROOT%docs\USER_GUIDE.md" "%DEST%\" >nul
)
if exist "%ROOT%docs\ui-modernization\RELEASE_QA_CHECKLIST.md" (
  copy /y "%ROOT%docs\ui-modernization\RELEASE_QA_CHECKLIST.md" "%DEST%\" >nul
)

echo Done. Staged distribution: "%DEST%"
echo Verify it by launching "%DEST%\LibreXpress.exe" from outside the source tree.
endlocal
