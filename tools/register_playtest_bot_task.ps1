<#
.SYNOPSIS
Registers or removes the JakPlaytestBot Windows Task Scheduler logon task.
#>
[CmdletBinding()]
param(
    [switch]$Unregister,
    [string]$TaskName = "JakPlaytestBot"
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if ($Unregister) {
    $existing = Get-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue
    if ($existing) {
        Unregister-ScheduledTask -TaskName $TaskName -Confirm:$false
        Write-Host "Unregistered scheduled task '$TaskName'."
    } else {
        Write-Host "Scheduled task '$TaskName' is not currently registered."
    }
    exit 0
}

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$scriptPath = Join-Path $repoRoot "tools\playtest_automation_bot.py"
$configPath = Join-Path $repoRoot "tools\playtest_bot.local.json"

if (-not (Test-Path $configPath)) {
    throw "Missing '$configPath'. Add your Discord bot token before registering the task."
}

$pythonCmd = Get-Command python -ErrorAction SilentlyContinue
if (-not $pythonCmd) {
    throw "Python was not found in PATH."
}
$pythonwPath = Join-Path (Split-Path $pythonCmd.Source -Parent) "pythonw.exe"
$botExe = if (Test-Path $pythonwPath) { $pythonwPath } else { $pythonCmd.Source }

$action = New-ScheduledTaskAction `
    -Execute $botExe `
    -Argument "`"$scriptPath`"" `
    -WorkingDirectory $repoRoot

$trigger = New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME
$settings = New-ScheduledTaskSettingsSet `
    -AllowStartIfOnBatteries `
    -DontStopIfGoingOnBatteries `
    -RestartCount 3 `
    -RestartInterval (New-TimeSpan -Minutes 2) `
    -ExecutionTimeLimit ([TimeSpan]::Zero)

Register-ScheduledTask `
    -TaskName $TaskName `
    -Action $action `
    -Trigger $trigger `
    -Settings $settings `
    -Description "Event-driven Discord & GitHub playtest bot for Jak and Daxter Trilogy Remaster" `
    -Force | Out-Null

Write-Host "Registered '$TaskName' to start '$scriptPath' at user logon."
Write-Host "To start it immediately without logging out: Start-ScheduledTask -TaskName $TaskName"
