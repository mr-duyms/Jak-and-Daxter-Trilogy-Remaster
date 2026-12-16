<#
.SYNOPSIS
  Developer setup (path A) for Jak and Daxter Trilogy Remaster (OpenGOAL + UE 5.9 / 5.8).

.DESCRIPTION
  Bring-your-own-ISO. This script never downloads game data. Every step is
  resumable: a finished step writes a marker in logs\setup_state\ and is skipped
  next time (use -Force to redo all, or delete one marker to redo that step).

  Steps:
    1 prereqs   Check Windows x64, git, git-lfs, Python 3.10+, VS 2022 C++ tools
                (CMake, Ninja), NASM, Unreal Engine 5.9 (or 5.8 fallback). Nothing is installed.
    2 opengoal  git submodule update --init; apply patches\opengoal-ue-bridge.patch
                and copy patches\opengoal-ue-bridge-files\ (idempotent).
    3 iso       Ask for (or take -IsoPath) the path to YOUR OWN Jak 1 ISO.
    4 build     Build gk, goalc, extractor, decompiler (Release, Ninja, MSVC)
                in external\opengoal\out\build\Release.
    5 extract   Create gamedata\jak1\data, extract + decompile + compile the ISO
                there, then rip levels/actors/textures to GLB/PNG.
    6 uebuild   Build JakHybridUEEditor Win64 Development (required before import).
    7 import    Sanitize glTF joints + import levels/actors/water from your
                extracted ISO into the Unreal project.
    8 settings  Write setup_settings.json (gitignored) and print next steps.

  Log: logs\setup.log  (gitignored)

.EXAMPLE
  .\Setup.ps1 -IsoPath "D:\Games\MyJak1.iso"
#>
[CmdletBinding()]
param(
  [string]$IsoPath,
  [string]$IsoVersion = "ntsc_v1",
  [string]$UERoot,
  [switch]$Force,
  [switch]$ForceImport,
  [switch]$CheckOnly,
  [string[]]$Skip = @()
)

$ErrorActionPreference = "Stop"
$Repo      = $PSScriptRoot
$OG        = Join-Path $Repo "external\opengoal"
$OGBuild   = Join-Path $OG   "out\build\Release"
$OGBin     = Join-Path $OGBuild "bin"
$Patch     = Join-Path $Repo "patches\opengoal-ue-bridge.patch"
$PatchFiles= Join-Path $Repo "patches\opengoal-ue-bridge-files"
$DataRoot  = Join-Path $Repo "gamedata\jak1\data"
$LogDir    = Join-Path $Repo "logs"
$StateDir  = Join-Path $LogDir "setup_state"
$Log       = Join-Path $LogDir "setup.log"
$Settings  = Join-Path $Repo "setup_settings.json"
$UProject  = Join-Path $Repo "JakHybridUE\JakHybridUE.uproject"

New-Item -ItemType Directory -Force -Path $LogDir, $StateDir | Out-Null

function Write-Log([string]$msg, [string]$color = "Gray") {
  $line = "[{0}] {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $msg
  Add-Content -LiteralPath $Log -Value $line -Encoding UTF8
  Write-Host $msg -ForegroundColor $color
}
function Fail([string]$msg) {
  Write-Log "ERROR: $msg" "Red"
  Write-Log "Full log: $Log" "Red"
  exit 1
}
function Test-StepDone([string]$name) { (-not $Force) -and (Test-Path (Join-Path $StateDir "$name.done")) }
function Set-StepDone([string]$name) { Set-Content -LiteralPath (Join-Path $StateDir "$name.done") -Value (Get-Date -Format o) -Encoding UTF8 }
function Invoke-Step([string]$name, [string]$title, [scriptblock]$body) {
  if ($Skip -contains $name) { Write-Log "== [$name] $title : skipped (-Skip)" "DarkGray"; return }
  if (Test-StepDone $name)   { Write-Log "== [$name] $title : already done" "DarkGray"; return }
  Write-Log "== [$name] $title" "Cyan"
  & $body
  Set-StepDone $name
  Write-Log "   [$name] done" "Green"
}
function Invoke-Logged([string]$exe, [string[]]$argv, [string]$cwd = $Repo) {
  Write-Log "   > $exe $($argv -join ' ')" "DarkGray"
  Push-Location $cwd
  try {
    & $exe @argv 2>&1 | ForEach-Object { Add-Content -LiteralPath $Log -Value "     $_" -Encoding UTF8; Write-Host "     $_" -ForegroundColor DarkGray }
    if ($LASTEXITCODE -ne 0) { Fail "'$exe' exited with code $LASTEXITCODE" }
  } finally { Pop-Location }
}

