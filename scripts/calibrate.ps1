# Survive Royale - M4 calibration test: go/no-go measurements (dev build).
#   scripts\calibrate.ps1            full matrix (~5 min) + CPU micro-benchmarks
#   scripts\calibrate.ps1 -Soak 300  also a 300 s thermal soak at the default config
#   scripts\calibrate.ps1 -Quick     displayed-cadence section only
#
# Sections
#   A  displayed cadence (swap 1) at rising load: SurfaceFlinger present gaps
#   B  GPU time per frame, fence-timed (debug.sr.gputime): resolution x load
#   C  fill cost per full-screen textured layer (fence-timed) -> Mpixel/s
#   D  ETC1 vs RGB565 detail texture (4 fill layers amplify texture cost)
#   E  draw order: front-to-back vs back-to-front (early-Z benefit)
#   G  GPU headroom: extra full-screen layers until displayed frames miss
#      (includes SurfaceFlinger's own GPU composition, which fences can't see)
#   F  CPU micro-benchmarks (mat4, frustum, heightmap, perception rays, sim step)
# Note: swap interval 0 is NOT used for cost: on this driver it busy-waits and
# caps throughput near 85 FPS whatever the work (measured in M4).
param(
    [int]$Soak = 0,
    [switch]$Quick
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device

$layer = "$PackageName/$ActivityName"
$allKeys = @('res', 'swap', 'pace', 'load', 'ptime', 'scene', 'm4load', 'm4fill', 'm4tex', 'm4order', 'bench', 'gputime')

function Reset-Props { foreach ($k in $allKeys) { Set-DevProp $k '' } }

function Measure-Config([hashtable]$p, [switch]$Display) {
    foreach ($k in $p.Keys) { Set-DevProp $k "$($p[$k])" }
    Invoke-Tool $Adb @('logcat', '-c')
    Start-Sleep -Milliseconds 2000
    $sf = $null
    if ($Display) {
        Get-ToolOutput $Adb @('shell', "dumpsys SurfaceFlinger --latency-clear $layer") | Out-Null
        Start-Sleep -Milliseconds 5200
        $sf = Get-PresentStats
    } else {
        Start-Sleep -Milliseconds 5200
    }
    $perf = Get-LastPerf
    for ($i = 0; $i -lt 3 -and -not $perf; $i++) { Start-Sleep -Seconds 1; $perf = Get-LastPerf }
    return [pscustomobject]@{ Perf = $perf; Sf = $sf; Gpu = (Get-LastGpu) }
}

function Format-Gpu($g) { if ($g) { '{0,5:N2}/{1,5:N2}' -f $g.Avg, $g.Max } else { '      n/a' } }

Unlock-Phone
Reset-Props
Invoke-Tool $Adb @('shell', 'am', 'start', '-S', '-W', '-n', $layer) | Out-Null
Start-Sleep -Seconds 3

try {
    # ---------------- A. displayed cadence ----------------
    Write-Host "`n== A. Displayed cadence (swap 1), SurfaceFlinger present gaps 1/2/3/4+ vsyncs"
    Write-Host ('{0,-20} {1,8} {2,8} {3,7} {4,6} {5,6} {6,6} {7,-14} {8}' -f 'config', 'disp fps', 'app fps', 'p99 ms', 'cpu', 'sub', 'draws', 'gaps', 'tris')
    $aConfigs = @(
        @{ name = '640x360 load 100'; p = @{ res = '640x360'; m4load = 100 } },
        @{ name = '640x360 load 150'; p = @{ res = '640x360'; m4load = 150 } },
        @{ name = '640x360 load 200'; p = @{ res = '640x360'; m4load = 200 } },
        @{ name = 'native  load 100'; p = @{ res = 'native'; m4load = 100 } },
        @{ name = 'native  load 200'; p = @{ res = 'native'; m4load = 200 } }
    )
    foreach ($c in $aConfigs) {
        $r = Measure-Config $c.p -Display
        $pf = $r.Perf; $sf = $r.Sf
        Write-Host ('{0,-20} {1,8} {2,8:N1} {3,7:N1} {4,6:N2} {5,6:N2} {6,6} {7,-14} {8}' -f $c.name,
            $(if ($sf) { '{0:N2}' -f $sf.Fps } else { 'n/a' }), $pf.Fps, $pf.P99, $pf.Cpu, $pf.Sub, $pf.Draws,
            $(if ($sf) { $sf.Hist } else { 'n/a' }), $pf.Tris)
    }
    if ($Quick) { return }

    # ---------------- B. GPU time ----------------
    Write-Host "`n== B. GPU time per frame (fence-timed, avg/max ms), swap 1"
    Write-Host ('{0,-10} {1,13} {2,13}' -f 'res', 'load 100', 'load 200')
    foreach ($res in @('640x360', 'native', '480x270', '427x240')) {
        $r1 = Measure-Config @{ gputime = 1; res = $res; m4load = 100 }
        $r2 = Measure-Config @{ gputime = 1; res = $res; m4load = 200 }
        Write-Host ('{0,-10} {1,13} {2,13}' -f $res, (Format-Gpu $r1.Gpu), (Format-Gpu $r2.Gpu))
    }

    # ---------------- C. fill cost ----------------
    Write-Host "`n== C. Fill cost per full-screen textured layer (fence-timed, load 100)"
    foreach ($res in @('640x360', 'native')) {
        $g0 = (Measure-Config @{ gputime = 1; res = $res; m4load = 100; m4fill = 0 })
        $g8 = (Measure-Config @{ gputime = 1; res = $res; m4load = 100; m4fill = 8 })
        $per = ($g8.Gpu.Avg - $g0.Gpu.Avg) / 8.0
        $px = $g8.Perf.W * $g8.Perf.H
        Write-Host ('{0,-8} base {1:N2} ms, +8 layers {2:N2} ms => {3:N2} ms per layer of {4}x{5} = {6:N0} Mpix/s' -f `
            $res, $g0.Gpu.Avg, $g8.Gpu.Avg, $per, $g8.Perf.W, $g8.Perf.H, ($px / ($per / 1000.0) / 1e6))
    }
    Set-DevProp 'm4fill' ''

    # ---------------- D. texture format ----------------
    Write-Host "`n== D. Detail texture format (fence-timed, 640x360, load 100, 4 fill layers)"
    foreach ($tex in @('etc1', '565')) {
        $r = Measure-Config @{ gputime = 1; res = '640x360'; m4load = 100; m4fill = 4; m4tex = $tex }
        Write-Host ('{0,-6} GPU {1} ms' -f $tex, (Format-Gpu $r.Gpu))
    }
    Set-DevProp 'm4fill' ''; Set-DevProp 'm4tex' ''

    # ---------------- E. draw order ----------------
    Write-Host "`n== E. Draw order (fence-timed, 640x360, load 200)"
    foreach ($ord in @('front', 'back')) {
        $r = Measure-Config @{ gputime = 1; res = '640x360'; m4load = 200; m4order = $ord }
        Write-Host ('{0,-6} GPU {1} ms' -f $ord, (Format-Gpu $r.Gpu))
    }
    Reset-Props

    # ---------------- G. headroom ----------------
    Write-Host "`n== G. GPU headroom at 640x360 load 100: extra full-screen layers until frames miss (swap 1, no fences)"
    foreach ($n in @(4, 8, 10, 12, 14, 16)) {
        $r = Measure-Config @{ res = '640x360'; m4load = 100; m4fill = $n } -Display
        Write-Host ('  +{0,2} layers: display {1:N2} fps, gaps {2}' -f $n, $r.Sf.Fps, $r.Sf.Hist)
        if ($r.Sf -and ($r.Sf.Hist -notmatch '^1\d\d/0/0/0$' -and $r.Sf.Hist -notmatch '^12[0-6]/[0-2]/0/0$')) { break }
    }
    Reset-Props

    # ---------------- F. CPU micro-benchmarks ----------------
    Write-Host "`n== F. CPU micro-benchmarks"
    Invoke-Tool $Adb @('logcat', '-c')
    Set-DevProp 'bench' '1'
    Start-Sleep -Seconds 6
    Get-ToolOutput $Adb @('logcat', '-d', '-s', "${PerfTag}:V") | Where-Object { $_ -match 'bench:' } |
        ForEach-Object { Write-Host ("  " + ("$_" -replace '^.*bench: ', '')) }
    Set-DevProp 'bench' ''

    # ---------------- Soak ----------------
    if ($Soak -gt 0) {
        Write-Host "`n== Soak: $Soak s at 640x360 load 100, swap 1 (newest 5 s window every 30 s, temperatures)"
        Reset-Props
        Invoke-Tool $Adb @('logcat', '-c')
        $t0 = Get-Date
        while (((Get-Date) - $t0).TotalSeconds -lt $Soak) {
            Start-Sleep -Seconds 30
            $pf = Get-LastPerf
            $bat = (Get-ToolOutput $Adb @('shell', 'dumpsys battery')) | Where-Object { $_ -match 'temperature' } | Select-Object -First 1
            $temp = if ("$bat" -match '(\d+)') { [double]$Matches[1] / 10.0 } else { 0 }
            $zones = (Get-ToolOutput $Adb @('shell', 'cat /sys/class/thermal/thermal_zone*/temp 2>/dev/null')) -join ','
            Write-Host ('  t={0,4:N0}s  fps {1,5:N1}  p99 {2,5:N1}  missed {3,3}  cpu {4,5:N2}  battery {5:N1} C  zones [{6}]' -f `
                ((Get-Date) - $t0).TotalSeconds, $pf.Fps, $pf.P99, $pf.Missed, $pf.Cpu, $temp, $zones)
        }
    }
} finally {
    Reset-Props
}
