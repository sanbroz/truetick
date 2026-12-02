# Build TrueTick release firmware for upload to a GitHub release.
#
#   .\release.ps1 4.2.0
#
# Produces release\truetick-std.bin, -nodiv.bin, -xtal.bin and -tbeam.bin stamped with the version.
# Then create a GitHub release with tag v4.2.0 and attach the files (web page or `gh release create`).
# Clocks with "Update automatically" on install it within a day; others via Firmware > Check for updates.
param([Parameter(Mandatory = $true)][string]$Version)

$ErrorActionPreference = 'Stop'
$pio = Join-Path $env:USERPROFILE '.platformio\penv\Scripts\pio.exe'
$out = Join-Path $PSScriptRoot 'release'
New-Item -ItemType Directory -Force $out | Out-Null

$env:FW_VERSION = $Version.TrimStart('v')
try {
  foreach ($build in @(@{ env = 'espclock4'; asset = 'truetick-std.bin' }, @{ env = 'espclock4-nodiv'; asset = 'truetick-nodiv.bin' }, @{ env = 'espclock4-xtal'; asset = 'truetick-xtal.bin' }, @{ env = 'espclock4-tbeam'; asset = 'truetick-tbeam.bin' })) {
    & $pio run -e $build.env
    if ($LASTEXITCODE -ne 0) { throw "Build $($build.env) failed" }
    Copy-Item (Join-Path $PSScriptRoot ".pio\build\$($build.env)\firmware.bin") (Join-Path $out $build.asset) -Force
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
