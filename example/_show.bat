@echo off
rem Показ UTF-8 лога без разрезания многобайтовых символов.
powershell -NoProfile -ExecutionPolicy Bypass -Command "[Console]::OutputEncoding=[Text.Encoding]::UTF8; Get-Content -LiteralPath '%~1' -Encoding UTF8"
