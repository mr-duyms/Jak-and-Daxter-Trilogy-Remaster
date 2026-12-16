<#
.SYNOPSIS
  Publish a new version release for Jak and Daxter Trilogy Remaster.

.DESCRIPTION
  Updates version.json and docs/latest.json, commits them, pushes main, and
  publishes a GitHub pre-release so Watchers, the website (#updates), and
  Play.cmd auto-update checks all notify players and developers immediately.

.EXAMPLE
  .\tools\publish_release.ps1 -Version "0.1.1-alpha" -Notes "Fixed Daxter fur shader and Sandover water transition."
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)]
  [string]$Version,

  [Parameter(Mandatory = $true)]
  [string]$Notes,

  [string[]]$ChangedZips = @("01_Core_Project_Code_Binaries_Jak1World.zip"),

  [switch]$DryRun
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Tag = if ($Version.StartsWith("v")) { $Version } else { "v$Version" }
$CleanVer = $Version.TrimStart("v")
$RepoSlug = "mr-duyms/Jak-and-Daxter-Trilogy-Remaster"

$payload = [ordered]@{
  version      = $CleanVer
  released     = (Get-Date -Format "yyyy-MM-dd")
  changed_zips = $ChangedZips
  release_url  = "https://github.com/$RepoSlug/releases/tag/$Tag"
  notes        = $Notes
}
$json = ($payload | ConvertTo-Json -Depth 4) + "`n"

if ($DryRun) {
  Write-Host "DRY RUN: would write version.json & docs/latest.json, push main, and create release $Tag" -ForegroundColor Yellow
  Write-Host $json
  exit 0
}

Set-Content -LiteralPath (Join-Path $RepoRoot "version.json") -Value $json -Encoding UTF8
Set-Content -LiteralPath (Join-Path $RepoRoot "docs\latest.json") -Value $json -Encoding UTF8

git -C $RepoRoot add -- version.json docs/latest.json
git -C $RepoRoot commit -m "Release $Tag"
if ($LASTEXITCODE -ne 0) { throw "git commit failed" }

git -C $RepoRoot push origin main
if ($LASTEXITCODE -ne 0) { throw "git push failed" }

$zipList = ($ChangedZips | ForEach-Object { "- ``$_``" }) -join "`n"
$relNotes = @"
**Project Website, Showcase, Waitlist & Update Guide:** https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/#updates

$Notes

### Playtester Build Zip(s) Updated
$zipList

### How to Update
- **Playtesters (Invited Build):** Download only the updated zip(s) above from your invite folder and extract/overwrite into your game directory.
- **Developers:** Run ``git pull --recurse-submodules`` and ``Setup.cmd``.
"@

gh release create $Tag --repo $RepoSlug --prerelease --title "$Tag" --notes $relNotes
if ($LASTEXITCODE -ne 0) { throw "gh release create failed" }

Write-Host "Published $Tag! Website (#updates) and Play.cmd update checks will show it automatically." -ForegroundColor Green
