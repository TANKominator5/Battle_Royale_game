# Survive Royale - M29 interruption test during a match (dev build, no touch needed).
#   scripts\interrupt_test.ps1               3 rounds of every interruption
#   scripts\interrupt_test.ps1 -Rounds 10
# Each round, in the ground phase of a match: home/return, screen off/on (lock screen),
# a dialer opened over the game (stands in for an incoming call), MENU, BACK and a forced
# GL context loss. (The notification shade cannot be opened over adb on the Lava A3: check by hand.) After each one the match must
# be paused, unchanged (same position, clock not advanced) and still drawing.
# Then: killed in the background (as the low-memory killer would) -> clean cold start
# with the settings kept, and BACK on the start screen -> relaunch in the same process.
param(
    [int]$Rounds = 3
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device

$component = "$PackageName/$ActivityName"
function Invoke-Shell([string]$cmd) { return Get-ToolOutput $Adb @('shell', $cmd) }
function Start-App { Invoke-Shell "am start -n $component" | Out-Null }
function Set-Prop([string]$k, [string]$v) {
    Invoke-Shell "setprop debug.sr.$k ''" | Out-Null
    Start-Sleep -Milliseconds 1100
    Invoke-Shell "setprop debug.sr.$k '$v'" | Out-Null
    Start-Sleep -Milliseconds 1300
}
$script:whereN = 0
function Get-Where {
    $script:whereN++
    Set-Prop 'where' "w$($script:whereN)"
    Start-Sleep -Milliseconds 400
    $line = Get-Content $logFile | Where-Object { $_ -match "where w$($script:whereN):" } | Select-Object -Last 1
    if ("$line" -match 'pos ([-\d.]+) [-\d.]+ ([-\d.]+) .* match (\d+) t ([\d.]+) paused (\d) hp (\d+) alive (\d+) ctx (\d+)') {
        return [pscustomobject]@{ x = [double]$Matches[1]; z = [double]$Matches[2]; match = [int]$Matches[3];
                                  t = [double]$Matches[4]; paused = [int]$Matches[5]; ctx = [int]$Matches[8] }
    }
    return $null
}

foreach ($p in 'tp','give','botsnear','botdump','botfight','god','matchtime','botkill','hurt','load','res','pace','ctxlost','soak','where') {
    Invoke-Shell "setprop debug.sr.$p ''" | Out-Null
}
Unlock-Phone
Invoke-Shell "am start -S -W -n $component" | Out-Null
Start-Sleep -Seconds 3

$buildDir = Join-Path $RepoRoot 'build'
New-Item -ItemType Directory -Force $buildDir | Out-Null
$logFile = Join-Path $buildDir 'interrupt_log.txt'
$errFile = Join-Path $buildDir 'interrupt_log.err'
Invoke-Tool $Adb @('logcat', '-c')
$logProc = Start-Process -FilePath $Adb -NoNewWindow -PassThru `
    -RedirectStandardOutput $logFile -RedirectStandardError $errFile `
    -ArgumentList @('logcat', '-v', 'brief', '-s', "${LogTag}:V", "${PerfTag}:V",
                    'AndroidRuntime:E', 'DEBUG:V', 'libc:F', 'ActivityManager:I')
Start-Sleep -Seconds 1

# Into a match: teleport to the ground phase, bots that cannot hurt the player.
Set-Prop 'god' '1'
Set-Prop 'tp' '789 722 90'
Start-Sleep -Seconds 3
$fails = New-Object System.Collections.ArrayList
$checks = 0
$ref = Get-Where
if (-not $ref -or $ref.match -ne 3) { [void]$fails.Add('not in the ground phase after the teleport') }

# Makes sure the match is running (not paused) before the next interruption.
function Set-Running {
    $w = Get-Where
    if ($w -and $w.paused -eq 1) { Invoke-Shell 'input keyevent 4' | Out-Null; Start-Sleep -Milliseconds 900; $w = Get-Where }
    return $w
}
# After an interruption: still the same match, paused, not moved, and the clock frozen at the
# moment of the pause (the t logged by "match: paused (...) at t X").
function Test-Paused([string]$what, $before, [string]$kind) {
    $w = Get-Where
    $script:checks++
    if (-not $w -or -not $before) { [void]$fails.Add("${what}: no state"); Write-Host "  $what : no state  FAIL"; return }
    $pl = Get-Content $logFile | Where-Object { $_ -match "match: paused \($kind\) at t ([\d.]+)" } | Select-Object -Last 1
    $tp = -1.0
    if ("$pl" -match 'at t ([\d.]+)') { $tp = [double]$Matches[1] }
    $moved = [math]::Abs($w.x - $before.x) + [math]::Abs($w.z - $before.z)
    $ok = ($w.match -eq 3) -and ($w.paused -eq 1) -and ($moved -lt 0.05) -and ($tp -ge $before.t) -and ([math]::Abs($w.t - $tp) -lt 0.05)
    Write-Host ("  {0,-26} paused {1} moved {2:N2} m  clock at pause {3:N2} s, now {4:N2} s  {5}" -f $what, $w.paused, $moved, $tp, $w.t, $(if ($ok) { 'ok' } else { 'FAIL' }))
    if (-not $ok) { [void]$fails.Add($what) }
}

for ($r = 1; $r -le $Rounds; $r++) {
    Write-Host "== round $r"
    $b = Set-Running
    Invoke-Shell 'input keyevent 3' | Out-Null; Start-Sleep -Seconds 2             # home
    Start-App; Start-Sleep -Seconds 2
    Test-Paused 'home / return' $b 'focus lost'

    $b = Set-Running
    Invoke-Shell 'input keyevent 26' | Out-Null; Start-Sleep -Seconds 2            # screen off
    Unlock-Phone; Start-Sleep -Seconds 2
    Test-Paused 'screen off / lock screen' $b 'focus lost'

    $b = Set-Running
    Invoke-Shell 'am start -a android.intent.action.DIAL' | Out-Null; Start-Sleep -Seconds 3   # "call" screen on top
    Invoke-Shell 'input keyevent 4' | Out-Null; Start-Sleep -Milliseconds 700
    Start-App; Start-Sleep -Seconds 2
    Test-Paused 'dialer on top (call)' $b 'focus lost'

    $b = Set-Running
    Invoke-Shell 'input keyevent 82' | Out-Null; Start-Sleep -Milliseconds 900     # MENU key
    Test-Paused 'MENU key' $b 'key'

    $b = Set-Running
    Invoke-Shell 'input keyevent 4' | Out-Null; Start-Sleep -Milliseconds 900      # BACK in a match
    Test-Paused 'BACK key' $b 'key'

    Set-Prop 'ctxlost' "r$r"; Start-Sleep -Seconds 1                              # GL context loss
    $w = Get-Where
    $checks++
    $ok = $w -and ($w.ctx -ge $r) -and ($w.match -eq 3)
    Write-Host ("  {0,-26} rebuilds {1}  {2}" -f 'GL context loss', $(if ($w) { $w.ctx } else { '?' }), $(if ($ok) { 'ok' } else { 'FAIL' }))
    if (-not $ok) { [void]$fails.Add("context loss $r") }
}
$perfLast = Get-Content $logFile | Where-Object { $_ -match "/${PerfTag}\s*\(" -and $_ -match 'fps \d' } | Select-Object -Last 1

Write-Host '== killed in the background (low-memory killer) -> cold start'
foreach ($p in 'tp','god','ctxlost','where') { Invoke-Shell "setprop debug.sr.$p ''" | Out-Null }
Invoke-Shell 'input keyevent 3' | Out-Null; Start-Sleep -Seconds 2
Invoke-Shell "am kill $PackageName" | Out-Null; Start-Sleep -Seconds 1
$pidAfterKill = "$(Invoke-Shell "ps | grep $PackageName")".Trim()
$checks++
if ($pidAfterKill) { [void]$fails.Add('process still alive after am kill') ; Write-Host '  process survived am kill: FAIL' } else { Write-Host '  process gone: ok' }
Start-App; Start-Sleep -Seconds 4
$cold = Get-Content $logFile | Where-Object { $_ -match 'settings: (loaded|defaults)' } | Select-Object -Last 1
$checks++
if ("$cold" -match 'settings: loaded') { Write-Host '  relaunch: settings loaded: ok' } else { [void]$fails.Add('settings not kept after the kill'); Write-Host "  relaunch: FAIL ($cold)" }

Write-Host '== BACK on the start screen -> finish, relaunch in the same process'
Invoke-Shell 'input keyevent 4' | Out-Null; Start-Sleep -Seconds 2
Start-App; Start-Sleep -Seconds 4
Stop-Process -Id $logProc.Id -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300
foreach ($p in 'tp','god','ctxlost','where') { Invoke-Shell "setprop debug.sr.$p ''" | Out-Null }

$log = Get-Content $logFile
$crash = $log | Where-Object { $_ -match 'FATAL EXCEPTION|Fatal signal|ANR in com\.surviveroyale|backtrace:' -or ($_ -match 'surviveroyale' -and $_ -match 'has died|crash') }
$rebuilds = @($log | Where-Object { $_ -match 'first frame ([\d.]+) ms after the loss' } | ForEach-Object { if ($_ -match 'first frame ([\d.]+) ms') { [double]$Matches[1] } })
$exits = @($log | Where-Object { $_ -match 'android_main exit' }).Count
$checks++
if ($exits -lt 1) { [void]$fails.Add('BACK on the start screen did not finish the activity') }
$focus = (Invoke-Shell 'dumpsys window windows') | Where-Object { $_ -match 'mCurrentFocus' } | Select-Object -First 1
$checks++
if (-not ("$focus" -match [regex]::Escape($PackageName))) { [void]$fails.Add('game not focused at the end') }

Write-Host ''
Write-Host "checks: $checks   failures: $($fails.Count)   crash/ANR lines: $(@($crash).Count)"
if ($rebuilds.Count) { Write-Host ("context rebuilds: {0}, first frame after the loss {1:N0}-{2:N0} ms" -f $rebuilds.Count, ($rebuilds | Measure-Object -Minimum).Minimum, ($rebuilds | Measure-Object -Maximum).Maximum) }
Write-Host "android_main exits (BACK / kill): $exits"
Write-Host "last perf in the match: $perfLast"
Write-Host "full log: $logFile"
if ((@($crash).Count -eq 0) -and ($fails.Count -eq 0)) { Write-Host 'INTERRUPT TEST PASS' }
else { Write-Host 'INTERRUPT TEST FAIL'; $fails | ForEach-Object { Write-Host "  $_" }; $crash | Select-Object -First 20 | ForEach-Object { Write-Host "  $_" }; exit 1 }
