[CmdletBinding()]
param(
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"
$taskName = "Aetherlink ARK Codex Bridge"

if ($Uninstall) {
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
    Write-Host "Removed ARK Codex Bluetooth bridge auto-start."
    exit 0
}

$bridgeScript = (Resolve-Path (Join-Path $PSScriptRoot "start_codex_bridge.ps1")).Path
$powershell = (Get-Command powershell.exe -ErrorAction Stop).Source
$arguments = "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$bridgeScript`" -Transport ble"
$action = New-ScheduledTaskAction -Execute $powershell -Argument $arguments
$trigger = New-ScheduledTaskTrigger -AtLogOn -User "$env:USERDOMAIN\$env:USERNAME"
$settings = New-ScheduledTaskSettingsSet `
    -AllowStartIfOnBatteries `
    -DontStopIfGoingOnBatteries `
    -ExecutionTimeLimit ([TimeSpan]::Zero) `
    -RestartCount 3 `
    -RestartInterval (New-TimeSpan -Minutes 1)

Register-ScheduledTask `
    -TaskName $taskName `
    -Action $action `
    -Trigger $trigger `
    -Settings $settings `
    -Description "Automatically links Codex status to AI Passport over Bluetooth LE." `
    -Force | Out-Null

Write-Host "ARK Codex Bluetooth bridge will now start automatically at Windows login."
Write-Host "Remove it later with: .\tools\install_codex_bridge_autostart.ps1 -Uninstall"
