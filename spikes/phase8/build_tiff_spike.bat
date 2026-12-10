@echo off
setlocal
set "DEPS=D:\ketan\github\pdffix_export_deps"
set "MUPDF=C:\src\mupdf"
set "PATH=C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSI=%%i"
call "%VSI%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist "%DEPS%\spikes_out" mkdir "%DEPS%\spikes_out"
cl /nologo /O2 /MD /EHsc /std:c++17 /utf-8 /DNOMINMAX /I"%DEPS%\libtiff\install\include" "%~dp0phase8_tiff_spike.cpp" /Fo"%DEPS%\spikes_out\\" /Fe"%DEPS%\spikes_out\phase8_tiff_spike.exe" ^
  /link "%DEPS%\libtiff\install\lib\tiff.lib" "%MUPDF%\platform\win32\x64\Release\libthirdparty.lib" user32.lib
