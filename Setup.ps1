<#
.SYNOPSIS
  Setup script for Jak and Daxter Trilogy Remaster (OpenGOAL + UE 5.9 / 5.8).

.DESCRIPTION
  Bring-your-own-ISO (or auto-links existing OpenGOAL Launcher game data).
  This script never downloads game data. Every step is resumable: a finished
  step writes a marker in logs\setup_state\ and is skipped next time (use
  -Force to redo all, or delete one marker to redo that step).

  When a prebuilt playtester bundle is detected (prebuilt gk.exe + UE Content +
  JakBridge DLL) and -ForceFullBuild is not set, Setup.ps1 automatically runs
  in Prebuilt Playtester Mode — skipping Git/VS/NASM/Python & C++ rebuilds,
  auto-linking existing OpenGOAL Launcher extracted data (or extracting your
  ISO if extractor.exe is available), and writing setup_settings.json.

  Full Build Steps:
    1 prereqs   Check Windows x64, git, Python 3.10+, VS 2022+ C++ tools
                (CMake, Ninja), NASM, Unreal Engine 5.9 (or 5.8 fallback).
    2 opengoal  git submodule update --init; apply patches\opengoal-ue-bridge.patch
                and copy patches\opengoal-ue-bridge-files\ (idempotent).
    3 iso       Ask for (or take -IsoPath) the path to YOUR OWN Jak ISO.
    4 build     Build gk, goalc, extractor, decompiler (Release, Ninja, MSVC)
                in external\opengoal\out\build\Release.
    5 extract   Create gamedata\<game>\data, extract + decompile + compile the ISO
                there, then rip levels/actors/textures to GLB/PNG (Jak 1).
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
  [ValidateSet("", "jak1", "jak2", "jak3", "jakx")]
  [string]$Game = "",
  [string]$IsoVersion = "ntsc_v1",
  [string]$UERoot,
  [switch]$Force,
  [switch]$ForceImport,
  [switch]$ForceFullBuild,
  [switch]$CheckOnly,
  [string[]]$Skip = @()
)

$ErrorActionPreference = "Stop"
$Repo       = $PSScriptRoot
$OG         = Join-Path $Repo "external\opengoal"
$OGBuild    = Join-Path $OG   "out\build\Release"
$OGBin      = Join-Path $OGBuild "bin"
$Patch      = Join-Path $Repo "patches\opengoal-ue-bridge.patch"
$PatchFiles = Join-Path $Repo "patches\opengoal-ue-bridge-files"
$LogDir     = Join-Path $Repo "logs"
$StateDir   = Join-Path $LogDir "setup_state"
$Log        = Join-Path $LogDir "setup.log"
$Settings   = Join-Path $Repo "setup_settings.json"
$UProject   = Join-Path $Repo "JakHybridUE\JakHybridUE.uproject"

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
  if (($Skip -contains $name) -or ($name -like "extract_*" -and ($Skip -contains "extract"))) { Write-Log "== [$name] $title : skipped (-Skip)" "DarkGray"; return }
  if (Test-StepDone $name)   { Write-Log "== [$name] $title : already done" "DarkGray"; return }
  Write-Log "== [$name] $title" "Cyan"
  & $body
  Set-StepDone $name
  Write-Log "   [$name] done" "Green"
}
function Invoke-Logged([string]$exe, [string[]]$argv, [string]$cwd = $Repo) {
  Write-Log "   > $exe $($argv -join ' ')" "DarkGray"
  Push-Location $cwd
  $prevPref = $ErrorActionPreference
  try {
    # Windows PowerShell 5.1 converts native stderr lines into terminating ErrorRecords when ErrorActionPreference=Stop.
    $ErrorActionPreference = "Continue"
    & $exe @argv 2>&1 | ForEach-Object {
      $txt = "$_"
      Add-Content -LiteralPath $Log -Value "     $txt" -Encoding UTF8
      Write-Host "     $txt" -ForegroundColor DarkGray
    }
    if ($LASTEXITCODE -ne 0) { Fail "'$exe' exited with code $LASTEXITCODE" }
  } finally {
    $ErrorActionPreference = $prevPref
    Pop-Location
  }
}

