@echo off
rem Machine-local QR-1 qualification recipe; no downloads or dependency rebuilds.
rem Usage: quality_build_qr1.bat SOURCE BUILD
if "%~2"=="" exit /b 2
set "SRC=%~1"
set "BUILD=%~2"
set "PATH=C:\Windows\system32;C:\Windows;C:\Windows\System32\Wbem"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
set "CMAKE=C:\Users\Ketan\AppData\Local\MacroVix\tools\python-3.13.16-x64\Lib\site-packages\cmake\data\bin\cmake.exe"
"%CMAKE%" -S "%SRC%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="C:/Users/Ketan/AppData/Local/MacroVix/tools/python-3.13.16-x64/Scripts/ninja.exe" -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/msvc2022_64" -DPDFFIX_MUPDF_ROOT=C:/src/mupdf -DPDFFIX_MUPDF_LIB_DIR=D:/ketan/github/pdffix_export_deps/phase8_4b_mupdf_final_libs -DPDFFIX_LIBTIFF_ROOT=D:/ketan/github/pdffix_export_deps/phase8_4b_libtiff/install -DPDFFIX_LIBTIFF_SOURCE_ROOT=D:/ketan/github/pdffix_export_deps/phase8_4b_libtiff/src/tiff-4.7.2 -DPDFFIX_USE_LCMS2=OFF -DPDFFIX_BUILD_APP=ON -DPDFFIX_BUILD_TESTS=ON "-DCMAKE_JOB_POOLS=compile_pool=4;link_pool=1" -DCMAKE_JOB_POOL_COMPILE=compile_pool -DCMAKE_JOB_POOL_LINK=link_pool
if errorlevel 1 exit /b 1
"%CMAKE%" --build "%BUILD%" --parallel 4
exit /b %errorlevel%
