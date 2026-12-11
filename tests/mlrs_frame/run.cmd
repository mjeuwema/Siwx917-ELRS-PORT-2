@echo off
rem Host test for the mLRS downlink frame layout. Extracts the code under test
rem from src\mlrs_ota\mlrs_ota.cpp. MSVC, VS 2019 Build Tools.
setlocal
cd /d "%~dp0"
python -I extract.py ..\..\src\mlrs_ota\mlrs_ota.cpp frame_extract.h || exit /b 1
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /EHsc /W3 /std:c++17 frame_test.cpp /Fe:frame_test.exe > build.txt 2>&1 || (type build.txt & exit /b 1)
"%~dp0frame_test.exe"
