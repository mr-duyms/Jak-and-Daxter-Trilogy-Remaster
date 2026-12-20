@echo off
setlocal
for %%I in ("%~dp0..\..\..") do set "REPO=%%~fI"
if not defined UE_ROOT if exist "%REPO%\setup_settings.json" (
  for /f "usebackq delims=" %%U in (`powershell.exe -NoProfile -Command "try { (Get-Content -LiteralPath '%REPO%\setup_settings.json' -Raw | ConvertFrom-Json).ue_root } catch {}"`) do set "UE_ROOT=%%U"
)
if not defined UE_ROOT if exist "%USERPROFILE%\Epic Games\UE_5.9\Engine\Binaries\Win64\UnrealEditor.exe" set "UE_ROOT=%USERPROFILE%\Epic Games\UE_5.9"
if not defined UE_ROOT if exist "%ProgramFiles%\Epic Games\UE_5.9\Engine\Binaries\Win64\UnrealEditor.exe" set "UE_ROOT=%ProgramFiles%\Epic Games\UE_5.9"
if not defined UE_ROOT set "UE_ROOT=%ProgramFiles%\Epic Games\UE_5.8"
set "UE_EXE=%UE_ROOT%\Engine\Binaries\Win64\UnrealEditor.exe"
if not exist "%UE_EXE%" (
  echo [ERROR] UnrealEditor.exe not found at "%UE_EXE%". Set UE_ROOT or run Setup.cmd first.
  pause
  exit /b 1
)
echo Applying reimagined Jak textures from 04_Put_Reimagined_Textures_Here...
"%UE_EXE%" "%REPO%\JakHybridUE\JakHybridUE.uproject" /Engine/Maps/Entry -ExecCmds="py %REPO%\tools\apply_jak_reimagined_textures.py" -nop4 -nosplash
if errorlevel 1 (
  echo [ERROR] Texture import failed. Check Saved/Logs/JakHybridUE.log
  pause
  exit /b 1
)
echo Done! Upgraded OG Jak textures updated in Unreal Engine.
pause
