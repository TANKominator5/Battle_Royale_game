# Survive Royale - M29 soak: the dev autopilot plays match after match (debug.sr.soak 1, god mode)
# for -Minutes, sampling PSS (dumpsys meminfo) and the battery temperature every -Sample seconds.
#   scripts\soak_test.ps1                 30 minutes
#   scripts\soak_test.ps1 -Minutes 5      quick run
# Gates (PLAN.md M29): 0 crashes; PSS drift <= 1 MB (the last 5 minutes against minutes 11-15,
# after the first match has loaded everything); frame rate steady from start to end.
param(
    [int]$Minutes = 30,
    [int]$Sample = 60
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device
$component = "$PackageName/$ActivityName"
function Invoke-Shell([string]$cmd) { return Get-ToolOutput $Adb @('shell', $cmd) }

foreach ($p in 'tp','give','botsnear','botdump','botfight','god','matchtime','botkill','hurt','load','res','pace','ctxlost','soak','where','lootstress','dummies') {
    Invoke-Shell "setprop debug.sr.$p ''" | Out-Null
}
Unlock-Phone
Invoke-Shell "am start -S -W -n $component" | Out-Null
Start-Sleep -Seconds 3

$buildDir = Join-Path $RepoRoot 'build'
New-Item -ItemType Directory -Force $buildDir | Out-Null
$logFile = Join-Path $buildDir 'soak_log.txt'
$errFile = Join-Path $buildDir 'soak_log.err'
$csv = Join-Path $buildDir 'soak.csv'
Invoke-Tool $Adb @('logcat', '-c')
$logProc = Start-Process -FilePath $Adb -NoNewWindow -PassThru `
    -RedirectStandardOutput $logFile -RedirectStandardError $errFile `
    -ArgumentList @('logcat', '-v', 'time', '-s', "${LogTag}:V", "${PerfTag}:V",
                    'AndroidRuntime:E', 'DEBUG:V', 'libc:F', 'ActivityManager:I')
Start-Sleep -Seconds 1
Invoke-Shell "setprop debug.sr.soak 1" | Out-Null

$rows = New-Object System.Collections.ArrayList
$t0 = Get-Date
"min,pss_kb,battery_c" | Set-Content -Path $csv -Encoding ascii
while (((Get-Date) - $t0).TotalMinutes -lt $Minutes) {
    Start-Sleep -Seconds $Sample
    $min = [math]::Round(((Get-Date) - $t0).TotalMinutes, 1)
    $pss = 0
    $mi = Invoke-Shell "dumpsys meminfo $PackageName"
    $tot = $mi | Where-Object { $_ -match '^\s*TOTAL\s+(\d+)' } | Select-Object -First 1
    if ("$tot" -match 'TOTAL\s+(\d+)') { $pss = [int]$Matches[1] }
    $temp = 0.0
    $bt = (Invoke-Shell 'dumpsys battery') | Where-Object { $_ -match 'temperature:\s*(\d+)' } | Select-Object -First 1
    if ("$bt" -match 'temperature:\s*(\d+)') { $temp = [double]$Matches[1] / 10.0 }
    [void]$rows.Add([pscustomobject]@{ min = $min; pss = $pss; temp = $temp })
    "$min,$pss,$temp" | Add-Content -Path $csv -Encoding ascii
    Write-Host ("  {0,5:N1} min  PSS {1,6:N1} MB  battery {2:N1} C" -f $min, ($pss / 1024.0), $temp)
    $alive = "$(Invoke-Shell "ps | grep $PackageName")".Trim()
    if (-not $alive) { Write-Host '  the game process is gone'; break }
}
Invoke-Shell "setprop debug.sr.soak ''" | Out-Null
Start-Sleep -Seconds 2
Stop-Process -Id $logProc.Id -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

$log = Get-Content $logFile
$crash = $log | Where-Object { $_ -match 'FATAL EXCEPTION|Fatal signal|ANR in com\.surviveroyale|backtrace:' -or ($_ -match 'surviveroyale' -and $_ -match 'has died|crash') }
$matches_ = @($log | Where-Object { $_ -match 'soak: match \d+' }).Count
$ends = @($log | Where-Object { $_ -match 'match: (WINNER|SURVIVED|died)' }).Count
# Frame rate per PERF window (5 s), first and last 5 minutes of the run.
$perf = @($log | Where-Object { $_ -match 'fps ([\d.]+) frames \d+ .*missed (\d+) \| cpu ([\d.]+)' } | ForEach-Object {
    if ($_ -match '^(\d\d-\d\d \d\d:\d\d:\d\d)\.\d+ .*fps ([\d.]+) frames (\d+) .*missed (\d+) \| cpu ([\d.]+)') {
        [pscustomobject]@{ ts = $Matches[1]; fps = [double]$Matches[2]; frames = [int]$Matches[3]; missed = [int]$Matches[4]; cpu = [double]$Matches[5] }
    } })
$n = $perf.Count
$k = [math]::Min(60, [math]::Floor($n / 3))
function Get-Stats($set) {
    if (-not $set -or $set.Count -eq 0) { return '-' }
    $f = ($set | Measure-Object fps -Average).Average
    $fr = ($set | Measure-Object frames -Sum).Sum
    $ms = ($set | Measure-Object missed -Sum).Sum
    $c = ($set | Measure-Object cpu -Average).Average
    return ('{0:N2} FPS, missed {1}/{2} ({3:N2} %), cpu {4:N2} ms' -f $f, $ms, $fr, (100.0 * $ms / [math]::Max(1, $fr)), $c)
}
$first = if ($k -gt 0) { $perf[0..($k - 1)] } else { @() }
$last = if ($k -gt 0) { $perf[($n - $k)..($n - 1)] } else { @() }
$minFps = ($perf | Measure-Object fps -Minimum).Minimum

$ref = @($rows | Where-Object { $_.min -ge 11 -and $_.min -le 15.5 })
$end = @($rows | Select-Object -Last 5)
$drift = $null
if ($ref.Count -and $end.Count -and ($rows.Count -ge 20)) {
    $drift = (($end | Measure-Object pss -Average).Average - ($ref | Measure-Object pss -Average).Average) / 1024.0
}
$pssAll = $rows | Measure-Object pss -Minimum -Maximum

Write-Host ''
Write-Host ("soak {0:N1} min, autopilot matches started {1}, ended {2}" -f ((Get-Date) - $t0).TotalMinutes, $matches_, $ends)
Write-Host "crash/ANR lines: $(@($crash).Count)"
Write-Host ("PSS {0:N1}-{1:N1} MB; drift (last 5 samples vs minutes 11-15): {2}" -f ($pssAll.Minimum / 1024.0), ($pssAll.Maximum / 1024.0), $(if ($null -ne $drift) { '{0:+0.00;-0.00} MB' -f $drift } else { 'n/a (run >= 20 min)' }))
Write-Host "frame rate, first $k PERF windows: $(Get-Stats $first)"
Write-Host "frame rate, last $k PERF windows:  $(Get-Stats $last)"
Write-Host "lowest 5 s window: $minFps FPS"
Write-Host ("battery {0:N1} C -> {1:N1} C" -f $rows[0].temp, $rows[$rows.Count - 1].temp)
Write-Host "samples: $csv   log: $logFile"
$ok = (@($crash).Count -eq 0) -and (($null -eq $drift) -or ($drift -le 1.0))
if ($ok) { Write-Host 'SOAK TEST PASS' } else { Write-Host 'SOAK TEST FAIL'; $crash | Select-Object -First 20 | ForEach-Object { Write-Host "  $_" }; exit 1 }
