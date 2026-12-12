# OTA update for server-ctl: build, then push firmware over WiFi.
# Usage (from anywhere):  powershell -File scripts\ota.ps1
# Prompts for the OTA password (the one in include/config.h).
param([string]$DeviceIp = "192.168.1.10")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

& "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe" run
if ($LASTEXITCODE -ne 0) { Write-Error "build failed"; exit 1 }

# our LAN IP: the ESP32 connects BACK to us for the transfer
$pcIp = (Get-NetIPAddress -AddressFamily IPv4 |
         Where-Object { $_.IPAddress -like "192.168.1.*" } |
         Select-Object -First 1).IPAddress
if (-not $pcIp) { Write-Error "no 192.168.1.x address found on this PC"; exit 1 }

$pw = Read-Host "OTA password"
& "$env:USERPROFILE\.platformio\penv\Scripts\python.exe" `
  "$env:USERPROFILE\.platformio\packages\framework-arduinoespressif32\tools\espota.py" `
  -i $DeviceIp -p 3232 -I $pcIp -P 3233 -a $pw `
  -f "$root\.pio\build\esp32s3\firmware.bin"
