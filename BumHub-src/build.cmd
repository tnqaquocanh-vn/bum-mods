@echo off
rem Builds BumHub.asi (and, with "test", the test program) into .\build. Shares the drawing with ..\VehicleHud-src
setlocal
cd /d "%~dp0"
if not defined VCINSTALLDIR call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul || exit /b 1
if not exist build mkdir build
set V=..\VehicleHud-src
set FLAGS=/nologo /std:c++20 /O2 /W4 /EHsc /MT /utf-8 /DUNICODE /D_UNICODE /Fobuild\
set LIBS=gdiplus.lib user32.lib gdi32.lib ole32.lib
rc /nologo /fo build\plugin.res plugin.rc || exit /b 1
cl %FLAGS% /LD plugin.cpp script_menu.cpp hub_view.cpp %V%\render.cpp %V%\input.cpp build\plugin.res /Fe:build\BumHub.asi /link /IMPLIB:build\BumHub.lib %LIBS% || exit /b 1
if "%1"=="test" (
  cl %FLAGS% /LD %V%\test_core.cpp /Fe:build\vise_core.dll /link /IMPLIB:build\core.lib user32.lib || exit /b 1
  cl %FLAGS% test_hub.cpp hub_view.cpp /Fe:build\test_hub.exe /link /IMPLIB:build\host.lib %LIBS% || exit /b 1
)
