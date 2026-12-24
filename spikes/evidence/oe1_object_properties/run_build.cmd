@echo off
setlocal
set "PATH=C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
set "SCRIPTS=C:\Users\Ketan\AppData\Local\MacroVix\tools\python-3.13.16-x64\Scripts"
set "PATH=C:\Users\Ketan\AppData\Local\MacroVix\tools\python-3.13.16-x64;%PATH%"
if "%~1"=="" (set "SRC=D:\ketan\github\pdffix_objectedit") else (set "SRC=%~1")
if "%~2"=="" (set "BUILD=D:\ketan\github\pdffix_objectedit_deps\oe1") else (set "BUILD=%~2")
"%SCRIPTS%\cmake.exe" -S "%SRC%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="%SCRIPTS%\ninja.exe" -DCMAKE_PREFIX_PATH="C:\Qt\6.8.3\msvc2022_64" -DPDFFIX_MUPDF_ROOT="C:\src\mupdf" -DPDFFIX_MUPDF_LIB_DIR="D:\ketan\github\pdffix_export_deps\phase8_4b_mupdf_final_libs" "-DPDFFIX_MUPDF_LIB_NAMES=libmupdf;libharfbuzz;libtesseract;libmubarcode;libextract;libpkcs7;libthirdparty;libresources;libleptonica;libzxing" -DPDFFIX_LIBTIFF_ROOT="D:\ketan\github\pdffix_export_deps\phase8_4b_libtiff\install" -DPDFFIX_LIBTIFF_SOURCE_ROOT="D:\ketan\github\pdffix_export_deps\phase8_4b_libtiff\src\tiff-4.7.2"
if errorlevel 1 exit /b 1
"%SCRIPTS%\cmake.exe" --build "%BUILD%" --parallel 4
exit /b %errorlevel%
