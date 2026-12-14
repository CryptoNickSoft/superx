@echo off
rem Шаг 3: пересборка БЕЗ изменений (layout exact) и побайтовая сверка с оригиналом.
setlocal
call "%~dp0_env.bat" %1
if errorlevel 1 goto :fail
if not exist "%PROJECT%" (
  echo [ОШИБКА] нет проекта "%PROJECT%" — сначала 01-unpack.bat
  goto :fail
)

echo.
echo [3/6] Пересборка без изменений, layout exact
"%SUPERX%" make "%PROJECT%" -o "%OUT%\super.clean.img" --force > "%OUT%\03-make-clean.log"
if errorlevel 1 (
  echo [ОШИБКА] сборка не удалась
  call "%~dp0_show.bat" "%OUT%\03-make-clean.log"
  goto :fail
)
call "%~dp0_show.bat" "%OUT%\03-make-clean.log"

"%SUPERX%" dump "%OUT%\super.clean.img" > "%OUT%\04-clean.info.txt"
"%SUPERX%" verify "%OUT%\super.clean.img" --against "%ORIGINAL%" > "%OUT%\05-clean-vs-original.txt"
if errorlevel 1 (
  echo [ОШИБКА] пересобранный образ отличается от оригинала
  call "%~dp0_show.bat" "%OUT%\05-clean-vs-original.txt"
  goto :fail
)
call "%~dp0_show.bat" "%OUT%\05-clean-vs-original.txt"
goto :done

:fail
echo.
echo Шаг 3 завершился с ошибкой.
call "%~dp0_pause.bat"
exit /b 1

:done
call "%~dp0_pause.bat"
exit /b 0
