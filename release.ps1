# Build TrueTick release firmware for upload to a GitHub release.
#
#   .\release.ps1 4.2.0
#
# Builds the one firmware for every board and saves it as release\truetick-std.bin, plus copies named
# truetick-nodiv.bin, -xtal.bin and -tbeam.bin: clocks on older per-board firmware look for those names.
# Then create a GitHub release with tag v4.2.0 and attach the files (web page or `gh release create`).
# Clocks with "Update automatically" on install it within a day; others via Firmware > Check for updates.
param([Parameter(Mandatory = $true)][string]$Version)

$ErrorActionPreference = 'Stop'
$pio = Join-Path $env:USERPROFILE '.platformio\penv\Scripts\pio.exe'
$out = Join-Path $PSScriptRoot 'release'
New-Item -ItemType Directory -Force $out | Out-Null

$env:FW_VERSION = $Version.TrimStart('v')
try {
  & $pio run -e espclock4
  if ($LASTEXITCODE -ne 0) { throw "Build failed" }
  # The image must fit its app partition (min_spiffs.csv: 0x1E0000). PlatformIO's "Flash:" percentage doesn't
  # count the whole file: an image a little too big still builds, then the bootloader rejects it (boot loop).
  $bin = Get-Item (Join-Path $PSScriptRoot ".pio\build\espclock4\firmware.bin")
  if ($bin.Length -gt 0x1E0000) { throw "firmware.bin is $($bin.Length) bytes: over the 1966080-byte app partition" }
  Write-Host ("firmware.bin: {0:N0} bytes, {1:N0} free in the app partition" -f $bin.Length, (0x1E0000 - $bin.Length))
  foreach ($asset in @('truetick-std.bin', 'truetick-nodiv.bin', 'truetick-xtal.bin', 'truetick-tbeam.bin')) {
    Copy-Item (Join-Path $PSScriptRoot ".pio\build\espclock4\firmware.bin") (Join-Path $out $asset) -Force
  }
} finally {
  Remove-Item Env:FW_VERSION -ErrorAction SilentlyContinue
}

Write-Host ""
Write-Host "Built v$($env:FW_VERSION ?? $Version.TrimStart('v')):" -ForegroundColor Green
Get-ChildItem $out -Filter 'truetick-*.bin' | ForEach-Object { Write-Host ("  {0}  {1:N0} bytes" -f $_.FullName, $_.Length) }
Write-Host ""
Write-Host "Next: create GitHub release v$($Version.TrimStart('v')) and attach the files, e.g."
Write-Host "  gh release create v$($Version.TrimStart('v')) release\truetick-std.bin release\truetick-nodiv.bin release\truetick-xtal.bin release\truetick-tbeam.bin --title 'TrueTick $($Version.TrimStart('v'))'"
