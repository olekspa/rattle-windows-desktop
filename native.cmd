@echo off
setlocal
call "%~dp0tools\msvc.cmd" || exit /b 1
cl /nologo /c /std:c++17 /EHsc /permissive- /utf-8 /O2 /GS /W4 /WX /MT src\media.cpp /Fobuild\media.obj || exit /b 1
cl /nologo /std:c17 /utf-8 /O2 /GS /W4 /WX /LD /MT src\host.c src\directory.c src\actions.c src\catalog.c src\apps.c src\discovery.c src\pins.c src\folders.c src\bars.c src\launch.c /Fobuild\ /Febuild\desktop_host.dll build\media.obj /link windowsapp.lib /IMPLIB:build\desktop_host.lib user32.lib gdi32.lib dwmapi.lib shell32.lib ole32.lib uuid.lib comctl32.lib uxtheme.lib
