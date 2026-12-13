@echo off
rem Полный прогон примера: все шаги подряд.
rem   run-all.bat            — x64
rem   run-all.bat x86        — x86-сборка
rem   run-all.bat help       — краткая справка
setlocal
if /i "%~1"=="help" goto :usage
if /i "%~1"=="/?" goto :usage

call "%~dp0_env.bat" %1
if errorlevel 1 goto :fail

set "SUPERX_BATCH=1"

echo ============================================================
set "A=%~1"
if "%A%"=="" set "A=x64"
echo  superx: полный цикл на примере, архитектура: %A%
echo ============================================================

call "%~dp000-info.bat" %1
if errorlevel 1 goto :fail
call "%~dp001-unpack.bat" %1
if errorlevel 1 goto :fail
call "%~dp002-repack-clean.bat" %1
if errorlevel 1 goto :fail
call "%~dp003-edit.bat" %1
if errorlevel 1 goto :fail
call "%~dp004-repack-edited.bat" %1
if errorlevel 1 goto :fail
call "%~dp005-sparse.bat" %1
if errorlevel 1 goto :fail

set "SUPERX_BATCH="
echo.
echo ============================================================
echo  ГОТОВО. Отчёты в example\out\:
echo ============================================================
dir /b "%OUT%"
goto :done

:usage
echo.
echo  Пример superx: полный цикл разборки и сборки super.
echo.
echo    run-all.bat          запустить весь цикл на x64
echo    run-all.bat x86      то же на x86-сборке
echo    clean.bat            удалить work\ и out\
echo.
echo  Шаги по отдельности:
echo    00-info.bat           информация об original\super.img -^> out\01-original.info.txt
echo    01-unpack.bat         распаковка в work\
echo    02-repack-clean.bat   пересборка без изменений + побайтовая сверка
echo    03-edit.bat           ручная правка: подмена образов разделов
echo    04-repack-edited.bat  пересборка с layout auto и ростом группы
echo    05-sparse.bat         sparse-сборка и сверка с raw
echo.
goto :done

:fail
set "SUPERX_BATCH="
echo.
echo ПРЕРВАНО: шаг завершился с ошибкой.
call "%~dp0_pause.bat"
exit /b 1

:done
call "%~dp0_pause.bat"
exit /b 0
