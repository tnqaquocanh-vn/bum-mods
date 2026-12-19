@echo off
rem Builds dxgi.dll (the loader) into .\build
setlocal
cd /d "%~dp0"
if not defined VCINSTALLDIR call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul || exit /b 1
if not exist build mkdir build
rc /nologo /fo build\loader.res loader.rc || exit /b 1
cl /nologo /std:c++20 /O2 /W4 /MT /EHsc /LD /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /Fobuild\ loader.cpp control.cpp build\loader.res /Fe:build\dxgi.dll /link /IMPLIB:build\dxgi.lib user32.lib || exit /b 1
