@echo off
rem Opens the Jak launcher menu (trilogy lobby) in UE 5.8. No user-specific paths.
rem UE location: %UE_ROOT%, else ue_root from setup_settings.json, else the default install folder.
setlocal
set "REPO=%~dp0"
set "UPROJECT=%REPO%JakHybridUE\JakHybridUE.uproject"
if not defined UE_ROOT if exist "%REPO%setup_settings.json" (
  for /f "usebackq delims=" %%U in (`powershell.exe -NoProfile -Command "try { (Get-Content -LiteralPath '%REPO%setup_settings.json' -Raw | ConvertFrom-Json).ue_root } catch {}"`) do set "UE_ROOT=%%U"
)
if not defined UE_ROOT set "UE_ROOT=%ProgramFiles%\Epic Games\UE_5.8"
set "UE_EXE=%UE_ROOT%\Engine\Binaries\Win64\UnrealEditor.exe"
if not exist "%UE_EXE%" (
  echo Unreal Engine 5.8 not found at "%UE_ROOT%".
  echo Set UE_ROOT to your UE_5.8 folder, or run Setup.cmd first.
  pause
  exit /b 1
)
title Jak and Daxter Hybrid - OpenGOAL + UE 5.8
echo Opening the launcher menu. Choose JAK AND DAXTER.
"%UE_EXE%" "%UPROJECT%" /Game/Maps/L_JakTrilogy_Launcher -game -windowed -ResX=1920 -ResY=1080 %*
