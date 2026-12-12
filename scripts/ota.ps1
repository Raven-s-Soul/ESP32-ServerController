# OTA update for server-ctl: build, then push firmware over WiFi.
# Usage:  .\scripts\ota.ps1 <ESP32-IP>      (e.g. .\scripts\ota.ps1 192.168.1.50)
# Prompts for the OTA password (the one in include/config.h).
param([Parameter(Mandatory)][string]$DeviceIp)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

& "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe" run
if ($LASTEXITCODE -ne 0) { Write-Error "build failed"; exit 1 }

# our LAN IP: the ESP32 connects BACK to us for the transfer
$pcIp = (Get-NetIPAddress -AddressFamily IPv4 |
         Where-Object { $_.IPAddress -notlike "169.254.*" -and $_.IPAddress -ne $DeviceIp } |
         Select-Object -First 1).IPAddress
if (-not $pcIp) { Write-Error "no usable IPv4 address found on this PC"; exit 1 }

$pw = Read-Host "OTA password"
& "$env:USERPROFILE\.platformio\penv\Scripts\python.exe" `
  "$env:USERPROFILE\.platformio\packages\framework-arduinoespressif32\tools\espota.py" `
  -i $DeviceIp -p 3232 -I $pcIp -P 3233 -a $pw `
  -f "$root\.pio\build\esp32s3\firmware.bin"
