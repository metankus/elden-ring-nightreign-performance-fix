@echo off
setlocal
rem Builds build\NightreignCoreSpread.dll (x64) with Visual Studio 2022 Build Tools.
set VCVARS="C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
cd /d "%~dp0"
if not exist build mkdir build
call %VCVARS% >nul || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /Fobuild\ src\main.cpp /LD /Febuild\NightreignCoreSpread.dll /link user32.lib || exit /b 1
exit /b 0
