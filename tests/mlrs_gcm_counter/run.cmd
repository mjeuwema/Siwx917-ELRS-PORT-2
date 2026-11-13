@echo off
rem Host test for the mLRS 48-bit GCM counters. Extracts the code under test
rem from src\mlrs_ota and builds it with MSVC (VS 2019 Build Tools path below).
setlocal
cd /d "%~dp0"
python -I extract.py ..\..\src\mlrs_ota\mlrs_ota.cpp ..\..\src\mlrs_ota\mlrs_aes_gcm.cpp ctr_extract.h || exit /b 1
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /EHsc /W3 /std:c++17 ctr_test.cpp /Fe:ctr_test.exe > build.txt 2>&1 || (type build.txt & exit /b 1)
"%~dp0ctr_test.exe"
