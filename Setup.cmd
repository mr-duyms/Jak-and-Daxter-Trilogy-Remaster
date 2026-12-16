@echo off
rem Developer setup for the Jak & Daxter OpenGOAL + UE 5.9 / 5.8 hybrid. See Setup.ps1 / README.md.
rem Passes any arguments through, e.g.  Setup.cmd -IsoPath "D:\Games\MyJak1.iso"
setlocal
cd /d "%~dp0"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Setup.ps1" %*
set "RC=%ERRORLEVEL%"
echo.
if not "%RC%"=="0" echo Setup stopped with errors. See logs\setup.log
pause
exit /b %RC%
