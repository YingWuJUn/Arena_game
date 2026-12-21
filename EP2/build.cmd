@echo off
setlocal
cd /d "%~dp0"
if defined VSCMD_VER goto build
set "FINDER=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%FINDER%" goto missing
for /f "usebackq tokens=*" %%i in (`"%FINDER%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS goto missing
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
:build
if not exist runs mkdir runs
cl /nologo /std:c++20 /O2 /EHsc /utf-8 /W4 /Fo:runs\arena.obj /Fe:runs\arena_cli.exe arena\main.cpp
exit /b %errorlevel%
:missing
echo Install the Visual Studio C++ Build Tools or run from an x64 Developer Command Prompt.
exit /b 1
