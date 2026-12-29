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

$Repo             = $PSScriptRoot
$VerPath          = Join-Path $Repo "version.json"
$ManifestPath     = Join-Path $Repo "standalone_manifest.json"
$ContentVerPath   = Join-Path $Repo "JakHybridUE\Content\content_version.json"
$IsStandalone     = Test-Path -LiteralPath (Join-Path $Repo "JakHybridUE.exe") -PathType Leaf
$LatestUrl        = "https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/latest.json"

$localVer = "0.0.0"
if (Test-Path -LiteralPath $VerPath -PathType Leaf) {
  try {
    $lv = (Get-Content -LiteralPath $VerPath -Raw | ConvertFrom-Json).version
    if ($lv) { $localVer = "$lv" }
  } catch {}
}

$localContentVer = ""
if ($IsStandalone -and (Test-Path -LiteralPath $ManifestPath -PathType Leaf)) {
  try {
    $lcv = (Get-Content -LiteralPath $ManifestPath -Raw | ConvertFrom-Json).content_version
    if ($lcv) { $localContentVer = "$lcv" }
  } catch {}
} elseif (Test-Path -LiteralPath $ContentVerPath -PathType Leaf) {
  try {
    $lcv = (Get-Content -LiteralPath $ContentVerPath -Raw | ConvertFrom-Json).content_version
    if ($lcv) { $localContentVer = "$lcv" }
  } catch {}
} elseif (-not $IsStandalone -and (Test-Path -LiteralPath (Join-Path $Repo "JakHybridUE\Content") -PathType Container)) {
  $localContentVer = "0.1.3-alpha (legacy — pre-4K textures)"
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
$remoteContentVer = if ($remote.content_version) { "$($remote.content_version)" } else { "" }
Write-Host ("  Installed Code:    v{0}" -f $localVer) -ForegroundColor Gray
Write-Host ("  Latest Code:       v{0} ({1})" -f $remoteVer, $remote.released) -ForegroundColor White
if ($remoteContentVer -or $localContentVer) {
  $lcvShow = if ($localContentVer) { "v$localContentVer" } else { "unknown" }
  $rcvShow = if ($remoteContentVer) { "v$remoteContentVer" } else { "not listed" }
  Write-Host ("  Installed Content: {0}" -f $lcvShow) -ForegroundColor Gray
  Write-Host ("  Latest Content:    {0}" -f $rcvShow) -ForegroundColor White
}
if ($remote.notes) {
  Write-Host ("  Notes:     {0}" -f $remote.notes) -ForegroundColor DarkGray
}
if ($remote.changed_zips) {
  Write-Host ("  Changed:   {0}" -f ($remote.changed_zips -join ", ")) -ForegroundColor Cyan
}

$contentOutdated = $remoteContentVer -and ($localContentVer -ne $remoteContentVer)
$contentZips = @()
if ($remote.changed_zips) {
  if ($IsStandalone) {
    $contentZips = @($remote.changed_zips | Where-Object { "$_" -match "Standalone|Patch_v.*_P|_P\.(pak|ucas)" })
  } else {
    $contentZips = @($remote.changed_zips | Where-Object { "$_" -match "^0[2-9]_" })
  }
}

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
            Write-Host "  [Auto-Fix] Moved nested chapter pak into JakHybridUE\Content\Paks\: $($_.Name) (from $($c.Name))" -ForegroundColor Green
            $movedCount++
          }
        }
      }
      Get-ChildItem -LiteralPath $c.FullName -File -Filter "chapter_manifest_*.json" -ErrorAction SilentlyContinue | ForEach-Object {
        $dst = Join-Path $RootDir $_.Name
        if (-not (Test-Path -LiteralPath $dst -PathType Leaf) -or $OverwriteExisting) {
          Move-Item -LiteralPath $_.FullName -Destination $dst -Force
          Write-Host "  [Auto-Fix] Moved nested manifest into root: $($_.Name) (from $($c.Name))" -ForegroundColor Green
          $movedCount++
        }
      }
    }
  }
  return $movedCount
}

if ($IsStandalone) {
  $repairedNow = Repair-NestedChapterPacks -RootDir $Repo -OverwriteExisting:$Force
  if ($repairedNow -gt 0) {
    Write-Host "Auto-repaired $repairedNow nested chapter-pack file(s) from subfolder extraction!" -ForegroundColor Green
  }
}

if (($localVer -eq $remoteVer) -and (-not $Force)) {
  Write-Host "`nCode/binaries are already up to date (v$localVer)." -ForegroundColor Green
  if ($contentOutdated) {
    if ($IsStandalone) {
      $zipHint = if ($contentZips.Count -gt 0) { $contentZips -join ", " } else { "Standalone_01..04_* / *_P.ucas" }
      Write-Host ("`nSTANDALONE CONTENT UPDATE AVAILABLE: v{0} (installed: {1})" -f $remoteContentVer, $localContentVer) -ForegroundColor Yellow
      Write-Host ("Check #playtest-downloads for: {0} (or any *_P.ucas patch pak)" -f $zipHint) -ForegroundColor Yellow
    } else {
      $zipHint = if ($contentZips.Count -gt 0) { $contentZips -join ", " } else { "latest Content Patch zip" }
      Write-Host ("`nCONTENT UPDATE AVAILABLE: v{0} (installed: {1})" -f $remoteContentVer, $localContentVer) -ForegroundColor Yellow
      Write-Host ("Download from #playtest-downloads and extract over your game folder: {0}" -f $zipHint) -ForegroundColor Yellow
    }
  }
  exit 0
}

