@echo off
rem Opens the Jak launcher menu (trilogy lobby) in UE 5.9 (or UE 5.8 fallback). No user-specific paths.
rem UE location: %UE_ROOT%, else ue_root from setup_settings.json, else UE_5.9, else UE_5.8.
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
  echo Set UE_ROOT to your UE_5.9 or UE_5.8 folder, or run Setup.cmd first.
  pause
  exit /b 1
)
title Jak and Daxter Trilogy Remaster (UE 5.9 + OpenGOAL)
echo Opening the Jak and Daxter Trilogy Remaster launcher menu.
powershell.exe -NoProfile -Command "$ErrorActionPreference='SilentlyContinue'; try { $lv='0.0.0'; if (Test-Path -LiteralPath '%REPO%version.json') { $lv=(Get-Content -LiteralPath '%REPO%version.json' -Raw | ConvertFrom-Json).version }; $resp=Invoke-WebRequest -Uri 'https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/latest.json' -UseBasicParsing -TimeoutSec 3; $r=(($resp.Content).TrimStart([char]0xFEFF).Trim() | ConvertFrom-Json); if ($r.version -and $r.version -ne $lv) { Write-Host ''; Write-Host ('  [UPDATE AVAILABLE] v' + $r.version + ' is out! (installed: v' + $lv + ')') -ForegroundColor Yellow; if ($r.changed_zips) { Write-Host ('  Changed playtester zip(s): ' + ($r.changed_zips -join ', ')) -ForegroundColor Cyan }; if ($r.hotfix_zip_url) { $sz = if ($r.hotfix_size_mb) { ' (~' + $r.hotfix_size_mb + ' MB)' } else { '' }; Write-Host ('  Quick update: double-click Update.cmd' + $sz + ' — no full reinstall!') -ForegroundColor Green }; Write-Host '  Changelog & update guide: https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/#updates' -ForegroundColor Yellow; Write-Host '' } elseif ($r.version) { Write-Host ('Up to date (v' + $lv + ').') -ForegroundColor DarkGray } } catch {}"
"%UE_EXE%" "%UPROJECT%" /Game/Maps/L_JakTrilogy_Launcher -game -windowed -ResX=1920 -ResY=1080 %*
