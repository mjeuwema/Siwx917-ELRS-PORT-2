@echo off
rem Host test for the hardware GCM path in src\mlrs_ota\mlrs_aes_gcm.cpp
rem (MSVC, VS 2019 Build Tools). /RTCs catches writes past stack buffers.
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /W3 /EHsc /Od /RTCs /DMLRS_HAVE_SI91X_GCM /Istubs %* gcm_hw_test.cpp /Fe:gcm_hw_test.exe > build.txt 2>&1 || (type build.txt & exit /b 1)
"%~dp0gcm_hw_test.exe"
