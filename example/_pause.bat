@echo off
rem Пауза в конце, чтобы окно не закрывалось при запуске двойным щелчком.
rem Подавляется: SUPERX_NOPAUSE=1 (автотесты), SUPERX_BATCH=1 (вызов из run-all), аргумент nopause.
if defined SUPERX_NOPAUSE exit /b 0
if defined SUPERX_BATCH exit /b 0
if /i "%~1"=="nopause" exit /b 0
echo.
echo Нажмите любую клавишу, чтобы закрыть окно...
pause >nul
exit /b 0
