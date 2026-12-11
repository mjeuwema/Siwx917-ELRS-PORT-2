@echo off
rem Host test for lr20xx_pa_table.h (Semtech LR20xx Tables 7-19 and 7-21).
rem MSVC, VS 2019 Build Tools.
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /EHsc /W4 /std:c++17 pa_test.cpp /Fe:pa_test.exe > build.txt 2>&1 || (type build.txt & exit /b 1)
findstr /c:"warning" build.txt
"%~dp0pa_test.exe"
