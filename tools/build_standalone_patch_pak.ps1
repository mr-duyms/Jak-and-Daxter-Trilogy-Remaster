<#
.SYNOPSIS
  Build a small UE 5.9 IoStore delta patch-pak zip (*_P.pak/.ucas/.utoc) for
  standalone Windows playtester builds so asset updates avoid a full 7.73 GB
  re-download.

.EXAMPLE
  # 1. Snapshot baseline release manifest when shipping a full standalone build:
  .\tools\build_standalone_patch_pak.ps1 -CreateReleaseVersion "v0.1.13-alpha"

  # 2. Generate a delta patch zip against that baseline for a later update:
  .\tools\build_standalone_patch_pak.ps1 -BaseReleaseName "v0.1.13-alpha" -PatchVersion "v0.1.14-alpha"
#>
[CmdletBinding()]
param(
  [string]$CreateReleaseVersion = "",
  [string]$BaseReleaseName = "",
  [string]$PatchVersion = "",
  [string]$UERoot = "",
  [string]$OutZip = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$UProject = Join-Path $RepoRoot "JakHybridUE\JakHybridUE.uproject"
$ReleasesRoot = Join-Path $RepoRoot "JakHybridUE\Releases"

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

if ($CreateReleaseVersion) {
  $ArchiveDir = Join-Path $RepoRoot "logs\Standalone_Baseline_$CreateReleaseVersion"
  Write-Host "Creating baseline release manifest '$CreateReleaseVersion' under $ReleasesRoot ..." -ForegroundColor Cyan
  $uatArgs = @(
    "BuildCookRun",
    "-project=`"$UProject`"",
    "-noP4",
    "-platform=Win64",
    "-clientconfig=Development",
    "-target=JakHybridUE",
    "-cook",
    "-stage",
    "-pak",
    "-iostore",
    "-archive",
    "-archivedirectory=`"$ArchiveDir`"",
    "-createreleaseversion=$CreateReleaseVersion"
  )
  & $RunUAT @uatArgs
  if ($LASTEXITCODE -ne 0) {
    throw "RunUAT baseline creation failed with exit code $LASTEXITCODE."
  }
  Write-Host "Baseline release '$CreateReleaseVersion' recorded." -ForegroundColor Green
  exit 0
}

if (-not $BaseReleaseName -or -not $PatchVersion) {
  throw "Provide either -CreateReleaseVersion '<tag>' OR both -BaseReleaseName '<base>' and -PatchVersion '<ver>'."
}

$CleanPatch = $PatchVersion.TrimStart("v")
$PatchArchive = Join-Path $RepoRoot "logs\Standalone_Patch_$CleanPatch"
if (-not $OutZip) {
  $OutZip = Join-Path $RepoRoot "logs\Jak1_Standalone_Patch_v$CleanPatch.zip"
}

Write-Host "Generating IoStore patch pak against baseline '$BaseReleaseName' ..." -ForegroundColor Cyan
$uatArgs = @(
  "BuildCookRun",
  "-project=`"$UProject`"",
  "-noP4",
  "-platform=Win64",
  "-clientconfig=Development",
  "-target=JakHybridUE",
  "-cook",
  "-stage",
  "-pak",
  "-iostore",
  "-generatepatch",
  "-basedonreleaseversion=$BaseReleaseName",
  "-archive",
  "-archivedirectory=`"$PatchArchive`""
)
& $RunUAT @uatArgs
if ($LASTEXITCODE -ne 0) {
  throw "RunUAT patch generation failed with exit code $LASTEXITCODE."
}

$PaksDir = Join-Path $PatchArchive "Windows\JakHybridUE\Content\Paks"
if (-not (Test-Path -LiteralPath $PaksDir -PathType Container)) {
  throw "Expected patch Paks dir not found: $PaksDir"
}
$PatchFiles = @(Get-ChildItem -LiteralPath $PaksDir -File | Where-Object { $_.Name -match "_P\.(pak|ucas|utoc)$" })
if ($PatchFiles.Count -eq 0) {
  throw "No *_P.{pak,ucas,utoc} patch files generated in $PaksDir"
}

$StageDir = Join-Path $RepoRoot "logs\_patch_stage_$CleanPatch"
if (Test-Path -LiteralPath $StageDir) { Remove-Item -LiteralPath $StageDir -Recurse -Force }
$StagePaks = Join-Path $StageDir "JakHybridUE\Content\Paks"
New-Item -ItemType Directory -Force -Path $StagePaks | Out-Null
foreach ($pf in $PatchFiles) {
  Copy-Item -LiteralPath $pf.FullName -Destination (Join-Path $StagePaks $pf.Name) -Force
}

$manifest = [ordered]@{
  standalone      = $true
  chapters        = @("jak1")
  code_version    = $CleanPatch
  content_version = $CleanPatch
  base_release    = $BaseReleaseName
  built_utc       = (Get-Date).ToUniversalTime().ToString("o")
}
$manifestJson = ($manifest | ConvertTo-Json -Depth 4) + "`n"
[System.IO.File]::WriteAllText((Join-Path $StageDir "standalone_manifest.json"), $manifestJson, (New-Object System.Text.UTF8Encoding($false)))

if (Test-Path -LiteralPath $OutZip) { Remove-Item -LiteralPath $OutZip -Force }
Compress-Archive -Path (Join-Path $StageDir "*") -DestinationPath $OutZip -CompressionLevel Optimal
Remove-Item -LiteralPath $StageDir -Recurse -Force

$szMb = [math]::Round((Get-Item -LiteralPath $OutZip).Length / 1MB, 2)
Write-Host "Created delta patch zip: $OutZip ($szMb MB, $($PatchFiles.Count) patch file(s))" -ForegroundColor Green
