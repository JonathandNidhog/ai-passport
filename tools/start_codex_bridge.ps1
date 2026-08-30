[CmdletBinding()]
param(
    [ValidateSet("ble", "wifi")]
    [string]$Transport = "ble",
    [string]$BindAddress = "0.0.0.0",
    [ValidateRange(1, 65535)]
    [int]$Port = 46831
)

$ErrorActionPreference = "Stop"
$wifiBridgeScript = Join-Path $PSScriptRoot "codex_status_bridge.py"
$bleBridgeScript = Join-Path $PSScriptRoot "codex_status_ble_bridge.py"

if (-not (Get-Command py -ErrorAction SilentlyContinue)) {
    throw "Python launcher 'py' was not found. Install Python 3 and retry."
}
if (-not (Test-Path -LiteralPath $wifiBridgeScript)) {
    throw "Bridge script not found: $wifiBridgeScript"
}

if ($Transport -eq "wifi") {
    Write-Host "Aetherlink / ARK CODEX Wi-Fi bridge (fallback)"
    Write-Host "Keep this window open while using the AI Passport app."
    Write-Host "If Windows Firewall asks, allow access on private networks only."
    & py -3 $wifiBridgeScript --bind $BindAddress --port $Port
    exit $LASTEXITCODE
}

if (-not (Test-Path -LiteralPath $bleBridgeScript)) {
    throw "Bluetooth bridge script not found: $bleBridgeScript"
}
& py -3 -c "import bleak" 2>$null
if ($LASTEXITCODE -ne 0) {
    Write-Host "Installing the Bluetooth bridge dependency once..."
    & py -3 -m pip install --user "bleak>=0.22,<2"
    if ($LASTEXITCODE -ne 0) {
        throw "Could not install the Python 'bleak' package."
    }
}

Write-Host "Aetherlink / ARK CODEX direct Bluetooth bridge"
Write-Host "No Wi-Fi setup or Bluetooth pairing is required."
Write-Host "Keep this window open while using the AI Passport app."
& py -3 $bleBridgeScript
exit $LASTEXITCODE
