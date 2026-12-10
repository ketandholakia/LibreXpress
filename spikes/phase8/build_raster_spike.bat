@echo off
rem Builds the Phase 8.0 raster spike inside the existing build tree (needs the normal build first, then libtiff via build_libtiff.bat).
setlocal
set "PYS=C:\Users\Ketan\AppData\Local\MacroVix\tools\python-3.13.16-x64\Scripts"
set "PATH=C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSI=%%i"
call "%VSI%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "ROOT=%~dp0..\.."
"%PYS%\cmake.exe" -S "%ROOT%" -B "%ROOT%\build" -DPDFFIX_PHASE8_LIBTIFF_ROOT=D:/ketan/github/pdffix_export_deps/libtiff/install > "%TEMP%\p8_cfg.log" 2>&1 || (type "%TEMP%\p8_cfg.log" & exit /b 1)
"%PYS%\cmake.exe" --build "%ROOT%\build" --target phase8_raster_spike -j 2
