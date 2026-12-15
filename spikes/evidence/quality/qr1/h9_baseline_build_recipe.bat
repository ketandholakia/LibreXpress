@echo off
set "PATH=C:\Windows\system32;C:\Windows;C:\Windows\System32\Wbem"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /EHsc /std:c++17 /MD /O2 /DNOMINMAX /DPDFFIX_HAVE_MUPDF=1 /DPDFFIX_HAVE_LIBTIFF=1 /DPDFFIX_HAVE_LCMS2=0 /D_CRT_SECURE_NO_WARNINGS ^
 /I"D:\ketan\github\pdffix_objectedit\core" /I"D:\ketan\github\pdffix_objectedit\core\tests" /I"C:\src\mupdf\include" /I"D:\ketan\github\pdffix_export_deps\phase8_4b_libtiff\install\include" ^
 "D:\ketan\github\pdffix_quality\spikes\quality\qr1_baseline_cache_probe.cpp" ^
 /Fo:"C:\Users\Ketan\AppData\Local\Temp\opencode\qr1_baseline_cache_probe.obj" /Fe:"C:\Users\Ketan\AppData\Local\Temp\opencode\qr1_baseline_cache_probe.exe" ^
 /link "D:\ketan\github\pdffix_objectedit_deps\oe1\pdffix_core.lib" ^
 /LIBPATH:"D:\ketan\github\pdffix_export_deps\phase8_4b_mupdf_final_libs" libmupdf.lib libharfbuzz.lib libtesseract.lib libmubarcode.lib libextract.lib libpkcs7.lib libthirdparty.lib libresources.lib libleptonica.lib libzxing.lib ^
 "D:\ketan\github\pdffix_export_deps\phase8_4b_libtiff\install\lib\tiff.lib" kernel32.lib user32.lib gdi32.lib winspool.lib shell32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib
if errorlevel 1 exit /b 1
"C:\Users\Ketan\AppData\Local\Temp\opencode\qr1_baseline_cache_probe.exe"
exit /b %errorlevel%
