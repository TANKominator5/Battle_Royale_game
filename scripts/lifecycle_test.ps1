# Survive Royale - lifecycle stress test over adb (no touch needed).
#   scripts\lifecycle_test.ps1               10 home/return + 10 screen off/on + back/relaunch
#   scripts\lifecycle_test.ps1 -Cycles 30    longer run
# Pass criteria: no crash/ANR/fatal signal, the app ends resumed + focused,
# and it renders at full rate again after the last resume.
# Screen-off cycles use KEYCODE_POWER; Unlock-Phone (env.ps1) wakes the screen
# and dismisses a non-secure keyguard only when it is actually shown.
param(
    [int]$Cycles = 10
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device

$component = "$PackageName/$ActivityName"
function Invoke-Shell([string]$cmd) { return Get-ToolOutput $Adb @('shell', $cmd) }
function Start-App { Invoke-Shell "am start -n $component" | Out-Null }

Unlock-Phone
Invoke-Shell "am start -S -W -n $component" | Out-Null
Start-Sleep -Seconds 2

# The phone's logcat ring buffer is only 256 KB and wraps during this test, so
# stream the relevant tags to a file for the whole run instead.
$buildDir = Join-Path $RepoRoot 'build'
New-Item -ItemType Directory -Force $buildDir | Out-Null
$logFile = Join-Path $buildDir 'lifecycle_log.txt'
$errFile = Join-Path $buildDir 'lifecycle_log.err'
Invoke-Tool $Adb @('logcat', '-c')
$logProc = Start-Process -FilePath $Adb -NoNewWindow -PassThru `
    -RedirectStandardOutput $logFile -RedirectStandardError $errFile `
    -ArgumentList @('logcat', '-v', 'brief', '-s', "${LogTag}:V", "${PerfTag}:V",
                    'AndroidRuntime:E', 'DEBUG:V', 'libc:F', 'ActivityManager:I')
Start-Sleep -Seconds 1

Write-Host "== $Cycles x home / return"
for ($i = 0; $i -lt $Cycles; $i++) {
    Invoke-Shell 'input keyevent 3' | Out-Null
    Start-Sleep -Milliseconds 900
    Start-App
    Start-Sleep -Milliseconds 1200
}

Write-Host "== $Cycles x screen off / on"
for ($i = 0; $i -lt $Cycles; $i++) {
    Invoke-Shell 'input keyevent 26' | Out-Null      # power off
    Start-Sleep -Milliseconds 1500
    Unlock-Phone                                      # power on (+ keyguard if shown)
    Start-Sleep -Milliseconds 1200
}

Write-Host '== back (finish) + relaunch in the same process'
Invoke-Shell 'input keyevent 4' | Out-Null
Start-Sleep -Seconds 2
Start-App
Start-Sleep -Seconds 2

# Let at least one full perf window run after the final resume.
Start-Sleep -Seconds 7
Stop-Process -Id $logProc.Id -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

$log = Get-Content $logFile
# brief format pads short tags: "I/SRPerf  ( 123): ..."
$ours = $log | Where-Object { $_ -match "/${LogTag}\s*\(|/${PerfTag}\s*\(" }
$crash = $log | Where-Object { $_ -match 'FATAL EXCEPTION|Fatal signal|ANR in com\.surviveroyale|backtrace:' -or ($_ -match 'surviveroyale' -and $_ -match 'has died|crash') }

$count = @{}
foreach ($c in @('INIT_WINDOW', 'TERM_WINDOW', 'PAUSE', 'RESUME', 'GAINED_FOCUS', 'LOST_FOCUS', 'DESTROY')) {
    $count[$c] = @($ours | Where-Object { $_ -match "cmd $c " }).Count
}
$surfaces = @($ours | Where-Object { $_ -match 'surface \d+x\d+ \(requested' }).Count
$eglErrors = @($ours | Where-Object { $_ -match 'failed|context lost' }).Count
$lastPerf = $ours | Where-Object { $_ -match "/${PerfTag}\s*\(" -and $_ -match 'fps \d' } | Select-Object -Last 1
$focus = (Invoke-Shell 'dumpsys window windows') | Where-Object { $_ -match 'mCurrentFocus' } | Select-Object -First 1

Write-Host ''
Write-Host ('lifecycle commands: ' + (($count.GetEnumerator() | Sort-Object Name | ForEach-Object { "$($_.Name)=$($_.Value)" }) -join ' '))
Write-Host "EGL surfaces created: $surfaces   EGL/GL errors logged: $eglErrors"
Write-Host "crash/ANR lines: $(@($crash).Count)"
Write-Host "focus: $("$focus".Trim())"
Write-Host "last perf: $lastPerf"
Write-Host "full log: $logFile"
& "$PSScriptRoot\perf.ps1" | Select-Object -Last 1

$fps = 0.0
if ($lastPerf -match 'fps ([\d.]+)') { $fps = [double]$Matches[1] }
# Note: PowerShell -and/-or share one precedence level; keep the parentheses.
$rateOk = ($fps -gt 50) -or (($fps -gt 25) -and ("$lastPerf" -match 'pace half'))
$ok = (@($crash).Count -eq 0) -and ("$focus" -match [regex]::Escape($PackageName)) -and $rateOk
Write-Host ''
if ($ok) { Write-Host 'LIFECYCLE TEST PASS' } else { Write-Host 'LIFECYCLE TEST FAIL'; if ($crash) { $crash | Select-Object -First 20 | ForEach-Object { Write-Host "  $_" } }; exit 1 }
