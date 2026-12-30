@echo off
setlocal
if not exist build mkdir build
call "%~dp0..\..\tools\msvc.cmd" || exit /b 1
cl /nologo /std:c17 /utf-8 /O2 /GS /W4 /WX /MT src\fault_backend.c /Fobuild\ /Febuild\fault_backend.exe /link kernel32.lib
