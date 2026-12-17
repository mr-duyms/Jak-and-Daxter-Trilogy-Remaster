@echo off
rem One-click small code & binary hotfix updater for Jak and Daxter Trilogy Remaster.
setlocal
cd /d "%~dp0"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Update.ps1" %*
set "RC=%ERRORLEVEL%"
echo.
if not "%RC%"=="0" echo Update stopped with errors.
pause
exit /b %RC%
