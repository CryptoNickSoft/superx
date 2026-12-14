@echo off
rem Шаг 1: информация об оригинальном super.img в файл.
setlocal
call "%~dp0_env.bat" %1
if errorlevel 1 goto :fail
if not exist "%ORIGINAL%" (
  echo [ОШИБКА] нет "%ORIGINAL%"
  goto :fail
)

echo.
echo [1/6] Информация об оригинале -^> out\01-original.info.txt
"%SUPERX%" dump "%ORIGINAL%" > "%OUT%\01-original.info.txt"
if errorlevel 1 (
  echo [ОШИБКА] dump не удался
  goto :fail
)
call "%~dp0_show.bat" "%OUT%\01-original.info.txt"
goto :done

:fail
echo.
echo Шаг 1 завершился с ошибкой.
call "%~dp0_pause.bat"
exit /b 1

:done
call "%~dp0_pause.bat"
exit /b 0
