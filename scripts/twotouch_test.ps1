# Survive Royale - 2-touch rule check (M19, PLAN.md section 9: every gameplay
# action works with <= 2 simultaneous touches; the Lava A3 tracks only 2).
# Injects scripted two-finger gestures with tools/touch_inject ("two" mode)
# and checks the player state the dev build logs (debug.sr.where).
#   scripts\twotouch_test.ps1
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Toolchain -NeedDevice

$toolDir = Join-Path $RepoRoot 'tools\touch_inject'
$outDir  = Join-Path $RepoRoot 'build\tools'
$fwd = { param($p) $p -replace '\\', '/' }
Invoke-Tool $NdkBuild @(
    "NDK_PROJECT_PATH=$(& $fwd $toolDir)",
    "APP_BUILD_SCRIPT=$(& $fwd (Join-Path $toolDir 'jni\Android.mk'))",
    "NDK_APPLICATION_MK=$(& $fwd (Join-Path $toolDir 'jni\Application.mk'))",
    "NDK_OUT=$(& $fwd (Join-Path $outDir 'obj'))",
    "NDK_LIBS_OUT=$(& $fwd $outDir)",
    '-j4') | Out-Null
Invoke-Tool $Adb @('push', (Join-Path $outDir 'armeabi-v7a\touch_inject'), '/data/local/tmp/touch_inject') | Out-Null
Get-ToolOutput $Adb @('shell', 'chmod 755 /data/local/tmp/touch_inject') | Out-Null
$dev = $null; $cur = $null
foreach ($l in (Get-ToolOutput $Adb @('shell', 'getevent -pl'))) {
    if ("$l" -match 'add device \d+: (\S+)') { $cur = $Matches[1] }
    if ("$l" -match 'ABS_MT_POSITION_X' -and $cur) { $dev = $cur; break }
}
if (-not $dev) { throw 'no multitouch device found' }

Unlock-Phone
Get-ToolOutput $Adb @('shell', "am start -S -W -n $PackageName/$ActivityName") | Out-Null
Start-Sleep -Seconds 5
$script:n = 0
$script:tag = 'r' + (Get-Random -Minimum 10000 -Maximum 99999)   # unique per run: never match a stale log line
Get-ToolOutput $Adb @('logcat', '-c') | Out-Null
function Get-State {
    $script:n++
    Get-ToolOutput $Adb @('shell', "setprop debug.sr.where $($script:tag)s$($script:n)") | Out-Null
    $line = $null
    for ($t = 0; ($t -lt 12) -and (-not $line); $t++) {          # dev props are polled about once a second
        Start-Sleep -Milliseconds 300
        $line = Get-ToolOutput $Adb @('logcat', '-d', '-s', "${LogTag}:V") | Where-Object { $_ -match "where $($script:tag)s$($script:n):" } | Select-Object -Last 1
    }
    if ("$line" -match 'pos ([\d.-]+) ([\d.-]+) ([\d.-]+) yaw ([\d.-]+) pitch ([\d.-]+) ground (\d) crouch (\d) sprint (\d) jumps (\d+) inv (\d)') {
        return [pscustomobject]@{ X = [float]$Matches[1]; Y = [float]$Matches[2]; Z = [float]$Matches[3]; Yaw = [float]$Matches[4];
            Crouch = [int]$Matches[7]; Sprint = [int]$Matches[8]; Jumps = [int]$Matches[9]; Inv = [int]$Matches[10] }
    }
    throw "no state line: $line"
}
function Two([int[]]$v, [int]$ms, [int]$on, [int]$off) {
    $a = @('shell', "/data/local/tmp/touch_inject $dev two $($v -join ' ') $ms $on $off")
    Get-ToolOutput $Adb $a | Out-Null
    Start-Sleep -Milliseconds 400
}
function Reset-Spot([string]$at = '500 500 0') {
    Get-ToolOutput $Adb @('shell', "setprop debug.sr.tp ''") | Out-Null; Start-Sleep 1.3   # let the game see the change
    Get-ToolOutput $Adb @('shell', "setprop debug.sr.tp '$at'") | Out-Null; Start-Sleep 1.5
}
Get-ToolOutput $Adb @('shell', "setprop debug.sr.god 1") | Out-Null      # the hunting bots (user) must not kill the test player
$fail = 0
function Check([bool]$ok, [string]$what, [string]$detail) {
    Write-Host ("  {0,-46} {1}  ({2})" -f $what, ($(if ($ok) { 'PASS' } else { 'FAIL' })), $detail)
    if (-not $ok) { $script:fail++ }
}
Write-Host "== 2-touch gestures on $dev"

# 1. move (left stick forward) + look (right drag)
Reset-Spot; $s0 = Get-State
Two @(150, 370, 150, 315, 560, 200, 700, 200) 1500 300 1300
$s1 = Get-State
$moved = [math]::Sqrt(($s1.X - $s0.X) * ($s1.X - $s0.X) + ($s1.Z - $s0.Z) * ($s1.Z - $s0.Z))
Check (($moved -gt 2.0) -and ([math]::Abs($s1.Yaw - $s0.Yaw) -gt 10)) 'move + look' ("moved {0:N1} m, yaw {1:N0} -> {2:N0}" -f $moved, $s0.Yaw, $s1.Yaw)

