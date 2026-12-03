# Flash TrueTick over USB. Finds the clock's port by its USB-serial chip, so there's no COM number to type:
#   CP210x (Silicon Labs: T-Beam, DevKitC), CH340 / CH9102 (WCH: most low-cost ESP32 boards), FTDI.
# The same firmware runs on every board; it finds the board itself at power-on.
#
#   .\flash.ps1                 build and flash the release firmware
#   .\flash.ps1 -Env espclock4-test   another build (serial debug output, 60 s settings window)
#   .\flash.ps1 -Port COM7      use this port (when several boards are plugged in)
#   .\flash.ps1 -List           only show the ports found
#
# Before flashing a running clock, open its settings page and press Save (or press the config button):
# the clock saves where its hands are, so it doesn't lose them when the USB flash resets it.
param([string]$Env = 'espclock4', [string]$Port = '', [switch]$List)

$ErrorActionPreference = 'Stop'
$chips = @{
  'VID_10C4&PID_EA60' = 'CP210x (Silicon Labs)'
  'VID_10C4&PID_EA70' = 'CP2105 (Silicon Labs)'
  'VID_1A86&PID_7523' = 'CH340 (WCH)'
  'VID_1A86&PID_55D4' = 'CH9102 (WCH)'
  'VID_1A86&PID_7522' = 'CH340K (WCH)'
  'VID_0403&PID_6001' = 'FT232 (FTDI)'
  'VID_0403&PID_6010' = 'FT2232 (FTDI)'
  'VID_303A&PID_1001' = 'ESP32 native USB (not usable: this firmware needs an original ESP32)'
}
$found = @()
foreach ($d in Get-CimInstance Win32_PnPEntity -Filter "Name LIKE '%(COM%'") {
  if ($d.Name -notmatch '\((COM\d+)\)') { continue }
  $com = $Matches[1]
  foreach ($k in $chips.Keys) {
    if ($d.DeviceID -like "*$k*") { $found += [pscustomobject]@{ Port = $com; Chip = $chips[$k]; Name = $d.Name } }
  }
}
if ($found.Count -eq 0) { Write-Host 'No ESP32 USB-serial port found. Is the board plugged in, with a data cable and its driver installed?' -ForegroundColor Yellow }
else { $found | Format-Table Port, Chip, Name -AutoSize | Out-Host }
if ($List) { return }

if (-not $Port) {
  $usable = @($found | Where-Object { $_.Chip -notlike 'ESP32 native*' })
  if ($usable.Count -eq 0) { throw 'Nothing to flash.' }
  if ($usable.Count -gt 1) { throw "Several boards found: choose one with -Port ($($usable.Port -join ', '))." }
  $Port = $usable[0].Port
}
$pio = Join-Path $env:USERPROFILE '.platformio\penv\Scripts\pio.exe'
Write-Host "Flashing $Env to $Port" -ForegroundColor Green
& $pio run -d $PSScriptRoot -e $Env -t upload --upload-port $Port
if ($LASTEXITCODE -ne 0) { throw 'Flashing failed' }
