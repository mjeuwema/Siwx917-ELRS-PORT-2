@echo off
rem Host test for src\siw917_radio_timing.h (TX_DONE gate, SYNC de-duplication).
rem Builds with MSVC (VS 2019 Build Tools path below).
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /EHsc /W3 /std:c++17 timing_test.cpp /Fe:timing_test.exe > build.txt 2>&1 || (type build.txt & exit /b 1)
"%~dp0timing_test.exe"
