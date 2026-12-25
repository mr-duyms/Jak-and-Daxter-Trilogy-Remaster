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
  $ArchiveDir = Join-Path $RepoRoot "logs\Standalone_Modular"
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
    "-prereqs",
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

# Legal ISC-licensed OpenGOAL engine binaries + open-source extractor/compiler assets (ZERO ISOs / ZERO gamedata!)
Copy-DirClean (Join-Path $RepoRoot "opengoal\out\build\Release\bin") (Join-Path $OutWin "opengoal\out\build\Release\bin") @(".pdb", ".lib", ".exp")
foreach ($ogSub in @(
  "decompiler\config",
  "goal_src",
  "game\assets",
  "game\graphics\opengl_renderer\shaders",
  "custom_assets"
)) {
  Copy-DirClean (Join-Path $RepoRoot "opengoal\$ogSub") (Join-Path $OutWin "opengoal\$ogSub")
}

# Hard safety assertion: NEVER ship Sony/Naughty Dog game data inside the staged OpenGOAL folder
$forbiddenExts = @(".iso", ".fr3", ".dgo", ".cgo", ".str", ".mus")
$badFiles = @(Get-ChildItem -LiteralPath (Join-Path $OutWin "opengoal") -Recurse -File -ErrorAction SilentlyContinue | Where-Object {
  ($forbiddenExts -contains $_.Extension.ToLower()) -or ($_.Name -ieq "pc-settings.gc")
})
if ($badFiles.Count -gt 0) {
  $sample = ($badFiles | Select-Object -First 5 -ExpandProperty FullName) -join "; "
  throw "SAFETY ABORT: Found forbidden game-data file(s) inside staged opengoal/: $sample"
}

# Runtime metadata JSONs & joint dumps
$boneOverrides = Join-Path $RepoRoot "tools\character_bone_overrides.json"
if (Test-Path -LiteralPath $boneOverrides -PathType Leaf) {
  $toolsDst = Join-Path $OutWin "tools"
  New-Item -ItemType Directory -Force -Path $toolsDst | Out-Null
  Copy-Item -LiteralPath $boneOverrides -Destination (Join-Path $toolsDst "character_bone_overrides.json") -Force
}
Copy-DirClean (Join-Path $RepoRoot "tools\joint_dumps") (Join-Path $OutWin "tools\joint_dumps")

$zvDst = Join-Path $OutWin "JakHybridUE\RawAssets\ZoomerSkins"
foreach ($zvFile in @("zoomer_vfx_manifest.json", "jak2_pilot_poses.json")) {
  $zvSrc = Join-Path $RepoRoot "JakHybridUE\RawAssets\ZoomerSkins\$zvFile"
  if (Test-Path -LiteralPath $zvSrc -PathType Leaf) {
    New-Item -ItemType Directory -Force -Path $zvDst | Out-Null
    Copy-Item -LiteralPath $zvSrc -Destination (Join-Path $zvDst $zvFile) -Force
  }
}

# Instant lobby dioramas + looping music for all 4 chapters
foreach ($gLobby in @("jak1", "jak2", "jak3", "jakx")) {
  Copy-DirClean (Join-Path $RepoRoot "JakHybridUE\Saved\LobbyScenes\$gLobby") (Join-Path $OutWin "JakHybridUE\Saved\LobbyScenes\$gLobby")
}

# Root docs/scripts/version metadata
foreach ($rf in @("version.json", "Setup.cmd", "Setup.ps1", "Update.cmd", "Update.ps1", "README.md")) {
  $srcFile = Join-Path $RepoRoot $rf
  if (Test-Path -LiteralPath $srcFile -PathType Leaf) {
    Copy-Item -LiteralPath $srcFile -Destination (Join-Path $OutWin $rf) -Force
  }
}

# Private in-game bug-report webhook config (local gitignored -> Drive standalone package ONLY)
$webhookLocal = Join-Path $RepoRoot "tools\bug_report_webhook.local.json"
if (Test-Path -LiteralPath $webhookLocal -PathType Leaf) {
  Copy-Item -LiteralPath $webhookLocal -Destination (Join-Path $OutWin "bug_report_config.json") -Force
}

# Standalone manifest used by Update.ps1 and diagnostics
$codeVer = "0.0.0"
$contentVer = "unknown"
$verJsonPath = Join-Path $RepoRoot "version.json"
if (Test-Path -LiteralPath $verJsonPath -PathType Leaf) {
  try {
    $vj = Get-Content -LiteralPath $verJsonPath -Raw | ConvertFrom-Json
    if ($vj.version) { $codeVer = "$($vj.version)" }
    if ($vj.content_version) { $contentVer = "$($vj.content_version)" }
  } catch {}
}
$manifest = [ordered]@{
  standalone      = $true
  modular         = $true
  chapters        = @("jak1", "jak2", "jak3", "jakx")
  code_version    = $codeVer
  content_version = $contentVer
  built_utc       = (Get-Date).ToUniversalTime().ToString("o")
}
$manifestJson = ($manifest | ConvertTo-Json -Depth 4) + "`n"
[System.IO.File]::WriteAllText((Join-Path $OutWin "standalone_manifest.json"), $manifestJson, (New-Object System.Text.UTF8Encoding($false)))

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

# Post-package assertion: verify chapter packs contain their required lobby .umap files
$UnrealPak = Join-Path $UERoot "Engine\Binaries\Win64\UnrealPak.exe"
$PaksOut = Join-Path $OutWin "JakHybridUE\Content\Paks"
if ((Test-Path -LiteralPath $UnrealPak -PathType Leaf) -and (Test-Path -LiteralPath $PaksOut -PathType Container)) {
  $chapterMapChecks = [ordered]@{
    "pakchunk2-Windows.utoc" = "L_ctyport.umap"
    "pakchunk3-Windows.utoc" = "L_wascitya.umap"
    "pakchunk4-Windows.utoc" = "L_menu2.umap"
  }
  foreach ($utocName in $chapterMapChecks.Keys) {
    $utocPath = Join-Path $PaksOut $utocName
    if (Test-Path -LiteralPath $utocPath -PathType Leaf) {
      $reqMap = $chapterMapChecks[$utocName]
      $mapHits = @(& $UnrealPak $utocPath -List 2>&1 | Select-String -Pattern ([regex]::Escape($reqMap)))
      if ($mapHits.Count -eq 0) {
        throw "PACKAGE ABORT: $utocName is missing required chapter lobby map '$reqMap'! Check JakHybridUE/Config/DefaultGame.ini MapsToCook."
      }
      Write-Host "  Verified $utocName contains $reqMap" -ForegroundColor Green
    }
  }
}

Write-Host "Standalone build & extras ready at: $OutWin" -ForegroundColor Green