function Test-Native([string]$exe, [string[]]$argv) {
  $prevPref = $ErrorActionPreference
  try {
    $ErrorActionPreference = "Continue"
    & $exe @argv *> $null
    return ($LASTEXITCODE -eq 0)
  } finally {
    $ErrorActionPreference = $prevPref
  }
}

# ---------- tool & data discovery ----------
function Find-VS {
  $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
  if (-not (Test-Path $vswhere)) { return $null }
  $p = & $vswhere -latest -products * -version "[17.0,)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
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

function Get-OpenGoalLauncherRoots {
  $roots = New-Object System.Collections.Generic.List[string]
  $launcherCfg = Join-Path $env:APPDATA "OpenGOAL-Launcher\settings.json"
  if (Test-Path -LiteralPath $launcherCfg) {
    try {
      $cfg = Get-Content -LiteralPath $launcherCfg -Raw | ConvertFrom-Json
      if ($cfg -and $cfg.installationDir -and (Test-Path -LiteralPath $cfg.installationDir -PathType Container)) {
        $roots.Add($cfg.installationDir.TrimEnd('\'))
      }
    } catch {}
  }
  foreach ($cand in @(
    (Join-Path $env:APPDATA "OpenGOAL-Launcher"),
    (Join-Path $env:LOCALAPPDATA "OpenGOAL-Launcher"),
    (Join-Path $env:USERPROFILE "Documents")
  )) {
    if ($cand -and (Test-Path -LiteralPath $cand -PathType Container)) {
      $norm = $cand.TrimEnd('\')
      if (-not $roots.Contains($norm)) { $roots.Add($norm) }
    }
  }
  return $roots
}

function Test-ExtractedGameData([string]$dir, [string]$gameName) {
  if (-not $dir -or -not (Test-Path -LiteralPath $dir -PathType Container)) { return $false }
  foreach ($sub in @(
    (Join-Path $dir "out\$gameName\iso"),
    (Join-Path $dir "iso_data\$gameName"),
    (Join-Path $dir "iso_data")
  )) {
    if (Test-Path -LiteralPath $sub -PathType Container) { return $true }
  }
  return $false
}

function Find-GameDataDir([string]$gameName) {
  $repoLocal = Join-Path $Repo "gamedata\$gameName\data"
  if (Test-ExtractedGameData $repoLocal $gameName) { return $repoLocal }
  foreach ($root in (Get-OpenGoalLauncherRoots)) {
    $launcherData = Join-Path $root "active\$gameName\data"
    if (Test-ExtractedGameData $launcherData $gameName) { return $launcherData }
  }
  return $null
}

function Find-PrebuiltBinary([string]$exeName) {
  foreach ($cand in @(
    (Join-Path $Repo "opengoal\out\build\Release\bin\$exeName"),
    (Join-Path $Repo "external\opengoal\out\build\Release\bin\$exeName")
  )) {
    if (Test-Path -LiteralPath $cand -PathType Leaf) { return $cand }
  }
  foreach ($root in (Get-OpenGoalLauncherRoots)) {
    $launcherExe = Join-Path $root "active\bin\$exeName"
    if (Test-Path -LiteralPath $launcherExe -PathType Leaf) { return $launcherExe }
  }
  return $null
}

function Resolve-TargetGame {
  if ($Game) { return $Game }
  if ($IsoPath) {
    $leaf = Split-Path -Leaf $IsoPath
    if ($leaf -match "jak[\s._-]*x") { return "jakx" }
    if ($leaf -match "jak[\s._-]*3") { return "jak3" }
    if ($leaf -match "jak[\s._-]*(2|ii)") { return "jak2" }
  }
  return "jak1"
}

$VS   = Find-VS
$Nasm = Find-Nasm
$UE   = Find-UE

function Repair-NestedChapterPacks([string]$RootDir, [switch]$OverwriteExisting) {
  $paksDir = Join-Path $RootDir "JakHybridUE\Content\Paks"
  if (-not (Test-Path -LiteralPath $paksDir -PathType Container)) { return 0 }
  $skipDirs = @("JakHybridUE", "Engine", "opengoal", "gamedata", "BugReports", "logs", "tools", "opengoal_config", "CustomOverrides")
  $movedCount = 0
  $topDirs = Get-ChildItem -LiteralPath $RootDir -Directory -ErrorAction SilentlyContinue | Where-Object { $skipDirs -notcontains $_.Name }
  foreach ($d in $topDirs) {
    $candidates = @($d)
    $nested = Get-ChildItem -LiteralPath $d.FullName -Directory -ErrorAction SilentlyContinue
    if ($nested) { $candidates += $nested }
    foreach ($c in $candidates) {
      $pakDirsToScan = @()
      foreach ($sub in @((Join-Path $c.FullName "JakHybridUE\Content\Paks"), (Join-Path $c.FullName "Content\Paks"), $c.FullName)) {
        if (Test-Path -LiteralPath $sub -PathType Container) { $pakDirsToScan += $sub }
      }
      foreach ($nestedPaks in $pakDirsToScan) {
        Get-ChildItem -LiteralPath $nestedPaks -File -ErrorAction SilentlyContinue | Where-Object {
          $_.Name -match "^pakchunk.*\.(pak|ucas|utoc)$"
        } | ForEach-Object {
          $dst = Join-Path $paksDir $_.Name
          if (-not (Test-Path -LiteralPath $dst -PathType Leaf) -or $OverwriteExisting) {
            Move-Item -LiteralPath $_.FullName -Destination $dst -Force
            Write-Log "   [Auto-Fix] Moved nested chapter pak into JakHybridUE\Content\Paks\: $($_.Name) (from $($c.Name))" "Green"
            $movedCount++
          }
        }
      }
      Get-ChildItem -LiteralPath $c.FullName -File -Filter "chapter_manifest_*.json" -ErrorAction SilentlyContinue | ForEach-Object {
        $dst = Join-Path $RootDir $_.Name
        if (-not (Test-Path -LiteralPath $dst -PathType Leaf) -or $OverwriteExisting) {
          Move-Item -LiteralPath $_.FullName -Destination $dst -Force
          Write-Log "   [Auto-Fix] Moved nested manifest into root: $($_.Name) (from $($c.Name))" "Green"
          $movedCount++
        }
      }
    }
  }
  return $movedCount
}

$PrebuiltGk     = @((Join-Path $Repo "opengoal\out\build\Release\bin\gk.exe"), (Join-Path $Repo "external\opengoal\out\build\Release\bin\gk.exe")) |
  Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
$StandaloneExe  = @((Join-Path $Repo "JakHybridUE.exe"), (Join-Path $Repo "JakHybridUE\Binaries\Win64\JakHybridUE.exe")) |
  Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
$PrebuiltMap    = Test-Path -LiteralPath (Join-Path $Repo "JakHybridUE\Content\Maps\L_JakTrilogy_Launcher.umap") -PathType Leaf
$PrebuiltDll    = Test-Path -LiteralPath (Join-Path $Repo "JakHybridUE\Plugins\JakBridge\Binaries\Win64\UnrealEditor-JakBridge.dll") -PathType Leaf
$StandaloneMode = (-not $ForceFullBuild) -and ($null -ne $PrebuiltGk) -and ($null -ne $StandaloneExe)
$PrebuiltMode   = ((-not $ForceFullBuild) -and ($null -ne $PrebuiltGk) -and $PrebuiltMap -and $PrebuiltDll) -or $StandaloneMode

if ($StandaloneMode) {
  $repaired = Repair-NestedChapterPacks -RootDir $Repo -OverwriteExisting:$Force
  if ($repaired -gt 0) {
    Write-Log "Repaired $repaired nested chapter-pack file(s) automatically!" "Green"
  }
}

$TargetGame = Resolve-TargetGame
$DataRoot   = Join-Path $Repo "gamedata\$TargetGame\data"

Write-Log "Setup started in $Repo" "White"
if ($StandaloneMode) {
  Write-Log "Mode: Standalone No-Editor Package (JakHybridUE.exe + bundled OpenGOAL)" "Cyan"
} elseif ($PrebuiltMode) {
  Write-Log "Mode: Prebuilt Playtester Bundle (gk.exe + UE Content + JakBridge DLL present)" "Cyan"
} else {
  Write-Log "Mode: Full Developer Build" "Cyan"
}

# ---------- 1. prerequisites ----------
Invoke-Step "prereqs" "Check prerequisites" {
  $missing = @()
  if (-not [Environment]::Is64BitOperatingSystem -or $env:OS -ne "Windows_NT") {
    $missing += "Windows 10/11 64-bit is required."
  }
  if (-not $PrebuiltMode) {
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) { $missing += "Git: https://git-scm.com/download/win" }
    $py = Get-Command python -ErrorAction SilentlyContinue
    if (-not $py) { $missing += "Python 3.10+: https://www.python.org/downloads/windows/" }
    else {
      $v = & python -c "import sys;print('%d.%d'%sys.version_info[:2])" 2>$null
      if (-not $v -or [version]$v -lt [version]"3.10") { $missing += "Python 3.10+ (found '$v'): https://www.python.org/downloads/windows/" }
    }
    if (-not $VS) { $missing += "Visual Studio 2022+ Build Tools with 'Desktop development with C++' (MSVC C++ tools, CMake, Ninja): https://visualstudio.microsoft.com/downloads/ (free)" }
    else {
      $cm = Join-Path $VS "Common7\IDE\CommonExtensions\Microsoft\CMake"
      if (-not (Test-Path (Join-Path $cm "CMake\bin\cmake.exe"))) { $missing += "CMake component of VS Build Tools ('C++ CMake tools for Windows')" }
      if (-not (Test-Path (Join-Path $cm "Ninja\ninja.exe")))     { $missing += "Ninja (installed with 'C++ CMake tools for Windows')" }
    }
    if (-not $Nasm) { $missing += "NASM: https://www.nasm.us (put nasm.exe on PATH or in %LOCALAPPDATA%\bin\NASM)" }
  }
  if (-not $StandaloneMode -and -not $UE) {
    $missing += "Unreal Engine 5.9 (or 5.8) via the Epic Games Launcher (free): https://www.unrealengine.com  (or set UE_ROOT / pass -UERoot)"
  }
  if ($missing.Count) {
    Write-Log "Missing prerequisites (nothing was installed):" "Yellow"
    $missing | ForEach-Object { Write-Log "  - $_" "Yellow" }
    Fail "Install the items above, then run Setup again."
  }
  if (-not $PrebuiltMode) {
    Write-Log "   VS: $VS"; Write-Log "   NASM: $Nasm"
  }
  if ($UE) {
    $ueLabel = if ($script:DetectedUEVersion -eq "5.8") { "UE 5.8 (fallback; UE 5.9 not installed yet)" } elseif ($script:DetectedUEVersion) { "UE $($script:DetectedUEVersion)" } else { "UE" }
    Write-Log "   ${ueLabel}: $UE"
  } elseif ($StandaloneMode) {
    Write-Log "   Unreal Editor: not required (Standalone .exe)" "Green"
  }
}

$detectedGames = [ordered]@{}
foreach ($gName in @("jak1", "jak2", "jak3", "jakx")) {
  $foundDir = Find-GameDataDir $gName
  if ($foundDir) { $detectedGames[$gName] = $foundDir }
}
if ($CheckOnly) {
  foreach ($gName in @("jak1", "jak2", "jak3", "jakx")) {
    if ($detectedGames.Contains($gName)) {
      Write-Log "   Game data [$gName]: $($detectedGames[$gName])" "Green"
    } else {
      Write-Log "   Game data [$gName]: not found yet" "DarkGray"
    }
  }
  Write-Log "CheckOnly: stopping after prerequisites." "White"
  exit 0
}

# ---------- 2. OpenGOAL submodule + patch ----------
if ($PrebuiltMode) {
  Write-Log "== [opengoal] skipped (Prebuilt Playtester Mode)" "DarkGray"
} else {
  Invoke-Step "opengoal" "Fetch pinned OpenGOAL and apply the UE bridge patch" {
    if (-not (Test-Path -LiteralPath (Join-Path $Repo ".git"))) {
      Fail "This folder is not a git clone (missing .git — likely extracted from GitHub 'Download ZIP'). Developers: run 'git clone --recursive https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster.git'. Playtesters: extract the prebuilt zips from Discord #playtest-downloads and run Update.cmd + Play.cmd."
    }
    Invoke-Logged "git" @("submodule", "update", "--init", "--recursive")
    if (Test-Native "git" @("-C", $OG, "apply", "--reverse", "--check", $Patch)) {
      Write-Log "   patch already applied"
    } else {
      if (-not (Test-Native "git" @("-C", $OG, "apply", "--check", $Patch))) { Fail "patches\opengoal-ue-bridge.patch does not apply to external\opengoal. Is the submodule at the pinned commit? (git submodule status)" }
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
}

# ---------- 3. ISO / existing game data ----------
$ExplicitIsoPassed = $PSBoundParameters.ContainsKey("IsoPath") -and (-not [string]::IsNullOrWhiteSpace($IsoPath))
$saved = $null
if (Test-Path -LiteralPath $Settings) { try { $saved = Get-Content -LiteralPath $Settings -Raw | ConvertFrom-Json } catch {} }
if (-not $IsoPath -and $saved -and $saved.iso_path) { $IsoPath = $saved.iso_path }

$ExtractStepName = "extract_$TargetGame"
if ($ExplicitIsoPassed) {
  $oldMarker = Join-Path $StateDir "$ExtractStepName.done"
  if (Test-Path -LiteralPath $oldMarker) { Remove-Item -LiteralPath $oldMarker -Force -ErrorAction SilentlyContinue }
}

$SkipPrebuiltExtract = $PrebuiltMode -and (-not $ExplicitIsoPassed) -and ($detectedGames.Count -gt 0)
if ($SkipPrebuiltExtract) {
  Write-Log "== [build] skipped (Prebuilt Playtester Mode)" "DarkGray"
  Write-Log "== [extract] Auto-detected extracted OpenGOAL data; skipping ISO extraction:" "Green"
  foreach ($k in $detectedGames.Keys) {
    Write-Log "   $k -> $($detectedGames[$k])" "Green"
  }
  Write-Log "== [uebuild] skipped (Prebuilt Playtester Mode)" "DarkGray"
  Write-Log "== [import] skipped (Prebuilt Playtester Mode)" "DarkGray"
} else {
  if (($Skip -notcontains "extract") -and ($ExplicitIsoPassed -or -not (Test-StepDone $ExtractStepName))) {
    if (-not $IsoPath) {
      if ($PrebuiltMode -and (-not (Find-PrebuiltBinary "extractor.exe"))) {
        Fail "No OpenGOAL game data was found and extractor.exe is not in this prebuilt zip. Install Jak 1 (or Jak II / Jak 3) once using the official OpenGOAL Launcher (Play.cmd auto-detects it!), or re-run Setup.ps1 -ForceFullBuild."
      }
      if ($PrebuiltMode -and [Environment]::UserInteractive) {
        try {
          Add-Type -AssemblyName System.Windows.Forms
          $dlg = New-Object System.Windows.Forms.OpenFileDialog
          $dlg.Title = "Select YOUR OWN Jak and Daxter PS2 ISO ($TargetGame)"
          $dlg.Filter = "PS2 ISO Images (*.iso)|*.iso|All Files (*.*)|*.*"
          $dlg.CheckFileExists = $true
          if ($dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) {
            $IsoPath = $dlg.FileName
          }
        } catch {}
      }
      if (-not $IsoPath) {
        $IsoPath = Read-Host "Path to YOUR OWN Jak and Daxter ISO ($TargetGame)"
      }
    }
    $IsoPath = $IsoPath.Trim('"')
    if (-not (Test-Path -LiteralPath $IsoPath -PathType Leaf)) { Fail "ISO not found: $IsoPath" }
    $TargetGame = Resolve-TargetGame
    $ExtractStepName = "extract_$TargetGame"
    $DataRoot   = Join-Path $Repo "gamedata\$TargetGame\data"
    Write-Log "Target game: $TargetGame | ISO: $IsoPath"
  }

  # ---------- 4. build OpenGOAL ----------
  function Invoke-VsCmd([string]$cmdline, [string]$cwd) {
    $vcvars = Join-Path $VS "VC\Auxiliary\Build\vcvars64.bat"
    $cm = Join-Path $VS "Common7\IDE\CommonExtensions\Microsoft\CMake"
    $tmpCmd = Join-Path $LogDir "_vscmd_tmp.cmd"
    $scriptLines = @(
      "@echo off",
      "call `"$vcvars`" >nul || exit /b 1",
      "set `"PATH=$(Split-Path $Nasm);$cm\CMake\bin;$cm\Ninja;%PATH%`"",
      "cd /d `"$cwd`" || exit /b 1",
      $cmdline
    )
    Set-Content -LiteralPath $tmpCmd -Value $scriptLines -Encoding ASCII
    try {
      Invoke-Logged "cmd.exe" @("/d", "/c", $tmpCmd) $cwd
    } finally {
      Remove-Item -LiteralPath $tmpCmd -Force -ErrorAction SilentlyContinue
    }
  }

  if ($PrebuiltMode) {
    Write-Log "== [build] skipped (Prebuilt Playtester Mode)" "DarkGray"
  } else {
    Invoke-Step "build" "Build OpenGOAL (gk, goalc, extractor, decompiler)" {
      if (-not $VS -or -not $Nasm) { Fail "VS Build Tools / NASM not found (run the prereqs step)." }
      if (-not (Test-Path (Join-Path $OGBuild "build.ninja"))) {
        Invoke-VsCmd "cmake -B out\build\Release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl -DCMAKE_ASM_NASM_COMPILER=`"$Nasm`" -DINSTALL_GTEST=OFF" $OG
      }
      Invoke-VsCmd "cmake --build out\build\Release --target gk goalc extractor decompiler" $OG
    }
  }

  # ---------- 5. extract / decompile / compile / rip ----------
  Invoke-Step $ExtractStepName "Extract, decompile and compile your ISO into gamedata\$TargetGame\data" {
    $extractor = if ($PrebuiltMode) { Find-PrebuiltBinary "extractor.exe" } else { Join-Path $OGBin "extractor.exe" }
    $decomp    = if ($PrebuiltMode) { Find-PrebuiltBinary "decompiler.exe" } else { Join-Path $OGBin "decompiler.exe" }
    if (-not $extractor -or -not (Test-Path -LiteralPath $extractor)) {
      Fail "extractor.exe not found. Install your game via the official OpenGOAL Launcher (Play.cmd auto-detects it!) or run Setup.ps1 -ForceFullBuild."
    }
    $ogSourceRoot = @($OG, (Join-Path $Repo "opengoal")) | Where-Object { Test-Path (Join-Path $_ "goal_src") } | Select-Object -First 1
    New-Item -ItemType Directory -Force -Path $DataRoot | Out-Null
    if ($ogSourceRoot) {
      foreach ($d in @("decompiler\config", "goal_src", "game\assets", "game\graphics\opengl_renderer\shaders", "custom_assets")) {
        $src = Join-Path $ogSourceRoot $d
        if (Test-Path $src) {
          & robocopy.exe $src (Join-Path $DataRoot $d) /E /NFL /NDL /NJH /NJS /NP | Out-Null
          if ($LASTEXITCODE -ge 8) { Fail "robocopy failed copying $d (code $LASTEXITCODE)" }
          Write-Log "   staged $d"
        }
      }
    }
    Invoke-Logged $extractor @($IsoPath, "--proj-path", $DataRoot, "-g", $TargetGame, "-e", "-d", "-c")
    if (-not $PrebuiltMode -and ($TargetGame -eq "jak1") -and $decomp -and (Test-Path -LiteralPath $decomp)) {
      $cfg = Join-Path $DataRoot "decompiler\config\jak1\jak1_config.jsonc"
      if (Test-Path -LiteralPath $cfg) {
        Invoke-Logged $decomp @($cfg, (Join-Path $DataRoot "iso_data"), (Join-Path $DataRoot "decompiler_out"),
          "--version", $IsoVersion, "--config-override",
          '{"decompile_code": false, "levels_extract": true, "rip_levels": true, "save_texture_pngs": true}') $DataRoot
      }
    }
    $detectedGames[$TargetGame] = $DataRoot
  }

  if ($PrebuiltMode) {
    Write-Log "== [uebuild] skipped (Prebuilt Playtester Mode)" "DarkGray"
    Write-Log "== [import] skipped (Prebuilt Playtester Mode)" "DarkGray"
  } else {
    # ---------- 6. build UE editor target (before Python import) ----------
    Invoke-Step "uebuild" "Build JakHybridUEEditor (Win64 Development)" {
      if (-not $UE) { Fail "Unreal Engine 5.9/5.8 not found." }
      $bat = Join-Path $UE "Engine\Build\BatchFiles\Build.bat"
      Invoke-Logged $bat @("JakHybridUEEditor", "Win64", "Development", "-Project=`"$UProject`"", "-WaitMutex", "-NoHotReloadFromIDE")
    }

    # ---------- 7. UE import pipeline ----------
    if ($ForceImport) {
      $impMarker = Join-Path $StateDir "import.done"
      if (Test-Path -LiteralPath $impMarker) { Remove-Item -LiteralPath $impMarker -Force -ErrorAction SilentlyContinue }
    }
    Invoke-Step "import" "Import levels/actors from your extracted ISO into the Unreal project" {
      if (-not $UE) { Fail "Unreal Engine 5.9/5.8 not found." }
      $cmdExe = Join-Path $UE "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
      $impScript = Join-Path $Repo "tools\import_from_opengoal.py"
      $waterScript = Join-Path $Repo "tools\rebuild_water_single_layer.py"
      $remasterScript = Join-Path $Repo "tools\import_remaster_assets.py"
      $sanScript = Join-Path $Repo "tools\sanitize_gltf_joints.py"
      $levelsDir = Join-Path $DataRoot "decompiler_out\jak1\levels"
      if ((Test-Path $sanScript) -and (Test-Path $levelsDir)) {
        if (Test-Native "python" @("-c", "import numpy")) {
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
  }
}

# ---------- 8. settings ----------
foreach ($gName in @("jak1", "jak2", "jak3", "jakx")) {
  if (-not $detectedGames.Contains($gName)) {
    $foundDir = Find-GameDataDir $gName
    if ($foundDir) { $detectedGames[$gName] = $foundDir }
    elseif ($saved -and $saved."${gName}_data_root" -and (Test-ExtractedGameData $saved."${gName}_data_root" $gName)) {
      $detectedGames[$gName] = $saved."${gName}_data_root"
    }
  }
}

$resolvedBin = if ($PrebuiltGk) { Split-Path $PrebuiltGk } else { $OGBin }
$obj = [ordered]@{
  schema_version = 1
  written        = (Get-Date -Format o)
  repo_root      = $Repo
  ue_root        = $UE
  iso_path       = $IsoPath
  iso_version    = $IsoVersion
  jak1_data_root = if ($detectedGames.Contains("jak1")) { $detectedGames["jak1"] } else { Join-Path $Repo "gamedata\jak1\data" }
  opengoal_bin   = $resolvedBin
}
if ($detectedGames.Contains("jak2")) { $obj["jak2_data_root"] = $detectedGames["jak2"] }
if ($detectedGames.Contains("jak3")) { $obj["jak3_data_root"] = $detectedGames["jak3"] }
if ($detectedGames.Contains("jakx")) { $obj["jakx_data_root"] = $detectedGames["jakx"] }

$obj | ConvertTo-Json | Set-Content -LiteralPath $Settings -Encoding UTF8
Write-Log "Wrote $Settings" "Green"
if ($StandaloneMode) {
  Write-Log "Setup finished. Run Play_Standalone.cmd (or JakHybridUE.exe)!" "Green"
} else {
  Write-Log "Setup finished. Run Play.cmd to launch in UE $($script:DetectedUEVersion)!" "Green"
}
Write-Log "Optional Jak menu font (Ottselesque): download from https://chriskirknielsen.com/fonts/ottselesque/ into CustomOverrides\Fonts\" "Cyan"
