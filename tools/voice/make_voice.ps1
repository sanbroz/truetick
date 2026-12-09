# Builds src/voice_clips.h (spoken help) from tools\voice\lines.txt with a Windows speech voice.
# Each line is rendered at 11025 Hz, 16-bit mono (the word timings used for cuts are right at this rate), then
# make_voice.py trims, resamples to 8000 Hz, normalises and packs it as 4-bit IMA ADPCM (about 4 KB per second).
#   .\tools\voice\make_voice.ps1                 voice: Microsoft Zira Desktop
#   .\tools\voice\make_voice.ps1 -Voice 'Microsoft David Desktop'
param([string]$Voice = 'Microsoft Zira Desktop', [int]$Rate = -1)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Speech
$here = $PSScriptRoot
$wavs = Join-Path $here 'wav'
New-Item -ItemType Directory -Force $wavs | Out-Null
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(11025, [System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, [System.Speech.AudioFormat.AudioChannel]::Mono)
$s = New-Object System.Speech.Synthesis.SpeechSynthesizer
$s.SelectVoice($Voice)
$s.Rate = $Rate
# A line may mark the part to keep with braces: "QPAST|{It's quarter past} seven." The whole sentence is
# spoken (so the kept words have their natural intonation) and make_voice.py cuts it at the word starts
# the voice reports, written to <id>.cut as "start_ms end_ms" (end -1 = to the end).
$global:words = @()
$s.add_SpeakProgress({ param($o, $e) $global:words += , @($e.CharacterPosition, $e.AudioPosition.TotalMilliseconds) })
foreach ($line in Get-Content (Join-Path $here 'lines.txt')) {
  if ($line -match '^\s*(#|$)') { continue }
  $id, $text = $line -split '\|', 2
  $a = $text.IndexOf('{'); $b = $text.IndexOf('}')
  $plain = $text -replace '[{}]', ''
  $global:words = @()
  $s.SetOutputToWaveFile((Join-Path $wavs "$id.wav"), $fmt)
  $s.Speak($plain)
  $s.SetOutputToNull()
  $cut = Join-Path $wavs "$id.cut"
  if ($a -ge 0 -and $b -gt $a) {
    $end = $b - 1                                              # span end in the plain text
    $start = if ($a -eq 0) { 0 } else { ($global:words | Where-Object { $_[0] -ge $a } | Select-Object -First 1)[1] }
    $next = $global:words | Where-Object { $_[0] -ge $end } | Select-Object -First 1
    $stop = if ($next) { $next[1] } else { -1 }
    "$start $stop" | Set-Content $cut
  } elseif (Test-Path $cut) { Remove-Item $cut }
}
$s.SetOutputToNull()
$s.Dispose()
python (Join-Path $here 'make_voice.py') (Join-Path $here 'lines.txt') $wavs (Join-Path $here '..\..\src\voice_clips.h')
if ($LASTEXITCODE -ne 0) { throw 'make_voice.py failed' }
