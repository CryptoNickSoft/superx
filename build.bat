@echo off
setlocal
cd /d "%~dp0"

set SOURCES=src\main.cpp src\commands.cpp src\project.cpp src\lp.cpp src\io.cpp src\util.cpp src\sha256.cpp

if not exist bin mkdir bin

set MINFLAGS=-std=c++17 -O2 -s -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-ident -static -static-libgcc -static-libstdc++ -Wl,--gc-sections
set MSVCFLAGS=/nologo /std:c++17 /utf-8 /EHsc /O2 /Gy /GS- /D_CRT_SECURE_NO_WARNINGS

where g++ >nul 2>nul
if errorlevel 1 goto try_msvc
where windres >nul 2>nul
if errorlevel 1 goto no_windres
echo [superx] building with MinGW g++ ...
windres -I . assets\superx.rc -O coff -o bin\superx.res.o
if errorlevel 1 goto failed
g++ %MINFLAGS% -o bin\superx.exe %SOURCES% bin\superx.res.o -lshell32
if errorlevel 1 goto failed
goto done

:try_msvc
where cl >nul 2>nul
if errorlevel 1 goto nocompiler
echo [superx] building with MSVC cl ...
rc /nologo /fo bin\superx.res assets\superx.rc
if errorlevel 1 goto failed
cl %MSVCFLAGS% /Fe:bin\superx.exe %SOURCES% bin\superx.res /link /OPT:REF /OPT:ICF shell32.lib
if errorlevel 1 goto failed
goto done

:no_windres
echo [superx] windres not found (needed for the icon resource).
exit /b 1

:nocompiler
echo [superx] neither g++ nor cl found. Install MinGW-w64 or Visual Studio Build Tools.
exit /b 1

:failed
echo [superx] build failed.
exit /b 1

:done
del /q bin\superx.res.o >nul 2>nul

echo [superx] done: bin\superx.exe
