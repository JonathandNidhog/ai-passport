[CmdletBinding()]
param(
    [string]$Port,
    [string]$Ssid,
    [switch]$ProbeOnly,
    [switch]$Clear
)

$ErrorActionPreference = "Stop"
$protocol = "ARKWIFI/1"

function Get-CurrentWifiSsid {
    $output = & netsh wlan show interfaces 2>$null
    foreach ($line in $output) {
        if ($line -match '^\s*SSID\s*:\s*(.+?)\s*$') {
            return $Matches[1]
        }
    }
    return $null
}

function Get-CandidatePorts {
    if ($Port) { return @($Port) }
    $ports = Get-CimInstance Win32_SerialPort | Where-Object {
        $_.PNPDeviceID -match 'VID_303A&PID_1001'
    } | Select-Object -ExpandProperty DeviceID
    return @($ports)
}

function Open-PassportPort([string]$PortName) {
    $serial = [System.IO.Ports.SerialPort]::new(
        $PortName, 115200, [System.IO.Ports.Parity]::None, 8,
        [System.IO.Ports.StopBits]::One)
    $serial.NewLine = "`n"
    $serial.ReadTimeout = 200
    $serial.WriteTimeout = 1000
    $serial.DtrEnable = $false
    $serial.RtsEnable = $false
    try {
        $serial.Open()
        $deadline = [DateTime]::UtcNow.AddSeconds(7)
        $nextPing = [DateTime]::MinValue
        while ([DateTime]::UtcNow -lt $deadline) {
            if ([DateTime]::UtcNow -ge $nextPing) {
                $serial.Write("$protocol PING`n")
                $nextPing = [DateTime]::UtcNow.AddMilliseconds(700)
            }
            try {
                $line = $serial.ReadLine()
                if ($line -match 'ARKWIFI/1 READY ([01])') {
                    $script:ProfilePresent = $Matches[1] -eq '1'
                    return $serial
                }
            } catch [System.TimeoutException] {
                # Poll until the firmware finishes booting and answers the handshake.
            }
        }
    } catch {
        $serial.Dispose()
        throw
    }
    $serial.Dispose()
    return $null
}

function Wait-PassportReply($Serial, [string]$Expected) {
    $deadline = [DateTime]::UtcNow.AddSeconds(6)
    while ([DateTime]::UtcNow -lt $deadline) {
        try {
            $line = $Serial.ReadLine()
            if ($line -match "ARKWIFI/1 $Expected") { return $true }
            if ($line -match 'ARKWIFI/1 ERROR (.+)') {
                throw "AI Passport rejected the request: $($Matches[1])"
            }
        } catch [System.TimeoutException] {
            # Keep waiting until the bounded deadline.
        }
    }
    return $false
}

function ConvertTo-Hex([string]$Text) {
    $bytes = [System.Text.UTF8Encoding]::new($false).GetBytes($Text)
    return ([BitConverter]::ToString($bytes)).Replace('-', '')
}

function ConvertFrom-SecureValue([Security.SecureString]$Value) {
    $pointer = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($Value)
    try {
        return [Runtime.InteropServices.Marshal]::PtrToStringBSTR($pointer)
    } finally {
        [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($pointer)
    }
}

Write-Host "ARK // CODEX USB Wi-Fi setup"
Write-Host "Searching for a physically connected AI Passport..."

$candidates = Get-CandidatePorts
if ($candidates.Count -eq 0) {
    throw "No ESP32-C3 USB-Serial/JTAG port found. Connect the AI Passport by USB and retry."
}

$serial = $null
foreach ($candidate in $candidates) {
    try {
        $serial = Open-PassportPort $candidate
        if ($serial) {
            Write-Host "AI Passport confirmed on $candidate"
            break
        }
    } catch {
        Write-Verbose "Could not probe ${candidate}: $($_.Exception.Message)"
    }
}
if (-not $serial) {
    throw "An ESP32-C3 port was found, but it did not answer the ARKWIFI/1 handshake."
}

try {
    if ($ProbeOnly) {
        $profileState = if ($script:ProfilePresent) { "present" } else { "not configured" }
        Write-Host "USB provisioning handshake passed; Wi-Fi profile: $profileState."
        exit 0
    }
    if ($Clear) {
        $serial.DiscardInBuffer()
        $serial.Write("$protocol CLEAR`n")
        if (-not (Wait-PassportReply $serial 'CLEARED')) {
            throw "Timed out while clearing the Wi-Fi profile."
        }
        Write-Host "Saved Wi-Fi profile cleared."
        exit 0
    }

    if (-not $Ssid) { $Ssid = Get-CurrentWifiSsid }
    if (-not $Ssid) { $Ssid = Read-Host "2.4 GHz Wi-Fi name (SSID)" }
    $ssidBytes = [System.Text.UTF8Encoding]::new($false).GetByteCount($Ssid)
    if ($ssidBytes -lt 1 -or $ssidBytes -gt 32) {
        throw "SSID must be 1-32 UTF-8 bytes."
    }

    Write-Host "Wi-Fi: $Ssid"
    $securePassword = Read-Host "Wi-Fi password (input is hidden; press Enter for an open network)" -AsSecureString
    $plainPassword = ConvertFrom-SecureValue $securePassword
    $passwordBytes = [System.Text.UTF8Encoding]::new($false).GetByteCount($plainPassword)
    if ($passwordBytes -gt 63) { throw "Wi-Fi password must be at most 63 UTF-8 bytes." }

    $ssidHex = ConvertTo-Hex $Ssid
    $passwordHex = if ($passwordBytes -eq 0) { '-' } else { ConvertTo-Hex $plainPassword }
    $serial.DiscardInBuffer()
    $serial.Write("$protocol SET $ssidHex $passwordHex`n")
    if (-not (Wait-PassportReply $serial 'SAVED')) {
        throw "Timed out while saving the Wi-Fi profile."
    }
    Write-Host ""
    Write-Host "Wi-Fi profile saved successfully." -ForegroundColor Green
    Write-Host "The password will now be reused automatically by ARK Codex."
    Write-Host "Next: run tools\start_codex_bridge.ps1, then open ARK Codex on the device."
} finally {
    $plainPassword = $null
    if ($serial) {
        $serial.Close()
        $serial.Dispose()
    }
}
