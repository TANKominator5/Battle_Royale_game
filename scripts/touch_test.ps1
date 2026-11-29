# Survive Royale - multitouch stress test (M3 gate: no stuck pointers).
# Injects real multitouch gestures into the touchscreen's evdev node with the
# touch_inject tool (built here, pushed to /data/local/tmp, never in the APK),
# then checks the app's own input audit (SRPerf "input:" line).
#   scripts\touch_test.ps1                 100 random 1-5 finger cycles + 10-finger max test
#   scripts\touch_test.ps1 -Cycles 300 -Seed 7
# Pass: after all fingers lifted, active == 0 and downs == ups + cancels.
param(
    [int]$Cycles = 100,
    [int]$Seed = 0,
    [int]$MaxFingers = 10
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Toolchain -NeedDevice

if ($Seed -eq 0) { $Seed = Get-Random -Minimum 1 -Maximum 1000000 }
$toolDir = Join-Path $RepoRoot 'tools\touch_inject'
$outDir  = Join-Path $RepoRoot 'build\tools'
$fwd = { param($p) $p -replace '\\', '/' }

Write-Host '== build touch_inject'
Invoke-Tool $NdkBuild @(
    "NDK_PROJECT_PATH=$(& $fwd $toolDir)",
    "APP_BUILD_SCRIPT=$(& $fwd (Join-Path $toolDir 'jni\Android.mk'))",
    "NDK_APPLICATION_MK=$(& $fwd (Join-Path $toolDir 'jni\Application.mk'))",
    "NDK_OUT=$(& $fwd (Join-Path $outDir 'obj'))",
    "NDK_LIBS_OUT=$(& $fwd $outDir)",
    '-j4') | Out-Null
$bin = Join-Path $outDir 'armeabi-v7a\touch_inject'
Invoke-Tool $Adb @('push', $bin, '/data/local/tmp/touch_inject') | Out-Null
Get-ToolOutput $Adb @('shell', 'chmod 755 /data/local/tmp/touch_inject') | Out-Null

# Find the touchscreen: the event node that reports ABS_MT_POSITION_X.
$dev = $null; $cur = $null
foreach ($l in (Get-ToolOutput $Adb @('shell', 'getevent -pl'))) {
    if ("$l" -match 'add device \d+: (\S+)') { $cur = $Matches[1] }
    if ("$l" -match 'ABS_MT_POSITION_X' -and $cur) { $dev = $cur; break }
}
if (-not $dev) { throw 'no multitouch device found' }
Write-Host "== touchscreen: $dev"

function Get-InputAudit {
    $line = Get-ToolOutput $Adb @('logcat', '-d', '-s', "${PerfTag}:V") |
        Where-Object { $_ -match 'input: active' } | Select-Object -Last 1
    if ("$line" -match 'active (\d+) max (\d+) \| motion (\d+) downs (\d+) ups (\d+) cancels (\d+) stale (\d+) dropped (\d+)') {
        return [pscustomobject]@{ Active = [int]$Matches[1]; Max = [int]$Matches[2]; Motion = [int]$Matches[3];
            Downs = [int]$Matches[4]; Ups = [int]$Matches[5]; Cancels = [int]$Matches[6];
            Stale = [int]$Matches[7]; Dropped = [int]$Matches[8] }
    }
    return $null
}

# Fresh app process so the audit counters start at zero.
Unlock-Phone
Invoke-Tool $Adb @('logcat', '-c')
Get-ToolOutput $Adb @('shell', "am start -S -W -n $PackageName/$ActivityName") | Out-Null
Start-Sleep -Seconds 2

Write-Host "== $Cycles random gestures (seed $Seed)"
$sw = [Diagnostics.Stopwatch]::StartNew()
Get-ToolOutput $Adb @('shell', "/data/local/tmp/touch_inject $dev cycles $Cycles $Seed") | ForEach-Object { Write-Host "   $_" }
Write-Host ("   injected in {0:N1} s" -f $sw.Elapsed.TotalSeconds)
Start-Sleep -Seconds 6                     # let a 5 s PERF window log the audit
$a1 = Get-InputAudit

Write-Host "== $MaxFingers-finger hold"
Get-ToolOutput $Adb @('shell', "/data/local/tmp/touch_inject $dev max $MaxFingers") | ForEach-Object { Write-Host "   $_" }
Start-Sleep -Seconds 6
$a2 = Get-InputAudit

$crash = Get-ToolOutput $Adb @('logcat', '-d') | Where-Object { $_ -match 'FATAL EXCEPTION|Fatal signal|ANR in com\.surviveroyale' }
$focus = Get-ToolOutput $Adb @('shell', 'dumpsys window windows') | Where-Object { $_ -match 'mCurrentFocus' } | Select-Object -First 1

Write-Host ''
if (-not $a1 -or -not $a2) { Write-Host 'TOUCH TEST FAIL: no input audit line in the log'; exit 1 }
Write-Host ("after cycles : active {0}, max {1}, downs {2}, ups {3}, cancels {4}, stale {5}, dropped {6}, motion events {7}" -f `
    $a1.Active, $a1.Max, $a1.Downs, $a1.Ups, $a1.Cancels, $a1.Stale, $a1.Dropped, $a1.Motion)
Write-Host ("after max    : active {0}, max {1}, downs {2}, ups {3}, cancels {4}, stale {5}, dropped {6}" -f `
    $a2.Active, $a2.Max, $a2.Downs, $a2.Ups, $a2.Cancels, $a2.Stale, $a2.Dropped)
Write-Host "focus: $("$focus".Trim())"

$balanced = ($a2.Downs -eq ($a2.Ups + $a2.Cancels))
$ok = ($a1.Active -eq 0) -and ($a2.Active -eq 0) -and $balanced -and (@($crash).Count -eq 0) -and ("$focus" -match [regex]::Escape($PackageName))
if ($ok) { Write-Host "TOUCH TEST PASS (0 stuck pointers; max simultaneous seen: $($a2.Max))" }
else { Write-Host 'TOUCH TEST FAIL'; $crash | Select-Object -First 10 | ForEach-Object { Write-Host "  $_" }; exit 1 }
