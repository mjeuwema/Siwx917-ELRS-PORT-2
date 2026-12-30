@echo off
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
for %%P in (elrs_cpp elrs_cpp_lr2021) do (
    node generate.js %%P || exit /b 1
    cl /nologo /EHsc /std:c++17 regression.cpp /Fe:regression.exe || exit /b 1
    regression.exe || exit /b 1
)
exit /b 0
