@echo off
rem Шаг 4: "ручная" правка разделов — подмена образов в work\partitions\.
rem   system_a  : тот же размер, другое содержимое
rem   product_a : вырос 128 КиБ -^> 256 КиБ (проверит рост группы и раскладки)
setlocal
call "%~dp0_env.bat" %1
if errorlevel 1 goto :fail
if not exist "%WORK%\partitions" (
  echo [ОШИБКА] нет "%WORK%\partitions" — сначала 01-unpack.bat
  goto :fail
)

echo.
echo [4/6] Ручная правка разделов
copy /y "%HERE%edit\system_a.img" "%WORK%\partitions\system_a.img" >nul
if errorlevel 1 (
  echo [ОШИБКА] не удалось заменить system_a.img
  goto :fail
)
copy /y "%HERE%edit\product_a_big.img" "%WORK%\partitions\product_a.img" >nul
if errorlevel 1 (
  echo [ОШИБКА] не удалось заменить product_a.img
  goto :fail
)
echo   system_a : заменено содержимое, размер 512 КиБ
echo   product_a: 128 КиБ -^> 256 КиБ, раздел вырос
goto :done

:fail
echo.
echo Шаг 4 завершился с ошибкой.
call "%~dp0_pause.bat"
exit /b 1

:done
call "%~dp0_pause.bat"
exit /b 0
