<#
.SYNOPSIS
  Publish a new version release for Jak and Daxter Trilogy Remaster.

.DESCRIPTION
  Collects recent fixes/commits since the previous tag (or last 8 commits),
  optionally optimizes and bundles testing screenshots under
  docs/assets/releases/<tag>/, updates version.json and docs/latest.json,
  commits them, pushes main, and publishes a GitHub pre-release so Watchers,
  the website (#updates), and Play.cmd auto-update checks all notify players
  and developers immediately.

.EXAMPLE
  .\tools\publish_release.ps1 -Version "0.1.1-alpha" -Screenshots @("Marketing\shot1.png", "Marketing\shot2.png")
  .\tools\publish_release.ps1 -Version "0.1.1-alpha" -Notes "Fixed Daxter fur shader."
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)]
  [string]$Version,

  [string]$Notes = "",

  [string]$ContentVersion = "",

  [string[]]$ChangedZips = @("01_Core_Project_Code_Binaries_Jak1World.zip"),

  [string[]]$Screenshots = @(),

  [switch]$NoHotfix,

  [switch]$DryRun
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Tag = if ($Version.StartsWith("v")) { $Version } else { "v$Version" }
$CleanVer = $Version.TrimStart("v")
$RepoSlug = "mr-duyms/Jak-and-Daxter-Trilogy-Remaster"
$PagesBase = "https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster"

# Auto-collect commits since previous tag (fallback to last 8 commits)
$prevTag = $null
try {
  $prevTag = (git -C $RepoRoot describe --tags --abbrev=0 2>$null | Select-Object -First 1)
} catch {}

$rawLines = if ($prevTag) {
  git -C $RepoRoot log "$prevTag..HEAD" --date=short --format="%h`t%ad`t%s"
} else {
  git -C $RepoRoot log -n 8 --date=short --format="%h`t%ad`t%s"
}

$recentFixes = @()
foreach ($ln in ($rawLines | Where-Object { $_ -and $_.Trim() })) {
  $parts = $ln -split "`t", 3
  if ($parts.Count -eq 3) {
    $recentFixes += [ordered]@{
      sha     = $parts[0]
      date    = $parts[1]
      summary = $parts[2]
      url     = "https://github.com/$RepoSlug/commit/$($parts[0])"
    }
  }
}
if ($recentFixes.Count -eq 0) {
  $fallbackLines = git -C $RepoRoot log -n 8 --date=short --format="%h`t%ad`t%s"
  foreach ($ln in ($fallbackLines | Where-Object { $_ -and $_.Trim() })) {
    $parts = $ln -split "`t", 3
    if ($parts.Count -eq 3) {
      $recentFixes += [ordered]@{
        sha     = $parts[0]
        date    = $parts[1]
        summary = $parts[2]
        url     = "https://github.com/$RepoSlug/commit/$($parts[0])"
      }
    }
  }
}

$fixesBullets = ($recentFixes | ForEach-Object { "- $($_.summary) ([``$($_.sha)``]($($_.url)))" }) -join "`n"
$summaryNotes = if ($Notes.Trim()) {
  $Notes.Trim()
} elseif ($recentFixes.Count -gt 0) {
  ($recentFixes | Select-Object -First 3 | ForEach-Object { $_.summary }) -join " • "
} else {
  "Maintenance & bugfix update."
}

# Process optional testing screenshots
$shotEntries = @()
$stagedPaths = @("version.json", "docs/latest.json")
if ($Screenshots.Count -gt 0) {
  $relDirRel = "docs/assets/releases/$Tag"
  $relDirAbs = Join-Path $RepoRoot $relDirRel
  if (-not $DryRun) {
    New-Item -ItemType Directory -Force -Path $relDirAbs | Out-Null
  }
  $idx = 1
  foreach ($s in $Screenshots) {
    $srcPath = if ([System.IO.Path]::IsPathRooted($s)) { $s } else { Join-Path $RepoRoot $s }
    if (-not (Test-Path -LiteralPath $srcPath -PathType Leaf)) {
      throw "Screenshot not found: $srcPath"
    }
    $dstName = ("shot_{0:D2}.jpg" -f $idx)
    $dstAbs  = Join-Path $relDirAbs $dstName
    $webRel  = "assets/releases/$Tag/$dstName"
    $cap     = [System.IO.Path]::GetFileNameWithoutExtension($srcPath)
    if (-not $DryRun) {
      python -c "import sys; from PIL import Image; im = Image.open(sys.argv[1]).convert('RGB'); im.thumbnail((1400, 1400), Image.Resampling.LANCZOS); im.save(sys.argv[2], format='JPEG', quality=85, optimize=True, progressive=True)" $srcPath $dstAbs
      if ($LASTEXITCODE -ne 0) { throw "Failed to optimize screenshot: $srcPath" }
      $stagedPaths += "$relDirRel/$dstName"
    }
    $shotEntries += [ordered]@{
      src     = $webRel
      caption = $cap
    }
    $idx++
  }
}

$versionPayload = [ordered]@{
  version      = $CleanVer
  released     = (Get-Date -Format "yyyy-MM-dd")
  changed_zips = $ChangedZips
  release_url  = "https://github.com/$RepoSlug/releases/tag/$Tag"
  notes        = $summaryNotes
}
if ($ContentVersion.Trim()) {
  $versionPayload["content_version"] = $ContentVersion.Trim().TrimStart("v")
}

$Utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$versionJson = ($versionPayload | ConvertTo-Json -Depth 4) + "`n"
if (-not $DryRun) {
  [System.IO.File]::WriteAllText((Join-Path $RepoRoot "version.json"), $versionJson, $Utf8NoBom)
}

