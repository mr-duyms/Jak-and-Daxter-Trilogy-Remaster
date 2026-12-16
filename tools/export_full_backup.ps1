<#
.SYNOPSIS
  Creates File Set A: a clean, playable private backup of Jak and Daxter Trilogy Remaster (JakAndDaxterTrilogyRemaster)
  (~21 GB) without regenerable build intermediates or raw decompiler dumps.

.DESCRIPTION
  Copies the playable UE project + Content + compiled OpenGOAL binaries +
  code/scripts/docs to -Destination, excluding ~35 GB of regenerable caches
  (opengoal/decompiler_out, RawAssets, Intermediate, Saved, DDC, logs, Water).
  Never uploads anywhere; keep this backup strictly private (contains
  converted game Content/).

.EXAMPLE
  .\tools\export_full_backup.ps1 -DryRun
  .\tools\export_full_backup.ps1 -Destination "D:\Backups\JakAndDaxterTrilogyRemaster_FullPlayable"
#>
[CmdletBinding()]
param(
  [string]$Destination,
  [switch]$DryRun
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path

if (-not $DryRun -and -not $Destination) {
  Write-Error "Specify -Destination <path> or pass -DryRun to preview what will be backed up."
  exit 1
}

$IncludeDirs = @(
  "JakHybridUE\Content",
  "JakHybridUE\Config",
  "JakHybridUE\Source",
  "JakHybridUE\Binaries",
  "JakHybridUE\Plugins\JakBridge\Source",
  "JakHybridUE\Plugins\JakBridge\Resources",
  "JakHybridUE\Plugins\JakBridge\Binaries",
  "opengoal\out\build\Release\bin",
  "opengoal_config",
  "Shared",
  "CustomOverrides",
  "patches",
  "tools",
  "docs"
)

$IncludeRootFiles = @(
  "JakHybridUE\JakHybridUE.uproject",
  "JakHybridUE\Plugins\JakBridge\JakBridge.uplugin",
  "Play.cmd",
  "Play_Jak1_UE5.cmd",
  "Play_Jak2_UE5.cmd",
  "Play_Jak3_UE5.cmd",
  "Play_JakTrilogy_UE5.cmd",
  "Play_JakTrilogy_DevMode.cmd",
  "Run_Sandover_Hybrid.cmd",
  "Setup.cmd",
  "Setup.ps1",
  "version.json",
  "README.md",
  "PROJECT_BIBLE.md",
  "LICENSE",
  "CONTRIBUTING.md",
  "CONTRIBUTOR_AGREEMENT.md",
  "jak-remake-contributor-agreement.docx"
)

$ExcludeSubdirs = @("Intermediate", "Saved", "DerivedDataCache", "__pycache__", "decompiler_out", "RawAssets", "log")
$ExcludeFileExts = @("*.pdb", "*.log", "*.tmp", "verify_*.png")

Write-Host "Source repo: $RepoRoot" -ForegroundColor Cyan
if ($DryRun) {
  Write-Host "DRY RUN: measuring File Set A (Playable Private Backup)..." -ForegroundColor Yellow
} else {
  Write-Host "Exporting File Set A to: $Destination" -ForegroundColor Cyan
  New-Item -ItemType Directory -Force -Path $Destination | Out-Null
}

[int64]$totalBytes = 0
[int]$totalFiles = 0

foreach ($relDir in $IncludeDirs) {
  $src = Join-Path $RepoRoot $relDir
  if (-not (Test-Path -LiteralPath $src)) {
    Write-Host "  [skip missing] $relDir" -ForegroundColor DarkGray
    continue
  }
  if ($DryRun) {
    $files = Get-ChildItem -LiteralPath $src -Recurse -File -ErrorAction SilentlyContinue | Where-Object {
      $full = $_.FullName
      $skip = $false
      foreach ($ex in $ExcludeSubdirs) {
        if ($full -match ("\\$([regex]::Escape($ex))(\\|$ )")) { $skip = $true; break }
      }
      if (-not $skip -and ($_.Extension -in ".log", ".tmp")) { $skip = $true }
      -not $skip
    }
    $bytes = ($files | Measure-Object -Property Length -Sum).Sum
    if (-not $bytes) { $bytes = 0 }
    $totalBytes += $bytes
    $totalFiles += $files.Count
    Write-Host ("  {0,-48} {1,7:N2} GB ({2} files)" -f $relDir, ($bytes / 1GB), $files.Count)
  } else {
    $dst = Join-Path $Destination $relDir
    New-Item -ItemType Directory -Force -Path $dst | Out-Null
    $rcArgs = @($src, $dst, "/E", "/NFL", "/NDL", "/NJH", "/NJS", "/NP", "/XD") + $ExcludeSubdirs + @("/XF") + $ExcludeFileExts
    & robocopy.exe @rcArgs | Out-Null
    if ($LASTEXITCODE -ge 8) {
      Write-Error "robocopy failed for $relDir (exit $LASTEXITCODE)"
      exit 1
    }
    Write-Host "  [copied] $relDir" -ForegroundColor Green
  }
}

foreach ($relFile in $IncludeRootFiles) {
  $src = Join-Path $RepoRoot $relFile
  if (-not (Test-Path -LiteralPath $src)) { continue }
  $item = Get-Item -LiteralPath $src
  if ($DryRun) {
    $totalBytes += $item.Length
    $totalFiles += 1
  } else {
    $dst = Join-Path $Destination $relFile
    New-Item -ItemType Directory -Force -Path (Split-Path $dst) | Out-Null
    Copy-Item -LiteralPath $src -Destination $dst -Force
  }
}

if ($DryRun) {
  Write-Host ("`nEstimated File Set A size: {0:N2} GB across {1} files" -f ($totalBytes / 1GB), $totalFiles) -ForegroundColor Green
  Write-Host "Excluded regenerable/non-essential dirs: opengoal/decompiler_out, RawAssets, Intermediate, Saved, DerivedDataCache, logs, Water" -ForegroundColor DarkGray
} else {
  Write-Host "`nBackup complete at $Destination. Keep this private (contains converted game Content/)." -ForegroundColor Green
}
