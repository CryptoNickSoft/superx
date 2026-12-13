@echo off
rem Общие настройки примера. Вызывать: call "%~dp0_env.bat" [x64^|x86]
chcp 65001 >nul
if not defined SUPERX_TITLE title superx
set "SUPERX_TITLE=1"
set "HERE=%~dp0"
set "ARCH=x64"
if /i "%~1"=="x86" set "ARCH=x86"
if /i "%SUPERX_ARCH%"=="x86" set "ARCH=x86"
set "SUPERX=%HERE%bin\superx.exe"
if /i "%ARCH%"=="x86" set "SUPERX=%HERE%bin\superx-x86.exe"
if not exist "%SUPERX%" (
  if /i "%ARCH%"=="x86" ( set "SUPERX=%HERE%..\bin\superx-x86.exe" ) else ( set "SUPERX=%HERE%..\bin\superx.exe" )
)
set "ORIGINAL=%HERE%original\super.img"
set "WORK=%HERE%work"
set "OUT=%HERE%out"
set "PROJECT=%WORK%\super.project.txt"
if not exist "%SUPERX%" (
  echo [ОШИБКА] не найден "%SUPERX%"
  exit /b 1
)
if not exist "%OUT%" mkdir "%OUT%"
exit /b 0
