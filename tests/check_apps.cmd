@echo off
setlocal
call "%~dp0..\tools\msvc.cmd" || exit /b 1
cl /nologo /std:c17 /utf-8 /O2 /GS /W4 /WX /MT tests\check_apps.c src\apps.c /Fobuild\ /Febuild\check_apps.exe /link shell32.lib ole32.lib uuid.lib
