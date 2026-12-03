@echo off
rem Builds the game. Usage: build.bat [ewj-relwithdebinfo|ewj-release] [--fresh]
rem Uses Visual Studio's environment, CMake, Ninja and LLVM, or the LLVM in
rem ..\tools\llvm when one is there (the SDK wants Clang 20 or newer).
setlocal EnableDelayedExpansion
set PRESET=%1
if "%PRESET%"=="" set PRESET=ewj-relwithdebinfo
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set VSPATH=%%i
rem vcvars runs vswhere by name, so put its folder on PATH first.
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not defined INCLUDE (echo Visual Studio environment failed to load. & exit /b 1)
set "LLVM=%VSPATH%\VC\Tools\Llvm\x64\bin"
if exist "%~dp0..\tools\llvm\bin\clang.exe" set "LLVM=%~dp0..\tools\llvm\bin"
set "PATH=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%LLVM%;%PATH%"
cd /d "%~dp0"
cmake --preset %PRESET% %2 || exit /b 1
cmake --build --preset %PRESET% || exit /b 1
