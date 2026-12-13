@echo off
rem Удаляет рабочие каталоги примера: work\ и out\.
setlocal
call "%~dp0_env.bat" %1
if errorlevel 1 goto :fail
if exist "%WORK%" rmdir /s /q "%WORK%"
if exist "%OUT%" rmdir /s /q "%OUT%"
echo Удалены: work\ и out\
goto :done

:fail
echo.
echo Очистка не удалась.
call "%~dp0_pause.bat"
exit /b 1

:done
call "%~dp0_pause.bat"
exit /b 0
