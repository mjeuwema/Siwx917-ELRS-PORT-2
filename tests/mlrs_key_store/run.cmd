@echo off
rem Host test for src\mlrs_key_store.c (MSVC, VS 2019 Build Tools).
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /W3 /TC /DMLRS_HAVE_SI91X_PUF /Istubs key_store_test.c ..\..\src\mlrs_key_store.c /Fe:key_store_test.exe > build.txt 2>&1 || (type build.txt & exit /b 1)
"%~dp0key_store_test.exe"
