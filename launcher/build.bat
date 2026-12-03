@echo off
rem Builds Earthworm Jim HD's launcher (TRG Launcher 3.0) with Visual Studio's compiler.
rem   build.bat [Release|Debug] [build folder]
setlocal
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=Release
set OUT=%~2
if "%OUT%"=="" set "OUT=%~dp0build"
where cl >nul 2>nul
if not errorlevel 1 goto build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR goto novs
rem vcvars runs vswhere by name, so put its folder on PATH first.
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
:build
cmake -S "%~dp0." -B "%OUT%" -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG% || exit /b 1
cmake --build "%OUT%" || exit /b 1
echo Built: %OUT%\earthworm_jim_hd.exe
exit /b 0
:novs
echo Visual Studio with the C++ tools was not found.
exit /b 1