# ---------- tool discovery ----------
function Find-VS {
  $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
  if (-not (Test-Path $vswhere)) { return $null }
  $p = & $vswhere -latest -products * -version "[17.0,18.0)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
  if ($p) { return ($p | Select-Object -First 1).Trim() } else { return $null }
}
function Find-Nasm {
  $c = Get-Command nasm.exe -ErrorAction SilentlyContinue
  if ($c) { return $c.Source }
  foreach ($p in @("$env:LOCALAPPDATA\bin\NASM\nasm.exe", "$env:ProgramFiles\NASM\nasm.exe")) { if (Test-Path $p) { return $p } }
  return $null
}
$script:DetectedUEVersion = $null
function Find-UE {
  if ($UERoot -and (Test-Path (Join-Path $UERoot "Engine\Binaries\Win64\UnrealEditor.exe"))) {
    $script:DetectedUEVersion = if ($UERoot -match "5\.9") { "5.9" } elseif ($UERoot -match "5\.8") { "5.8" } else { "custom" }
    return $UERoot
  }
  if ($env:UE_ROOT -and (Test-Path (Join-Path $env:UE_ROOT "Engine\Binaries\Win64\UnrealEditor.exe"))) {
    $script:DetectedUEVersion = if ($env:UE_ROOT -match "5\.9") { "5.9" } elseif ($env:UE_ROOT -match "5\.8") { "5.8" } else { "custom" }
    return $env:UE_ROOT
  }
  foreach ($ver in @("5.9", "5.8")) {
    try {
      $r = Get-ItemProperty -Path "HKLM:\SOFTWARE\EpicGames\Unreal Engine\$ver" -Name InstalledDirectory -ErrorAction Stop
      if ($r.InstalledDirectory -and (Test-Path (Join-Path $r.InstalledDirectory "Engine\Binaries\Win64\UnrealEditor.exe"))) {
        $script:DetectedUEVersion = $ver
        return $r.InstalledDirectory
      }
    } catch {}
    $dat = Join-Path $env:ProgramData "Epic\UnrealEngineLauncher\LauncherInstalled.dat"
    if (Test-Path $dat) {
      try {
        $j = Get-Content -LiteralPath $dat -Raw | ConvertFrom-Json
        $hit = $j.InstallationList | Where-Object { $_.AppName -eq "UE_$ver" } | Select-Object -First 1
        if ($hit -and (Test-Path (Join-Path $hit.InstallLocation "Engine\Binaries\Win64\UnrealEditor.exe"))) {
          $script:DetectedUEVersion = $ver
          return $hit.InstallLocation
        }
      } catch {}
    }
    foreach ($def in @(
      (Join-Path $env:USERPROFILE "Epic Games\UE_$ver"),
      (Join-Path $env:ProgramFiles "Epic Games\UE_$ver")
    )) {
      if (Test-Path (Join-Path $def "Engine\Binaries\Win64\UnrealEditor.exe")) {
        $script:DetectedUEVersion = $ver
        return $def
      }
    }
  }
  return $null
}

$VS = Find-VS; $Nasm = Find-Nasm; $UE = Find-UE
Write-Log "Setup started in $Repo" "White"

# ---------- 1. prerequisites ----------
Invoke-Step "prereqs" "Check prerequisites" {
  $missing = @()
  if (-not [Environment]::Is64BitOperatingSystem -or $env:OS -ne "Windows_NT") { $missing += "Windows 10/11 64-bit is required." }
  if (-not (Get-Command git -ErrorAction SilentlyContinue)) { $missing += "Git: https://git-scm.com/download/win" }
  else {
    & git lfs version *> $null
    if ($LASTEXITCODE -ne 0) { $missing += "Git LFS: https://git-lfs.com (then run 'git lfs install')" }
  }
  $py = Get-Command python -ErrorAction SilentlyContinue
  if (-not $py) { $missing += "Python 3.10+: https://www.python.org/downloads/windows/" }
  else {
    $v = & python -c "import sys;print('%d.%d'%sys.version_info[:2])" 2>$null
    if (-not $v -or [version]$v -lt [version]"3.10") { $missing += "Python 3.10+ (found '$v'): https://www.python.org/downloads/windows/" }
  }
  if (-not $VS) { $missing += "Visual Studio 2022 Build Tools with 'Desktop development with C++' (MSVC v143, CMake, Ninja): https://visualstudio.microsoft.com/downloads/ (free)" }
  else {
    $cm = Join-Path $VS "Common7\IDE\CommonExtensions\Microsoft\CMake"
    if (-not (Test-Path (Join-Path $cm "CMake\bin\cmake.exe"))) { $missing += "CMake component of VS 2022 Build Tools ('C++ CMake tools for Windows')" }
    if (-not (Test-Path (Join-Path $cm "Ninja\ninja.exe")))     { $missing += "Ninja (installed with 'C++ CMake tools for Windows')" }
  }
  if (-not $Nasm) { $missing += "NASM: https://www.nasm.us (put nasm.exe on PATH or in %LOCALAPPDATA%\bin\NASM)" }
  if (-not $UE)   { $missing += "Unreal Engine 5.9 (or 5.8) via the Epic Games Launcher (free): https://www.unrealengine.com  (or set UE_ROOT / pass -UERoot)" }
  if ($missing.Count) {
    Write-Log "Missing prerequisites (nothing was installed):" "Yellow"
    $missing | ForEach-Object { Write-Log "  - $_" "Yellow" }
    Fail "Install the items above, then run Setup again."
  }
  $ueLabel = if ($script:DetectedUEVersion -eq "5.8") { "UE 5.8 (fallback; UE 5.9 not installed yet)" } elseif ($script:DetectedUEVersion) { "UE $($script:DetectedUEVersion)" } else { "UE" }
  Write-Log "   VS: $VS"; Write-Log "   NASM: $Nasm"; Write-Log "   ${ueLabel}: $UE"
}
if ($CheckOnly) { Write-Log "CheckOnly: stopping after prerequisites." "White"; exit 0 }

