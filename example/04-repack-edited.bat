@echo off
rem Шаг 5: пересборка после правки.
rem   --layout auto    : разделы раскладываются заново, раз product_a вырос
rem   --save-project   : новая раскладка сохраняется в проект
rem   группа tight_a  : лимит поднимается автоматически под новый размер
setlocal
call "%~dp0_env.bat" %1
if errorlevel 1 goto :fail
if not exist "%PROJECT%" (
  echo [ОШИБКА] нет проекта "%PROJECT%" — сначала 01-unpack.bat
  goto :fail
)

echo.
echo [5/6] Пересборка после правки, layout auto
"%SUPERX%" make "%PROJECT%" -o "%OUT%\super.edited.img" --layout auto --save-project --force > "%OUT%\06-make-edited.log"
if errorlevel 1 (
  echo [ОШИБКА] сборка не удалась
  call "%~dp0_show.bat" "%OUT%\06-make-edited.log"
  goto :fail
)
call "%~dp0_show.bat" "%OUT%\06-make-edited.log"

"%SUPERX%" refresh "%PROJECT%" > "%OUT%\07-refresh.log"
"%SUPERX%" dump "%OUT%\super.edited.img" > "%OUT%\08-edited.info.txt"
"%SUPERX%" verify "%OUT%\super.edited.img" --project "%PROJECT%" > "%OUT%\09-edited-vs-project.txt"
if errorlevel 1 (
  echo [ОШИБКА] образ не совпадает с проектом
  call "%~dp0_show.bat" "%OUT%\09-edited-vs-project.txt"
  goto :fail
)
call "%~dp0_show.bat" "%OUT%\09-edited-vs-project.txt"

"%SUPERX%" verify "%OUT%\super.edited.img" --against "%ORIGINAL%" > "%OUT%\10-edited-vs-original.txt"
echo.
echo Отличия от оригинала, как и ожидалось после правки:
call "%~dp0_show.bat" "%OUT%\10-edited-vs-original.txt"
goto :done

:fail
echo.
echo Шаг 5 завершился с ошибкой.
call "%~dp0_pause.bat"
exit /b 1

:done
call "%~dp0_pause.bat"
exit /b 0
