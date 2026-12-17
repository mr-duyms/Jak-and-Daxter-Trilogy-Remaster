<#
.SYNOPSIS
  One-click hotfix updater for Jak and Daxter Trilogy Remaster.

.DESCRIPTION
  Fetches https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/latest.json,
  downloads the lightweight 00_Hotfix_Code_Binaries.zip (~30 MB, zero Content/.uasset
  files) from GitHub Releases, verifies SHA-256, and overlays code/binaries/scripts
  without touching setup_settings.json, gamedata/, JakHybridUE/Content/, Saved/,
  opengoal_config/, or CustomOverrides/Fonts/.
#>
[CmdletBinding()]
param(
  [switch]$CheckOnly,
  [switch]$Force,
  [string]$HotfixUrl = ""
)

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Repo       = $PSScriptRoot
$VerPath    = Join-Path $Repo "version.json"
$LatestUrl  = "https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/latest.json"

$localVer = "0.0.0"
if (Test-Path -LiteralPath $VerPath -PathType Leaf) {
  try {
    $lv = (Get-Content -LiteralPath $VerPath -Raw | ConvertFrom-Json).version
    if ($lv) { $localVer = "$lv" }
  } catch {}
}

Write-Host "Checking for updates..." -ForegroundColor Cyan
try {
  $resp = Invoke-WebRequest -Uri $LatestUrl -UseBasicParsing -TimeoutSec 10
  $rawJson = ($resp.Content).TrimStart([char]0xFEFF).Trim()
  $remote = $rawJson | ConvertFrom-Json
} catch {
  Write-Host "ERROR: Could not reach $LatestUrl ($($_.Exception.Message))" -ForegroundColor Red
  exit 1
}

if (-not $remote -or -not $remote.version) {
  Write-Host "ERROR: Invalid response from $LatestUrl" -ForegroundColor Red
  exit 1
}

$remoteVer = "$($remote.version)"
Write-Host ("  Installed: v{0}" -f $localVer) -ForegroundColor Gray
Write-Host ("  Latest:    v{0} ({1})" -f $remoteVer, $remote.released) -ForegroundColor White
if ($remote.notes) {
  Write-Host ("  Notes:     {0}" -f $remote.notes) -ForegroundColor DarkGray
}
if ($remote.changed_zips) {
  Write-Host ("  Changed:   {0}" -f ($remote.changed_zips -join ", ")) -ForegroundColor Cyan
}

if (($localVer -eq $remoteVer) -and (-not $Force)) {
  Write-Host "`nYou are already up to date (v$localVer)." -ForegroundColor Green
  exit 0
}

$dlUrl = if ($HotfixUrl) { $HotfixUrl } elseif ($remote.hotfix_zip_url) { "$($remote.hotfix_zip_url)" } else { "" }
if (-not $dlUrl) {
  Write-Host "`nNo small hotfix zip URL is listed for v$remoteVer." -ForegroundColor Yellow
  Write-Host "Check $($remote.release_url) or #playtest-downloads." -ForegroundColor Yellow
  exit 1
}

$szNote = if ($remote.hotfix_size_mb) { " (~$($remote.hotfix_size_mb) MB)" } else { "" }
Write-Host ("`nHotfix available: {0}{1}" -f $dlUrl, $szNote) -ForegroundColor Yellow

if ($CheckOnly) {
  Write-Host "CheckOnly: no files were modified." -ForegroundColor White
  exit 0
}

$running = Get-Process -Name "UnrealEditor", "gk" -ErrorAction SilentlyContinue
if ($running) {
  $names = ($running | Select-Object -ExpandProperty ProcessName -Unique) -join ", "
  Write-Host "`nERROR: Please close the game ($names) before updating so binaries are unlocked." -ForegroundColor Red
  exit 1
}

$safeTag = ($remoteVer -replace '[^A-Za-z0-9._-]', '_')
$tmpZip  = Join-Path $env:TEMP "jak_hotfix_$safeTag.zip"
$tmpDir  = Join-Path $env:TEMP "jak_hotfix_extract_$safeTag"

try {
  Write-Host "Downloading hotfix$szNote..." -ForegroundColor Cyan
  Invoke-WebRequest -Uri $dlUrl -OutFile $tmpZip -UseBasicParsing -TimeoutSec 120

  if ($remote.hotfix_sha256) {
    $expected = "$($remote.hotfix_sha256)".ToLower().Trim()
    $actual = (Get-FileHash -LiteralPath $tmpZip -Algorithm SHA256).Hash.ToLower()
    if ($actual -ne $expected) {
      throw "SHA-256 mismatch! Expected $expected, got $actual."
    }
    Write-Host "  SHA-256 verified." -ForegroundColor Green
  }

  if (Test-Path -LiteralPath $tmpDir) {
    Remove-Item -LiteralPath $tmpDir -Recurse -Force
  }
  Write-Host "Extracting and applying patch..." -ForegroundColor Cyan
  Expand-Archive -LiteralPath $tmpZip -DestinationPath $tmpDir -Force

  $protectedPrefixes = @(
    "setup_settings.json",
    "gamedata\",
    "opengoal_config\",
    "JakHybridUE\Content\",
    "JakHybridUE\Saved\",
    "CustomOverrides\Fonts\"
  )

  $copied = 0
  Get-ChildItem -LiteralPath $tmpDir -Recurse -File | ForEach-Object {
    $rel = $_.FullName.Substring($tmpDir.Length).TrimStart('\', '/')
    foreach ($prot in $protectedPrefixes) {
      if ($rel.Equals($prot, [System.StringComparison]::OrdinalIgnoreCase) -or
          $rel.StartsWith($prot, [System.StringComparison]::OrdinalIgnoreCase)) {
        return
      }
    }
    $dst = Join-Path $Repo $rel
    $dstParent = Split-Path -Parent $dst
    if (-not (Test-Path -LiteralPath $dstParent)) {
      New-Item -ItemType Directory -Force -Path $dstParent | Out-Null
    }
    Copy-Item -LiteralPath $_.FullName -Destination $dst -Force
    $copied++
  }

  Write-Host ("`nUpdated to v{0}! ({1} files applied)" -f $remoteVer, $copied) -ForegroundColor Green

  $contentZips = @()
  if ($remote.changed_zips) {
    $contentZips = @($remote.changed_zips | Where-Object { "$_" -match "^0[2-5]_" })
  }
  if ($contentZips.Count -gt 0) {
    Write-Host ("Note: This release also updated Content zip(s): {0}" -f ($contentZips -join ", ")) -ForegroundColor Yellow
    Write-Host "Download only those Content zip(s) from #playtest-downloads if you haven't already." -ForegroundColor Yellow
  } else {
    Write-Host "No large Content zip reinstall needed — run Play.cmd!" -ForegroundColor Cyan
  }
} finally {
  if (Test-Path -LiteralPath $tmpZip) { Remove-Item -LiteralPath $tmpZip -Force -ErrorAction SilentlyContinue }
  if (Test-Path -LiteralPath $tmpDir) { Remove-Item -LiteralPath $tmpDir -Recurse -Force -ErrorAction SilentlyContinue }
}
