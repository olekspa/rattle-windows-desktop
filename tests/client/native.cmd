@echo off
setlocal
if not exist build mkdir build
call "%~dp0..\..\tools\msvc.cmd" || exit /b 1
cl /nologo /std:c17 /utf-8 /O2 /GS /W4 /WX /LD /MT src\pipe_host.c /Fobuild\ /Febuild\folder_pipe.dll /link /IMPLIB:build\folder_pipe.lib kernel32.lib user32.lib
