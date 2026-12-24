@echo off
rem Phase 8.0 spike: build a pinned libtiff 4.7.2 as a STATIC /MD x64 library using MuPDF's own zlib headers.
rem Deps live OUTSIDE the repo: D:\ketan\github\pdffix_export_deps (see spikes/evidence/phase8/dependency_provenance.md)
setlocal
set "DEPS=D:\ketan\github\pdffix_export_deps"
set "MUPDF=C:\src\mupdf"
set "PYS=C:\Users\Ketan\AppData\Local\MacroVix\tools\python-3.13.16-x64\Scripts"
set "PATH=C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSI=%%i"
call "%VSI%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
"%PYS%\cmake.exe" -S "%DEPS%\libtiff\tiff-4.7.2" -B "%DEPS%\libtiff\build" -G Ninja -DCMAKE_MAKE_PROGRAM="%PYS%\ninja.exe" ^
 -DCMAKE_BUILD_TYPE=Release -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL -DBUILD_SHARED_LIBS=OFF ^
 -DCMAKE_INSTALL_PREFIX="%DEPS%\libtiff\install" ^
 -Dtiff-tools=OFF -Dtiff-tests=OFF -Dtiff-contrib=OFF -Dtiff-docs=OFF -Dtiff-opengl=OFF -Dcxx=OFF ^
 -Dzlib=ON -DZLIB_INCLUDE_DIR="%MUPDF%/thirdparty/zlib" -DZLIB_LIBRARY="%MUPDF%/platform/win32/x64/Release/libthirdparty.lib" ^
 -Dlibdeflate=OFF -Djpeg=OFF -Djpeg12=OFF -Djbig=OFF -Dlerc=OFF -Dlzma=OFF -Dzstd=OFF -Dwebp=OFF -Dpixarlog=OFF -Dold-jpeg=OFF -Dlogluv=OFF -Dthunder=OFF -Dnext=OFF ^
 > "%DEPS%\libtiff\configure.log" 2>&1 || (type "%DEPS%\libtiff\configure.log" & exit /b 1)
"%PYS%\cmake.exe" --build "%DEPS%\libtiff\build" -j 2 > "%DEPS%\libtiff\build.log" 2>&1 || (type "%DEPS%\libtiff\build.log" & exit /b 1)
"%PYS%\cmake.exe" --install "%DEPS%\libtiff\build" >> "%DEPS%\libtiff\build.log" 2>&1
echo libtiff build done
