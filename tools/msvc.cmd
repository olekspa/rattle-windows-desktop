@echo off
rem Configure the current cmd.exe process. Accept an existing x64 developer prompt.
if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" (
    where cl.exe >nul 2>&1 && exit /b 0
)
set "RWD_VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%RWD_VSWHERE%" goto missing
set "RWD_VS="
for /f "usebackq tokens=*" %%I in (`"%RWD_VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "RWD_VS=%%I"
if not defined RWD_VS goto missing
call "%RWD_VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
exit /b 0
:missing
echo Install Visual Studio 2022 or later with Desktop development with C++ and a Windows SDK, or use an x64 Native Tools prompt. 1>&2
exit /b 1
