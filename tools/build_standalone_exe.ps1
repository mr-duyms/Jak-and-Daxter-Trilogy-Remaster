<#
.SYNOPSIS
  Package a standalone Windows UE 5.9 game executable (JakHybridUE.exe)
  requiring NO 100 GB Unreal Editor install for playtesters.

.DESCRIPTION
  Runs RunUAT BuildCookRun for JakHybridUE (Win64 Development) and stages the
  legal OpenGOAL runtime binaries, shaders, LobbyScenes, manifests, and
  Play_Standalone.cmd alongside JakHybridUE.exe. Never bundles .iso files,
  gamedata/, or personal paths.
#>
[CmdletBinding()]
param(
  [string]$UERoot = "",
  [string]$ArchiveDir = "",
  [switch]$SkipBuild,
  [switch]$SkipStageExtras
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$UProject = Join-Path $RepoRoot "JakHybridUE\JakHybridUE.uproject"
if (-not $ArchiveDir) {
  $ArchiveDir = Join-Path $RepoRoot "logs\Standalone_Jak1"
}
if (-not $UERoot) {
  foreach ($cand in @(
    $env:UE_ROOT,
    (Join-Path $env:USERPROFILE "Epic Games\UE_5.9"),
    (Join-Path $env:ProgramFiles "Epic Games\UE_5.9")
  )) {
    if ($cand -and (Test-Path -LiteralPath (Join-Path $cand "Engine\Build\BatchFiles\RunUAT.bat") -PathType Leaf)) {
      $UERoot = $cand
      break
    }
  }
}
if (-not $UERoot) {
  throw "Could not auto-detect UE 5.9. Pass -UERoot '<path-to-UE_5.9>'."
}
$RunUAT = Join-Path $UERoot "Engine\Build\BatchFiles\RunUAT.bat"
if (-not (Test-Path -LiteralPath $RunUAT -PathType Leaf)) {
  throw "RunUAT.bat not found at '$RunUAT'."
}

if (-not $SkipBuild) {
  Write-Host "Running UE 5.9 BuildCookRun -> $ArchiveDir ..." -ForegroundColor Cyan
  $uatArgs = @(
    "BuildCookRun",
    "-project=`"$UProject`"",
    "-noP4",
    "-platform=Win64",
    "-clientconfig=Development",
    "-target=JakHybridUE",
    "-cook",
    "-build",
    "-stage",
    "-pak",
    "-iostore",
    "-archive",
    "-archivedirectory=`"$ArchiveDir`""
  )
  & $RunUAT @uatArgs
  if ($LASTEXITCODE -ne 0) {
    throw "RunUAT BuildCookRun failed with exit code $LASTEXITCODE."
  }
}

if ($SkipStageExtras) {
  Write-Host "SkipStageExtras set; done." -ForegroundColor Yellow
  exit 0
}

$OutWin = Join-Path $ArchiveDir "Windows"
if (-not (Test-Path -LiteralPath $OutWin -PathType Container)) {
  throw "Packaged output folder not found at '$OutWin'."
}

function Copy-DirClean([string]$Src, [string]$Dst, [string[]]$ExcludeExts = @()) {
  if (-not (Test-Path -LiteralPath $Src -PathType Container)) { return }
  New-Item -ItemType Directory -Force -Path $Dst | Out-Null
  Get-ChildItem -LiteralPath $Src -Recurse -File | ForEach-Object {
    if ($ExcludeExts -contains $_.Extension.ToLower()) { return }
    $rel = $_.FullName.Substring($Src.Length).TrimStart('\', '/')
    $target = Join-Path $Dst $rel
    $parent = Split-Path -Parent $target
    if (-not (Test-Path -LiteralPath $parent)) {
      New-Item -ItemType Directory -Force -Path $parent | Out-Null
    }
    Copy-Item -LiteralPath $_.FullName -Destination $target -Force
  }
}

Write-Host "Staging OpenGOAL runtime, shaders, LobbyScenes, and launchers into $OutWin ..." -ForegroundColor Cyan

# Legal OpenGOAL engine binaries + shaders (ZERO ISOs / ZERO gamedata!)
Copy-DirClean (Join-Path $RepoRoot "opengoal\out\build\Release\bin") (Join-Path $OutWin "opengoal\out\build\Release\bin") @(".pdb", ".lib", ".exp")
Copy-DirClean (Join-Path $RepoRoot "opengoal\game\graphics\opengl_renderer\shaders") (Join-Path $OutWin "opengoal\game\graphics\opengl_renderer\shaders")

# Runtime metadata JSONs & joint dumps
$boneOverrides = Join-Path $RepoRoot "tools\character_bone_overrides.json"
if (Test-Path -LiteralPath $boneOverrides -PathType Leaf) {
  $toolsDst = Join-Path $OutWin "tools"
  New-Item -ItemType Directory -Force -Path $toolsDst | Out-Null
  Copy-Item -LiteralPath $boneOverrides -Destination (Join-Path $toolsDst "character_bone_overrides.json") -Force
}
Copy-DirClean (Join-Path $RepoRoot "tools\joint_dumps") (Join-Path $OutWin "tools\joint_dumps")

$zoomerVfx = Join-Path $RepoRoot "JakHybridUE\RawAssets\ZoomerSkins\zoomer_vfx_manifest.json"
if (Test-Path -LiteralPath $zoomerVfx -PathType Leaf) {
  $zvDst = Join-Path $OutWin "JakHybridUE\RawAssets\ZoomerSkins"
  New-Item -ItemType Directory -Force -Path $zvDst | Out-Null
  Copy-Item -LiteralPath $zoomerVfx -Destination (Join-Path $zvDst "zoomer_vfx_manifest.json") -Force
}

# Instant Jak 1 lobby diorama + looping music
Copy-DirClean (Join-Path $RepoRoot "JakHybridUE\Saved\LobbyScenes\jak1") (Join-Path $OutWin "JakHybridUE\Saved\LobbyScenes\jak1")

# Root docs/scripts/version metadata
foreach ($rf in @("version.json", "Setup.cmd", "Setup.ps1", "Update.cmd", "Update.ps1", "README.md")) {
  $srcFile = Join-Path $RepoRoot $rf
  if (Test-Path -LiteralPath $srcFile -PathType Leaf) {
    Copy-Item -LiteralPath $srcFile -Destination (Join-Path $OutWin $rf) -Force
  }
}

# Empty writable directories (no personal settings / no ISO data)
New-Item -ItemType Directory -Force -Path (Join-Path $OutWin "BugReports"), (Join-Path $OutWin "opengoal_config") | Out-Null

# Double-click standalone launcher
$launcherCmd = @"
@echo off
setlocal
cd /d "%~dp0"
start "" "%~dp0JakHybridUE.exe" %*
"@
[System.IO.File]::WriteAllText((Join-Path $OutWin "Play_Standalone.cmd"), $launcherCmd, (New-Object System.Text.UTF8Encoding($false)))

Write-Host "Standalone build & extras ready at: $OutWin" -ForegroundColor Green
