@echo off
setlocal
cd /d "%~dp0"

set "HHC="
if exist "%ProgramFiles(x86)%\HTML Help Workshop\hhc.exe" set "HHC=%ProgramFiles(x86)%\HTML Help Workshop\hhc.exe"
if not defined HHC if exist "%ProgramFiles%\HTML Help Workshop\hhc.exe" set "HHC=%ProgramFiles%\HTML Help Workshop\hhc.exe"
if not defined HHC goto :nohhc

del /q superx.chm >nul 2>nul
if exist superx.chm goto :locked

"%HHC%" superx.hhp > hhc.log 2>&1
type hhc.log
findstr /i "Error" hhc.log >nul
if not errorlevel 1 goto :failed
if not exist superx.chm goto :failed
del /q hhc.log >nul 2>nul

if exist "%~dp0..\bin" copy /y superx.chm "%~dp0..\bin\superx.chm" >nul
echo [help] done: superx.chm
exit /b 0

:locked
echo [help] superx.chm is locked - close the help window and try again.
exit /b 1

:nohhc
echo [help] HTML Help Workshop (hhc.exe) not found.
exit /b 1

:failed
echo [help] build failed, see messages above.
exit /b 1
