@echo off
rem Шаг 6: sparse — собрать сжатый образ, распаковать его и сверить с raw.
setlocal
call "%~dp0_env.bat" %1
if errorlevel 1 goto :fail
if not exist "%OUT%\super.edited.img" (
  echo [ОШИБКА] нет "%OUT%\super.edited.img" — сначала 04-repack-edited.bat
  goto :fail
)

echo.
echo [6/6] Sparse: сборка, распаковка, сверка
"%SUPERX%" make "%PROJECT%" -o "%OUT%\super.sparse.img" --sparse --force > "%OUT%\11-make-sparse.log"
if errorlevel 1 (
  echo [ОШИБКА] sparse-сборка не удалась
  call "%~dp0_show.bat" "%OUT%\11-make-sparse.log"
  goto :fail
)
call "%~dp0_show.bat" "%OUT%\11-make-sparse.log"

"%SUPERX%" dump "%OUT%\super.sparse.img" > "%OUT%\12-sparse.info.txt"
if exist "%OUT%\sparse-unpack" rmdir /s /q "%OUT%\sparse-unpack"
"%SUPERX%" unpack "%OUT%\super.sparse.img" -o "%OUT%\sparse-unpack" --force > "%OUT%\13-sparse-unpack.log"
if errorlevel 1 (
  echo [ОШИБКА] распаковка sparse не удалась
  call "%~dp0_show.bat" "%OUT%\13-sparse-unpack.log"
  goto :fail
)
"%SUPERX%" verify "%OUT%\super.sparse.img" --against "%OUT%\super.edited.img" > "%OUT%\14-sparse-vs-edited.txt"
if errorlevel 1 (
  echo [ОШИБКА] sparse-образ не совпадает с raw
  call "%~dp0_show.bat" "%OUT%\14-sparse-vs-edited.txt"
  goto :fail
)
call "%~dp0_show.bat" "%OUT%\14-sparse-vs-edited.txt"
goto :done

:fail
echo.
echo Шаг 6 завершился с ошибкой.
call "%~dp0_pause.bat"
exit /b 1

:done
call "%~dp0_pause.bat"
exit /b 0
