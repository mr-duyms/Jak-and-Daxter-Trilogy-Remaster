@echo off
rem Launches Jak X: Combat Racing (OpenGOAL Chapter IV) in UE 5.9 directly. No user-specific paths.
setlocal
set "REPO=%~dp0"
set "UPROJECT=%REPO%JakHybridUE\JakHybridUE.uproject"
if not defined UE_ROOT if exist "%REPO%setup_settings.json" (
  for /f "usebackq delims=" %%U in (`powershell.exe -NoProfile -Command "try { (Get-Content -LiteralPath '%REPO%setup_settings.json' -Raw | ConvertFrom-Json).ue_root } catch {}"`) do set "UE_ROOT=%%U"
)
if not defined UE_ROOT if exist "%USERPROFILE%\Epic Games\UE_5.9\Engine\Binaries\Win64\UnrealEditor.exe" set "UE_ROOT=%USERPROFILE%\Epic Games\UE_5.9"
if not defined UE_ROOT if exist "%ProgramFiles%\Epic Games\UE_5.9\Engine\Binaries\Win64\UnrealEditor.exe" set "UE_ROOT=%ProgramFiles%\Epic Games\UE_5.9"
if not defined UE_ROOT set "UE_ROOT=%ProgramFiles%\Epic Games\UE_5.8"
set "UE_EXE=%UE_ROOT%\Engine\Binaries\Win64\UnrealEditor.exe"
if not exist "%UE_EXE%" (
  echo Unreal Engine 5.9/5.8 not found at "%UE_ROOT%".
  pause
  exit /b 1
)
title Jak X: Combat Racing (UE 5.9 + OpenGOAL)
"%UE_EXE%" "%UPROJECT%" /Game/JakX/Maps/L_JakXWorld_Hybrid -game -windowed -ResX=1920 -ResY=1080 -JakGame=jakx %*
