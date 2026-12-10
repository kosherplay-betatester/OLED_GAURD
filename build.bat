@echo off
rem Builds bin\OLEDGuard.exe with MSVC directly (no CMake needed).
setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :novs

set "VSDIR="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR goto :novs

rem A stray quote in PATH makes vcvars64.bat fail ("... was unexpected at this time").
set "PATH=%PATH:"=%"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if errorlevel 1 goto :novs

rem A running OLED Guard keeps the exe locked, so the linker could not replace it.
if exist bin\OLEDGuard.exe bin\OLEDGuard.exe --exit

if not exist bin mkdir bin
if not exist build\obj mkdir build\obj

rc /nologo /i res /fo build\obj\OLEDGuard.res res\OLEDGuard.rc
if errorlevel 1 exit /b 1

cl /nologo /std:c++20 /O2 /GL /Gy /Gw /MT /W4 /EHsc /permissive- /utf-8 ^
   /DUNICODE /D_UNICODE /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
   /Fobuild\obj\ /Febin\OLEDGuard.exe ^
   src\*.cpp build\obj\OLEDGuard.res ^
   /link /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS ^
   /MANIFEST:EMBED /MANIFESTINPUT:res\OLEDGuard.manifest ^
   user32.lib shell32.lib advapi32.lib dwmapi.lib wtsapi32.lib powrprof.lib comdlg32.lib comctl32.lib winhttp.lib bcrypt.lib version.lib d3d11.lib d2d1.lib dwrite.lib dcomp.lib
if errorlevel 1 exit /b 1

echo.
echo Built bin\OLEDGuard.exe
exit /b 0

:novs
echo Visual Studio 2022 or the Build Tools with the "Desktop development with C++" workload was not found.
exit /b 1
