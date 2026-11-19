@echo off
rem Host test for src\mlrs_key_store.c built for the key-wrap lock
rem (WiSeConnect 4.x). MSVC, VS 2019 Build Tools. /RTCs reports writes past
rem local buffers. run.cmd is the same test for the PUF lock (3.x).
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /W3 /TC /RTCs /DMLRS_HAVE_SI91X_WRAP /DMLRS_HAVE_SI91X_GCM /DMLRS_HAVE_SI91X_TRNG /Istubs_wrap key_store_wrap_test.c ..\..\src\mlrs_key_store.c /Fe:key_store_wrap_test.exe > build.txt 2>&1 || (type build.txt & exit /b 1)
"%~dp0key_store_wrap_test.exe"
