@echo off
rem Host test for the mLRS key page's input parsing (MSVC, VS 2019 Build Tools).
setlocal
cd /d "%~dp0"
python -I extract.py ..\..\src\mlrs_key_web.c key_web_extract.h || exit /b 1
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /W3 /TC key_web_test.c /Fe:key_web_test.exe > build.txt 2>&1 || (type build.txt & exit /b 1)
"%~dp0key_web_test.exe"
