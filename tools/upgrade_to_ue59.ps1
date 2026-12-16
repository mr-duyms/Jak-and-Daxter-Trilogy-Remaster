<#
.SYNOPSIS
  Upgrades JakHybridUE.uproject from UE 5.8 to UE 5.9 once UE 5.9 is installed.

.DESCRIPTION
  1. Locates Unreal Engine 5.9 (via -UERoot, $env:UE_ROOT, Registry, or LauncherInstalled.dat).
     If UE 5.9 is not installed yet, prints instructions and exits without modifying anything.
  2. Updates JakHybridUE\JakHybridUE.uproject EngineAssociation to "5.9".
  3. Cleans stale 5.8 Intermediate/Binaries folders in JakHybridUE and Plugins\JakBridge.
  4. Builds JakHybridUEEditor Win64 Development with UE 5.9.
  5. Updates setup_settings.json (if present) to point ue_root at UE 5.9.

.EXAMPLE
  .\tools\upgrade_to_ue59.ps1
  .\tools\upgrade_to_ue59.ps1 -UERoot "D:\Epic\UE_5.9"
#>
[CmdletBinding()]
param(
  [string]$UERoot,
  [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$UProject = Join-Path $RepoRoot "JakHybridUE\JakHybridUE.uproject"
$Settings = Join-Path $RepoRoot "setup_settings.json"

function Find-UE59 {
  if ($UERoot -and (Test-Path (Join-Path $UERoot "Engine\Binaries\Win64\UnrealEditor.exe"))) {
    return $UERoot
  }
  if ($env:UE_ROOT -and ($env:UE_ROOT -match "5\.9") -and (Test-Path (Join-Path $env:UE_ROOT "Engine\Binaries\Win64\UnrealEditor.exe"))) {
    return $env:UE_ROOT
  }
  try {
    $r = Get-ItemProperty -Path "HKLM:\SOFTWARE\EpicGames\Unreal Engine\5.9" -Name InstalledDirectory -ErrorAction Stop
    if ($r.InstalledDirectory -and (Test-Path (Join-Path $r.InstalledDirectory "Engine\Binaries\Win64\UnrealEditor.exe"))) {
      return $r.InstalledDirectory
    }
  } catch {}
  $dat = Join-Path $env:ProgramData "Epic\UnrealEngineLauncher\LauncherInstalled.dat"
  if (Test-Path $dat) {
    try {
      $j = Get-Content -LiteralPath $dat -Raw | ConvertFrom-Json
      $hit = $j.InstallationList | Where-Object { $_.AppName -eq "UE_5.9" } | Select-Object -First 1
      if ($hit -and (Test-Path (Join-Path $hit.InstallLocation "Engine\Binaries\Win64\UnrealEditor.exe"))) {
        return $hit.InstallLocation
      }
    } catch {}
  }
  foreach ($def in @(
    (Join-Path $env:USERPROFILE "Epic Games\UE_5.9"),
    (Join-Path $env:ProgramFiles "Epic Games\UE_5.9")
  )) {
    if (Test-Path (Join-Path $def "Engine\Binaries\Win64\UnrealEditor.exe")) {
      return $def
    }
  }
  return $null
}

$ue59 = Find-UE59
if (-not $ue59) {
  $freeGB = [math]::Round((Get-PSDrive C).Free / 1GB, 1)
  Write-Host "Unreal Engine 5.9 was NOT found on this machine." -ForegroundColor Yellow
  Write-Host "Current C: free space: $freeGB GB (UE 5.9 typically needs ~60-100 GB free unless installed to another drive)." -ForegroundColor Yellow
  Write-Host "Install UE 5.9 via the Epic Games Launcher (or pass -UERoot <path>), then re-run:" -ForegroundColor Cyan
  Write-Host "  .\tools\upgrade_to_ue59.ps1" -ForegroundColor White
  exit 1
}

Write-Host "Found UE 5.9 at: $ue59" -ForegroundColor Green

$jsonText = Get-Content -LiteralPath $UProject -Raw
$jsonObj = $jsonText | ConvertFrom-Json
$oldAssoc = $jsonObj.EngineAssociation
$jsonObj.EngineAssociation = "5.9"
if ($jsonObj.Description -and ($jsonObj.Description -match "UE 5\.8")) {
  $jsonObj.Description = $jsonObj.Description -replace "UE 5\.8", "UE 5.9"
}
$jsonObj | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $UProject -Encoding UTF8
Write-Host "Updated JakHybridUE.uproject EngineAssociation: $oldAssoc -> 5.9" -ForegroundColor Cyan

foreach ($targetRel in @("JakHybridUE\Source\JakHybridUE.Target.cs", "JakHybridUE\Source\JakHybridUEEditor.Target.cs")) {
  $targetPath = Join-Path $RepoRoot $targetRel
  if (Test-Path $targetPath) {
    $tc = Get-Content -LiteralPath $targetPath -Raw
    $tc = $tc -replace "BuildSettingsVersion\.V\d+", "BuildSettingsVersion.V8"
    $tc = $tc -replace "EngineIncludeOrderVersion\.Unreal5_\d+", "EngineIncludeOrderVersion.Unreal5_9"
    Set-Content -LiteralPath $targetPath -Value $tc -NoNewline -Encoding UTF8
    Write-Host "Updated $targetRel -> V8 / Unreal5_9" -ForegroundColor Cyan
  }
}

foreach ($cleanRel in @(
  "JakHybridUE\Intermediate",
  "JakHybridUE\Binaries",
  "JakHybridUE\Plugins\JakBridge\Intermediate",
  "JakHybridUE\Plugins\JakBridge\Binaries"
)) {
  $p = Join-Path $RepoRoot $cleanRel
  if (Test-Path $p) {
    Remove-Item -LiteralPath $p -Recurse -Force
    Write-Host "Cleaned stale build dir: $cleanRel" -ForegroundColor DarkGray
  }
}

if (-not $SkipBuild) {
  $buildBat = Join-Path $ue59 "Engine\Build\BatchFiles\Build.bat"
  if (-not (Test-Path $buildBat)) {
    Write-Error "Missing Build.bat at $buildBat"
    exit 1
  }
  Write-Host "Building JakHybridUEEditor for UE 5.9..." -ForegroundColor Cyan
  & $buildBat JakHybridUEEditor Win64 Development "-Project=$UProject" -WaitMutex -NoHotReloadFromIDE
  if ($LASTEXITCODE -ne 0) {
    Write-Error "UE 5.9 build failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
  }
  Write-Host "UE 5.9 build SUCCEEDED." -ForegroundColor Green
}

if (Test-Path $Settings) {
  try {
    $s = Get-Content -LiteralPath $Settings -Raw | ConvertFrom-Json
    $s.ue_root = $ue59
    $s | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $Settings -Encoding UTF8
    Write-Host "Updated setup_settings.json ue_root -> $ue59" -ForegroundColor Cyan
  } catch {}
}

Write-Host "Done! Run Play.cmd to launch in UE 5.9." -ForegroundColor Green