# ---------- 2. OpenGOAL submodule + patch ----------
Invoke-Step "opengoal" "Fetch pinned OpenGOAL and apply the UE bridge patch" {
  Invoke-Logged "git" @("submodule", "update", "--init", "--recursive")
  & git -C $OG apply --reverse --check $Patch *> $null
  if ($LASTEXITCODE -eq 0) {
    Write-Log "   patch already applied"
  } else {
    & git -C $OG apply --check $Patch *> $null
    if ($LASTEXITCODE -ne 0) { Fail "patches\opengoal-ue-bridge.patch does not apply to external\opengoal. Is the submodule at the pinned commit? (git submodule status)" }
    Invoke-Logged "git" @("-C", $OG, "apply", $Patch)
  }
  Get-ChildItem -LiteralPath $PatchFiles -Recurse -File | ForEach-Object {
    $rel = $_.FullName.Substring($PatchFiles.Length).TrimStart('\')
    $dst = Join-Path $OG $rel
    New-Item -ItemType Directory -Force -Path (Split-Path $dst) | Out-Null
    Copy-Item -LiteralPath $_.FullName -Destination $dst -Force
    Write-Log "   copied $rel"
  }
}

# ---------- 3. ISO ----------
$saved = $null
if (Test-Path $Settings) { try { $saved = Get-Content -LiteralPath $Settings -Raw | ConvertFrom-Json } catch {} }
if (-not $IsoPath -and $saved -and $saved.iso_path) { $IsoPath = $saved.iso_path }
if (($Skip -notcontains "extract") -and -not (Test-StepDone "extract")) {
  if (-not $IsoPath) { $IsoPath = Read-Host "Path to YOUR OWN Jak and Daxter: The Precursor Legacy ISO" }
  $IsoPath = $IsoPath.Trim('"')
  if (-not (Test-Path -LiteralPath $IsoPath -PathType Leaf)) { Fail "ISO not found: $IsoPath" }
  Write-Log "ISO: $IsoPath"
}

# ---------- 4. build OpenGOAL ----------
function Invoke-VsCmd([string]$cmdline, [string]$cwd) {
  $vcvars = Join-Path $VS "VC\Auxiliary\Build\vcvars64.bat"
  $cm = Join-Path $VS "Common7\IDE\CommonExtensions\Microsoft\CMake"
  $full = "call `"$vcvars`" >nul && set `"PATH=$(Split-Path $Nasm);$cm\CMake\bin;$cm\Ninja;%PATH%`" && cd /d `"$cwd`" && $cmdline"
  Invoke-Logged "cmd.exe" @("/d", "/s", "/c", "`"$full`"") $cwd
}
Invoke-Step "build" "Build OpenGOAL (gk, goalc, extractor, decompiler)" {
  if (-not $VS -or -not $Nasm) { Fail "VS 2022 Build Tools / NASM not found (run the prereqs step)." }
  if (-not (Test-Path (Join-Path $OGBuild "build.ninja"))) {
    Invoke-VsCmd "cmake -B out\build\Release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl -DCMAKE_ASM_NASM_COMPILER=`"$Nasm`" -DINSTALL_GTEST=OFF" $OG
  }
  Invoke-VsCmd "cmake --build out\build\Release --target gk goalc extractor decompiler" $OG
}

# ---------- 5. extract / decompile / compile / rip ----------
Invoke-Step "extract" "Extract, decompile and compile your ISO into gamedata\jak1\data" {
  $extractor = Join-Path $OGBin "extractor.exe"
  $decomp    = Join-Path $OGBin "decompiler.exe"
  if (-not (Test-Path $extractor)) { Fail "extractor.exe not found in $OGBin (run the build step)." }
  # The extractor expects an OpenGOAL 'data' folder layout (like the official launcher's).
  # Copy the source folders it needs from the submodule. STAGE 2: verify this list end to end.
  New-Item -ItemType Directory -Force -Path $DataRoot | Out-Null
  foreach ($d in @("decompiler\config", "goal_src", "game\assets", "game\graphics\opengl_renderer\shaders", "custom_assets")) {
    $src = Join-Path $OG $d
    if (Test-Path $src) {
      & robocopy.exe $src (Join-Path $DataRoot $d) /E /NFL /NDL /NJH /NJS /NP | Out-Null
      if ($LASTEXITCODE -ge 8) { Fail "robocopy failed copying $d (code $LASTEXITCODE)" }
      Write-Log "   staged $d"
    }
  }
  Invoke-Logged $extractor @($IsoPath, "--proj-path", $DataRoot, "-g", "jak1", "-e", "-d", "-c")
  if (Test-Path $decomp) {
    $cfg = Join-Path $DataRoot "decompiler\config\jak1\jak1_config.jsonc"
    Invoke-Logged $decomp @($cfg, (Join-Path $DataRoot "iso_data"), (Join-Path $DataRoot "decompiler_out"),
      "--version", $IsoVersion, "--config-override",
      '{"decompile_code": false, "levels_extract": true, "rip_levels": true, "save_texture_pngs": true}') $DataRoot
  }
}

# ---------- 6. build UE editor target (before Python import) ----------
Invoke-Step "uebuild" "Build JakHybridUEEditor (Win64 Development)" {
  if (-not $UE) { Fail "Unreal Engine 5.9/5.8 not found." }
  $bat = Join-Path $UE "Engine\Build\BatchFiles\Build.bat"
  Invoke-Logged $bat @("JakHybridUEEditor", "Win64", "Development", "-Project=`"$UProject`"", "-WaitMutex", "-NoHotReloadFromIDE")
}

# ---------- 7. UE import pipeline ----------
Invoke-Step "import" "Import levels/actors from your extracted ISO into the Unreal project" {
  if (-not $UE) { Fail "Unreal Engine 5.9/5.8 not found." }
  $cmdExe = Join-Path $UE "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
  $impScript = Join-Path $Repo "tools\import_from_opengoal.py"
  $waterScript = Join-Path $Repo "tools\rebuild_water_single_layer.py"
  $remasterScript = Join-Path $Repo "tools\import_remaster_assets.py"
  $sanScript = Join-Path $Repo "tools\sanitize_gltf_joints.py"
  $levelsDir = Join-Path $DataRoot "decompiler_out\jak1\levels"
  if ((Test-Path $sanScript) -and (Test-Path $levelsDir)) {
    & python -c "import numpy" *> $null
    if ($LASTEXITCODE -eq 0) {
      Invoke-Logged "python" @($sanScript, "--dir", $levelsDir)
    } else {
      Write-Log "   [warn] Python 'numpy' not installed; skipping glTF joint sanitize (optional: pip install numpy)" "Yellow"
    }
  }
  if (Test-Path $impScript) {
    Invoke-Logged $cmdExe @($UProject, "/Engine/Maps/Entry", "-run=pythonscript", "-script=`"$impScript`"", "-unattended", "-nop4", "-nosplash")
  }
  if (Test-Path $waterScript) {
    Invoke-Logged $cmdExe @($UProject, "/Engine/Maps/Entry", "-run=pythonscript", "-script=`"$waterScript`"", "-unattended", "-nop4", "-nosplash")
  }
  if (Test-Path $remasterScript) {
    Invoke-Logged $cmdExe @($UProject, "/Engine/Maps/Entry", "-run=pythonscript", "-script=`"$remasterScript`"", "-unattended", "-nop4", "-nosplash")
  }
}

# ---------- 8. settings ----------
$obj = [ordered]@{
  schema_version = 1
  written        = (Get-Date -Format o)
  repo_root      = $Repo
  ue_root        = $UE
  iso_path       = $IsoPath
  iso_version    = $IsoVersion
  jak1_data_root = $DataRoot
  opengoal_bin   = $OGBin
}
$obj | ConvertTo-Json | Set-Content -LiteralPath $Settings -Encoding UTF8
Write-Log "Wrote $Settings" "Green"
Write-Log "Setup finished. Run Play.cmd to launch in UE $DetectedUEVersion!" "Green"
Write-Log "Optional Jak menu font (Ottselesque): download from https://chriskirknielsen.com/fonts/ottselesque/ into CustomOverrides\Fonts\" "Cyan"
