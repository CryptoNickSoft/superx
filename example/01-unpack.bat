@echo off
rem Шаг 2: распаковка оригинального super.img в work\.
setlocal
call "%~dp0_env.bat" %1
if errorlevel 1 goto :fail
if not exist "%ORIGINAL%" (
  echo [ОШИБКА] нет "%ORIGINAL%"
  goto :fail
)

echo.
echo [2/6] Распаковка -^> work\ и work\partitions\
if exist "%WORK%" rmdir /s /q "%WORK%"
"%SUPERX%" unpack "%ORIGINAL%" -o "%WORK%" --force --hash > "%OUT%\02-unpack.log"
if errorlevel 1 (
  echo [ОШИБКА] распаковка не удалась
  call "%~dp0_show.bat" "%OUT%\02-unpack.log"
  goto :fail
)
call "%~dp0_show.bat" "%OUT%\02-unpack.log"
goto :done

:fail
echo.
echo Шаг 2 завершился с ошибкой.
call "%~dp0_pause.bat"
exit /b 1

:done
call "%~dp0_pause.bat"
exit /b 0