$useStandalonePkg = $IsStandalone -and (-not $HotfixUrl) -and $remote.standalone_hotfix_zip_url
$dlUrl = if ($HotfixUrl) {
  $HotfixUrl
} elseif ($useStandalonePkg) {
  "$($remote.standalone_hotfix_zip_url)"
} elseif ($remote.hotfix_zip_url) {
  "$($remote.hotfix_zip_url)"
} else {
  ""
}
$expectedSha = if ($HotfixUrl) {
  ""
} elseif ($useStandalonePkg) {
  if ($remote.standalone_hotfix_sha256) { "$($remote.standalone_hotfix_sha256)" } else { "" }
} else {
  if ($remote.hotfix_sha256) { "$($remote.hotfix_sha256)" } else { "" }
}
$pkgSizeMb = if ($useStandalonePkg -and $remote.standalone_hotfix_size_mb) {
  $remote.standalone_hotfix_size_mb
} else {
  $remote.hotfix_size_mb
}
if (-not $dlUrl) {
  Write-Host "`nNo small hotfix zip URL is listed for v$remoteVer." -ForegroundColor Yellow
  Write-Host "Check $($remote.release_url) or #playtest-downloads." -ForegroundColor Yellow
  exit 1
}

$szNote = if ($pkgSizeMb) { " (~$pkgSizeMb MB)" } else { "" }
Write-Host ("`nHotfix available: {0}{1}" -f $dlUrl, $szNote) -ForegroundColor Yellow

if ($CheckOnly) {
  Write-Host "CheckOnly: no files were modified." -ForegroundColor White
  exit 0
}

$running = Get-Process -Name "UnrealEditor", "gk", "JakHybridUE", "JakHybridUE-Win64-Development", "JakHybridUE-Win64-Shipping" -ErrorAction SilentlyContinue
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

  if ($expectedSha) {
    $expected = $expectedSha.ToLower().Trim()
    $actual = (Get-FileHash -LiteralPath $tmpZip -Algorithm SHA256).Hash.ToLower()
    if ($actual -ne $expected) {
      throw "SHA-256 mismatch! Expected $expected, got $actual."
    }
    Write-Host "  SHA-256 verified." -ForegroundColor Green
  } else {
    Write-Host "  WARNING: No SHA-256 digest published for this package; skipping integrity check." -ForegroundColor Yellow
  }

  if (Test-Path -LiteralPath $tmpDir) {
    Remove-Item -LiteralPath $tmpDir -Recurse -Force
  }
  Write-Host "Extracting and applying patch..." -ForegroundColor Cyan
  Expand-Archive -LiteralPath $tmpZip -DestinationPath $tmpDir -Force

  $protectedPrefixes = @(
    "setup_settings.json",
    "bug_report_config.json",
    "standalone_manifest.json",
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

  Write-Host ("`nUpdated code/binaries to v{0}! ({1} files applied)" -f $remoteVer, $copied) -ForegroundColor Green

  if ($IsStandalone) {
    $repairedPost = Repair-NestedChapterPacks -RootDir $Repo -OverwriteExisting:$Force
    if ($repairedPost -gt 0) {
      Write-Host "Auto-repaired $repairedPost nested chapter-pack file(s) from subfolder extraction!" -ForegroundColor Green
    }
  }

  if ($IsStandalone) {
    if ($contentOutdated) {
      $zipHint = if ($contentZips.Count -gt 0) { $contentZips -join ", " } else { "latest Jak1_Standalone_* / *_P.ucas patch" }
      Write-Host ("Note: Standalone content updated (installed: {0}, latest: v{1}). Check #playtest-downloads for: {2}" -f $localContentVer, $remoteContentVer, $zipHint) -ForegroundColor Yellow
    } else {
      Write-Host "No large standalone reinstall needed — run Play_Standalone.cmd!" -ForegroundColor Cyan
    }
  } elseif ($contentOutdated -or $contentZips.Count -gt 0) {
    $zipHint = if ($contentZips.Count -gt 0) { $contentZips -join ", " } else { "latest Content Patch zip" }
    Write-Host ("Note: This release also updated Content zip(s): {0}" -f $zipHint) -ForegroundColor Yellow
    if ($contentOutdated) {
      Write-Host ("Installed Content is '{0}', latest is 'v{1}'." -f $localContentVer, $remoteContentVer) -ForegroundColor Yellow
    }
    Write-Host "Download those Content zip(s) from #playtest-downloads and extract/overwrite." -ForegroundColor Yellow
  } else {
    Write-Host "No large Content zip reinstall needed — run Play.cmd!" -ForegroundColor Cyan
  }
} finally {
  if (Test-Path -LiteralPath $tmpZip) { Remove-Item -LiteralPath $tmpZip -Force -ErrorAction SilentlyContinue }
  if (Test-Path -LiteralPath $tmpDir) { Remove-Item -LiteralPath $tmpDir -Recurse -Force -ErrorAction SilentlyContinue }
}
