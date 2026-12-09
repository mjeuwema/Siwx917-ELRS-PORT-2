@echo off
rem Host test for the LR20xx TCXO start-up sequence (lr20xx_tcxo_startup.h).
rem MSVC, VS 2019 Build Tools.
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /EHsc /W3 /std:c++17 tcxo_test.cpp /Fe:tcxo_test.exe > build.txt 2>&1 || (type build.txt & exit /b 1)
"%~dp0tcxo_test.exe"
