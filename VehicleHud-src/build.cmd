@echo off
rem Builds VehicleHud.asi (and, with "test", the two test programs) into .\build
setlocal
cd /d "%~dp0"
if not defined VCINSTALLDIR call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul || exit /b 1
if not exist build mkdir build
set FLAGS=/nologo /std:c++20 /O2 /W4 /EHsc /MT /utf-8 /DUNICODE /D_UNICODE /Fobuild\
set LIBS=gdiplus.lib user32.lib gdi32.lib ole32.lib
rc /nologo /fo build\plugin.res plugin.rc || exit /b 1
if exist plugin.cpp cl %FLAGS% /LD plugin.cpp render.cpp odo.cpp input.cpp build\plugin.res /Fe:build\VehicleHud.asi /link /IMPLIB:build\VehicleHud.lib %LIBS% || exit /b 1
if "%1"=="test" (
  cl %FLAGS% test_preview.cpp render.cpp /Fe:build\test_preview.exe /link %LIBS% || exit /b 1
  cl %FLAGS% /LD test_core.cpp /Fe:build\vise_core.dll /link /IMPLIB:build\core.lib user32.lib || exit /b 1
  cl %FLAGS% test_host.cpp /Fe:build\test_host.exe /link /IMPLIB:build\host.lib %LIBS% || exit /b 1
)
if "%1"=="setup" (
  if not exist build\icon.ico (echo run "build.cmd test", build\test_preview.exe build and "node make_icon.js build" first & exit /b 1)
  if not exist vise\xinput1_4.dll (echo run "node get_vise.js" first: it fetches the official VISE 0.7.1 & exit /b 1)
  rc /nologo /fo build\setup.res setup.rc || exit /b 1
  cl %FLAGS% setup.cpp build\setup.res /Fe:build\CaiDongHoXe.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED %LIBS% || exit /b 1
)
