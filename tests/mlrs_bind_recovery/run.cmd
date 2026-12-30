@echo off
setlocal
cd /d "%~dp0"
node generate.js || exit /b 1
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
for %%R in (0 1) do (
    cl /nologo /EHsc /std:c++17 /Zp1 /DMLRS_OTA_IS_TX=%%R /DSIW917_ELRS_RADIO_LR2021=1 bind_test.cpp /Fe:bind_test.exe || exit /b 1
    bind_test.exe || exit /b 1
)
exit /b 0
