# Survive Royale - cold-start the app, report launch time, dump this run's log.
#   scripts\run.ps1                 force-stop, clear logcat, start, wait, print log
#   scripts\run.ps1 -Wait 8         seconds to wait before dumping the log
#   scripts\run.ps1 -Warm           do not force-stop first (warm start)
param(
    [int]$Wait = 3,
    [switch]$Warm
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device

Invoke-Tool $Adb @('logcat', '-c')
$component = "$PackageName/$ActivityName"
$startArgs = @('shell', 'am', 'start', '-W')
if (-not $Warm) { $startArgs += '-S' }              # -S: force-stop before starting (cold start)
$startArgs += @('-n', $component)

Write-Host "== am start $component"
$out = Get-ToolOutput $Adb $startArgs
$out | ForEach-Object { Write-Host "  $_" }
$total = ($out | Select-String -Pattern 'TotalTime:\s*(\d+)' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Select-Object -First 1)
if ($total) { Write-Host ("COLD START (am TotalTime): {0} ms" -f $total) }

Start-Sleep -Seconds $Wait
Write-Host "== logcat ($LogTag + crashes)"
Invoke-Tool $Adb @('logcat', '-d', '-v', 'time', '-s', "${LogTag}:V", "${PerfTag}:V", 'AndroidRuntime:E', 'DEBUG:V', 'libc:F')
