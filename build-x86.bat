@echo off
setlocal
cd /d "%~dp0"

set SOURCES=src\main.cpp src\commands.cpp src\project.cpp src\lp.cpp src\io.cpp src\util.cpp src\sha256.cpp
set VCVARS=

if exist "C:\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" set VCVARS=C:\BuildTools\VC\Auxiliary\Build\vcvarsall.bat
if not "%VCVARS%"=="" goto have_vcvars

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_vcvars
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR goto no_vcvars
set "VCVARS=%VSDIR%\VC\Auxiliary\Build\vcvarsall.bat"
if not exist "%VCVARS%" goto no_vcvars

:have_vcvars
echo [superx] x86 build via "%VCVARS%"
call "%VCVARS%" x86 >nul
if errorlevel 1 goto failed
if not exist bin mkdir bin
rc /nologo /fo bin\superx-x86.res assets\superx.rc
if errorlevel 1 goto failed
cl /nologo /std:c++17 /utf-8 /O2 /MT /EHsc /GS- /Gy /Fo:bin\\ /D_CRT_SECURE_NO_WARNINGS /Fe:bin\superx-x86.exe %SOURCES% bin\superx-x86.res /link /OPT:REF /OPT:ICF /LARGEADDRESSAWARE shell32.lib
if errorlevel 1 goto failed
del /q bin\*.obj >nul 2>nul
del /q bin\*.res >nul 2>nul
echo [superx] done: bin\superx-x86.exe
exit /b 0

:no_vcvars
echo [superx] Visual Studio build tools not found (vcvarsall.bat).
exit /b 1

:failed
echo [superx] x86 build failed.
exit /b 1