$hotfixMeta = $null
$hotfixZipPath = Join-Path $RepoRoot "logs\00_Hotfix_Code_Binaries.zip"
$hotfixUrl = "https://github.com/$RepoSlug/releases/download/$Tag/00_Hotfix_Code_Binaries.zip"
$standaloneHotfixMeta = $null
$standaloneHotfixZipPath = Join-Path $RepoRoot "logs\00_Hotfix_Standalone_Exe.zip"
$standaloneHotfixUrl = "https://github.com/$RepoSlug/releases/download/$Tag/00_Hotfix_Standalone_Exe.zip"
$standaloneExeSrc = Join-Path $RepoRoot "JakHybridUE\Binaries\Win64\JakHybridUE.exe"
if (-not $NoHotfix) {
  $builder = Join-Path $RepoRoot "tools\build_hotfix_zip.py"
  if (Test-Path -LiteralPath $builder -PathType Leaf) {
    $rawMeta = & python $builder --mode editor --out $hotfixZipPath --json-meta
    if ($LASTEXITCODE -ne 0) { throw "build_hotfix_zip.py (editor) failed" }
    $hotfixMeta = $rawMeta | ConvertFrom-Json
    if (Test-Path -LiteralPath $standaloneExeSrc -PathType Leaf) {
      $rawStandaloneMeta = & python $builder --mode standalone --out $standaloneHotfixZipPath --json-meta
      if ($LASTEXITCODE -ne 0) { throw "build_hotfix_zip.py (standalone) failed" }
      $standaloneHotfixMeta = $rawStandaloneMeta | ConvertFrom-Json
    }
  }
}

$latestPayload = [ordered]@{
  version      = $CleanVer
  released     = (Get-Date -Format "yyyy-MM-dd")
  changed_zips = $ChangedZips
  release_url  = "https://github.com/$RepoSlug/releases/tag/$Tag"
  notes        = $summaryNotes
  screenshots  = $shotEntries
  recent_fixes = $recentFixes
}
if ($ContentVersion.Trim()) {
  $latestPayload["content_version"] = $ContentVersion.Trim().TrimStart("v")
}
if ($hotfixMeta) {
  $latestPayload["hotfix_zip_url"] = $hotfixUrl
  $latestPayload["hotfix_sha256"]  = $hotfixMeta.sha256
  $latestPayload["hotfix_size_mb"] = $hotfixMeta.size_mb
}
if ($standaloneHotfixMeta) {
  $latestPayload["standalone_hotfix_zip_url"] = $standaloneHotfixUrl
  $latestPayload["standalone_hotfix_sha256"]  = $standaloneHotfixMeta.sha256
  $latestPayload["standalone_hotfix_size_mb"] = $standaloneHotfixMeta.size_mb
}

$latestJson  = ($latestPayload | ConvertTo-Json -Depth 5) + "`n"

if ($DryRun) {
  Write-Host "DRY RUN: would write version.json & docs/latest.json, push main, and create release $Tag" -ForegroundColor Yellow
  Write-Host $latestJson
  exit 0
}

[System.IO.File]::WriteAllText((Join-Path $RepoRoot "docs\latest.json"), $latestJson, $Utf8NoBom)

git -C $RepoRoot add -- @stagedPaths
git -C $RepoRoot commit -m "Release $Tag" -- @stagedPaths
if ($LASTEXITCODE -ne 0) { throw "git commit failed" }

git -C $RepoRoot push origin main
if ($LASTEXITCODE -ne 0) { throw "git push failed" }

$zipList = ($ChangedZips | ForEach-Object { "- ``$_``" }) -join "`n"
$introBlock = if ($Notes.Trim()) { "$($Notes.Trim())`n`n" } else { "" }
$shotsBlock = if ($shotEntries.Count -gt 0) {
  $mdImgs = ($shotEntries | ForEach-Object { "![$($_.caption)]($PagesBase/$($_.src))" }) -join "`n`n"
  "### Testing Screenshots`n$mdImgs`n`n"
} else { "" }

$relNotes = @"
**Project Website, Showcase, Waitlist & Update Guide:** $PagesBase/#updates

${introBlock}${shotsBlock}### What Changed / Fixes
$fixesBullets

### Playtester Build Zip(s) Updated
$zipList

### How to Update
- **Playtesters (One-Click Hotfix):** Double-click ``Update.cmd`` in your game folder (or download ``00_Hotfix_Code_Binaries.zip`` attached below and extract/overwrite — no full reinstall needed!). Only re-download Content zips (``02``–``07``) from ``#playtest-downloads`` if listed above.
- **Developers:** Run ``git pull --recurse-submodules`` and ``Setup.cmd``.
"@

$ghArgs = @("release", "create", $Tag, "--repo", $RepoSlug, "--prerelease", "--title", $Tag, "--notes", $relNotes)
if ($hotfixMeta -and (Test-Path -LiteralPath $hotfixZipPath -PathType Leaf)) {
  $ghArgs += $hotfixZipPath
}
if ($standaloneHotfixMeta -and (Test-Path -LiteralPath $standaloneHotfixZipPath -PathType Leaf)) {
  $ghArgs += $standaloneHotfixZipPath
}
gh @ghArgs
if ($LASTEXITCODE -ne 0) { throw "gh release create failed" }

Write-Host "Published $Tag! Website (#updates), live changelog, screenshots, and Play.cmd update checks will show it automatically." -ForegroundColor Green
