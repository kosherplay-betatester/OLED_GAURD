@echo off
rem Builds dist\OLEDGuardSetup.exe from bin\OLEDGuard.exe with Inno Setup 6.
setlocal
cd /d "%~dp0"

if not exist bin\OLEDGuard.exe call build.bat
if not exist bin\OLEDGuard.exe exit /b 1

set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%LocalAppData%\Programs\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" goto :noinno

"%ISCC%" /Qp installer\OLEDGuard.iss
if errorlevel 1 exit /b 1

echo.
echo Built dist\OLEDGuardSetup.exe
exit /b 0

:noinno
echo Inno Setup 6 was not found. Install it from https://jrsoftware.org/isdl.php and run this again.
exit /b 1
