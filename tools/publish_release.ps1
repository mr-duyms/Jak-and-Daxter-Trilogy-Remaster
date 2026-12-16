<#
.SYNOPSIS
  Publish a new version release for Jak and Daxter Trilogy Remaster.

.DESCRIPTION
  Collects recent fixes/commits since the previous tag (or last 8 commits),
  updates version.json and docs/latest.json (including recent_fixes), commits
  them, pushes main, and publishes a GitHub pre-release so Watchers, the
  website (#updates), and Play.cmd auto-update checks all notify players and
  developers immediately.

.EXAMPLE
  .\tools\publish_release.ps1 -Version "0.1.1-alpha" -Notes "Fixed Daxter fur shader and Sandover water transition."
  .\tools\publish_release.ps1 -Version "0.1.1-alpha"
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)]
  [string]$Version,

  [string]$Notes = "",

  [string[]]$ChangedZips = @("01_Core_Project_Code_Binaries_Jak1World.zip"),

  [switch]$DryRun
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Tag = if ($Version.StartsWith("v")) { $Version } else { "v$Version" }
$CleanVer = $Version.TrimStart("v")
$RepoSlug = "mr-duyms/Jak-and-Daxter-Trilogy-Remaster"

# Auto-collect commits since previous tag (fallback to last 8 commits)
$prevTag = $null
try {
  $prevTag = (git -C $RepoRoot describe --tags --abbrev=0 2>$null | Select-Object -First 1)
} catch {}

$logRange = if ($prevTag) { "$prevTag..HEAD" } else { "-n 8" }
$rawLines = if ($prevTag) {
  git -C $RepoRoot log $logRange --date=short --format="%h`t%ad`t%s"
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

$versionPayload = [ordered]@{
  version      = $CleanVer
  released     = (Get-Date -Format "yyyy-MM-dd")
  changed_zips = $ChangedZips
  release_url  = "https://github.com/$RepoSlug/releases/tag/$Tag"
  notes        = $summaryNotes
}
$latestPayload = [ordered]@{
  version      = $CleanVer
  released     = (Get-Date -Format "yyyy-MM-dd")
  changed_zips = $ChangedZips
  release_url  = "https://github.com/$RepoSlug/releases/tag/$Tag"
  notes        = $summaryNotes
  recent_fixes = $recentFixes
}

$versionJson = ($versionPayload | ConvertTo-Json -Depth 4) + "`n"
$latestJson  = ($latestPayload | ConvertTo-Json -Depth 5) + "`n"

if ($DryRun) {
  Write-Host "DRY RUN: would write version.json & docs/latest.json, push main, and create release $Tag" -ForegroundColor Yellow
  Write-Host $latestJson
  exit 0
}

Set-Content -LiteralPath (Join-Path $RepoRoot "version.json") -Value $versionJson -Encoding UTF8
Set-Content -LiteralPath (Join-Path $RepoRoot "docs\latest.json") -Value $latestJson -Encoding UTF8

git -C $RepoRoot add -- version.json docs/latest.json
git -C $RepoRoot commit -m "Release $Tag"
if ($LASTEXITCODE -ne 0) { throw "git commit failed" }

git -C $RepoRoot push origin main
if ($LASTEXITCODE -ne 0) { throw "git push failed" }

$zipList = ($ChangedZips | ForEach-Object { "- ``$_``" }) -join "`n"
$introBlock = if ($Notes.Trim()) { "$($Notes.Trim())`n`n" } else { "" }
$relNotes = @"
**Project Website, Showcase, Waitlist & Update Guide:** https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/#updates

${introBlock}### What Changed / Fixes
$fixesBullets

### Playtester Build Zip(s) Updated
$zipList

### How to Update
- **Playtesters (Invited Build):** Download only the updated zip(s) above from your invite folder and extract/overwrite into your game directory.
- **Developers:** Run ``git pull --recurse-submodules`` and ``Setup.cmd``.
"@

gh release create $Tag --repo $RepoSlug --prerelease --title "$Tag" --notes $relNotes
if ($LASTEXITCODE -ne 0) { throw "gh release create failed" }

Write-Host "Published $Tag! Website (#updates), live changelog, and Play.cmd update checks will show it automatically." -ForegroundColor Green
