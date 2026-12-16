@echo off
setlocal
set "REPO=c:\Users\joshd\Documents\JakAndDaxterTrilogyRemaster"
set "UE_EXE=C:\Users\joshd\Epic Games\UE_5.9\Engine\Binaries\Win64\UnrealEditor.exe"
echo Applying reimagined Jak textures from 04_Put_Reimagined_Textures_Here...
"%UE_EXE%" "%REPO%\JakHybridUE\JakHybridUE.uproject" /Engine/Maps/Entry -ExecCmds="py %REPO%\tools\apply_jak_reimagined_textures.py" -nop4 -nosplash
if errorlevel 1 (
  echo [ERROR] Texture import failed. Check Saved/Logs/JakHybridUE.log
  pause
  exit /b 1
)
echo Done! Upgraded OG Jak textures updated in Unreal Engine.
pause