# 2. move + FIRE held and dragged (aim while shooting)
Reset-Spot; $s0 = Get-State
Two @(150, 370, 150, 315, 752, 318, 700, 300) 1500 300 1300
$s1 = Get-State
$moved = [math]::Sqrt(($s1.X - $s0.X) * ($s1.X - $s0.X) + ($s1.Z - $s0.Z) * ($s1.Z - $s0.Z))
Check (($moved -gt 2.0) -and ([math]::Abs($s1.Yaw - $s0.Yaw) -gt 5)) 'move + fire-drag (look)' ("moved {0:N1} m, yaw {1:N0} -> {2:N0}" -f $moved, $s0.Yaw, $s1.Yaw)

# 3. move + JUMP tap
Reset-Spot; $s0 = Get-State
Two @(150, 370, 150, 315, 790, 428, 790, 428) 1200 500 600
$s1 = Get-State
Check (($s1.Jumps -gt $s0.Jumps)) 'move + jump' ("jumps {0} -> {1}" -f $s0.Jumps, $s1.Jumps)

# 4. sprint lock (one finger), then look + fire with two fingers while it runs
Reset-Spot
Two @(150, 370, 150, 205, 150, 370, 150, 370) 900 0 0
$s0 = Get-State
Two @(560, 200, 680, 200, 752, 318, 752, 318) 1200 200 1000
$s1 = Get-State
$moved = [math]::Sqrt(($s1.X - $s0.X) * ($s1.X - $s0.X) + ($s1.Z - $s0.Z) * ($s1.Z - $s0.Z))
# FIRE with empty hands throws a punch (user after milestone 3), which ends the sprint lock like firing a gun does:
# both fingers registered = the view turned and the lock ended.
Check (($s0.Sprint -eq 1) -and ($s1.Sprint -eq 0) -and ([math]::Abs($s1.Yaw - $s0.Yaw) -gt 10)) 'sprint lock + look + fire' ("sprint {0} -> {1}, moved {2:N1} m, yaw {3:N0} -> {4:N0}" -f $s0.Sprint, $s1.Sprint, $moved, $s0.Yaw, $s1.Yaw)
Two @(150, 370, 150, 370, 150, 370, 150, 370) 150 0 0        # touch the stick: unlock

# 5. move + CROUCH tap, then CROUCH again
Reset-Spot; $s0 = Get-State
Two @(150, 370, 150, 330, 812, 236, 812, 236) 1000 400 500
$s1 = Get-State
Two @(150, 370, 150, 370, 812, 236, 812, 236) 600 200 300
$s2 = Get-State
Check (($s1.Crouch -eq 1) -and ($s2.Crouch -eq 0)) 'move + crouch toggle' ("crouch {0} -> {1} -> {2}" -f $s0.Crouch, $s1.Crouch, $s2.Crouch)

# 5b. CROUCH while sprint locked: crouched and still moving, slower; CROUCH again sprints on (user)
function Get-Speed {                                          # m/s between two state reads (the read delay is about equal)
    $p0 = Get-State; $w = [Diagnostics.Stopwatch]::StartNew(); Start-Sleep -Milliseconds 700
    $p1 = Get-State; $sec = $w.Elapsed.TotalSeconds
    $p1 | Add-Member Speed ([math]::Sqrt(($p1.X - $p0.X) * ($p1.X - $p0.X) + ($p1.Z - $p0.Z) * ($p1.Z - $p0.Z)) / $sec) -PassThru
}
Reset-Spot '700 400 0'                                        # 75 m of open ground ahead (500 500 runs into the lake)
Two @(150, 370, 150, 205, 150, 370, 150, 370) 900 0 0
Two @(812, 236, 812, 236, 812, 236, 812, 236) 120 0 0
$s1 = Get-Speed
Two @(812, 236, 812, 236, 812, 236, 812, 236) 120 0 0
$s2 = Get-Speed
Check (($s1.Crouch -eq 1) -and ($s1.Sprint -eq 1) -and ($s1.Speed -gt 1.5) -and ($s1.Speed -lt 3.8)) 'sprint lock + crouch' ("crouch {0}, lock {1}, about {2:N1} m/s" -f $s1.Crouch, $s1.Sprint, $s1.Speed)
Check (($s2.Crouch -eq 0) -and ($s2.Sprint -eq 1) -and ($s2.Speed -gt 4.5)) 'sprint lock + stand up again' ("crouch {0}, lock {1}, about {2:N1} m/s" -f $s2.Crouch, $s2.Sprint, $s2.Speed)
Two @(150, 370, 150, 370, 150, 370, 150, 370) 150 0 0        # touch the stick: unlock

# 6. move while the inventory is open (BAG tap, then stick)
Reset-Spot; $s0 = Get-State
Two @(150, 370, 150, 315, 44, 436, 44, 436) 1200 100 200
$s1 = Get-State
$moved = [math]::Sqrt(($s1.X - $s0.X) * ($s1.X - $s0.X) + ($s1.Z - $s0.Z) * ($s1.Z - $s0.Z))
Check (($s1.Inv -eq 1) -and ($moved -gt 1.5)) 'move + open inventory' ("inv {0}, moved {1:N1} m" -f $s1.Inv, $moved)
Two @(44, 436, 44, 436, 44, 436, 44, 436) 120 0 0            # close it again (BAG: bottom-left corner since the user moved it)

Get-ToolOutput $Adb @('shell', "setprop debug.sr.tp ''") | Out-Null
Get-ToolOutput $Adb @('shell', "setprop debug.sr.god ''") | Out-Null
if ($fail) { Write-Host "TWO-TOUCH TEST FAIL ($fail)"; exit 1 }
Write-Host 'TWO-TOUCH TEST PASS'
