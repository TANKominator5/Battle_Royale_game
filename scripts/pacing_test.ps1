# Survive Royale - frame pacing / resolution test matrix, driven over adb.
# For each configuration it sets debug.sr.* properties (dev build only), waits,
# then collects:
#   - real display present times of our layer (dumpsys SurfaceFlinger --latency)
#   - composition of our layer (HWC overlay vs GLES) and its buffer crop
#   - the app's SRPerf line and any "resize stall" line
#   scripts\pacing_test.ps1                      run the whole matrix
#   scripts\pacing_test.ps1 -Only 'half*'        run matching configurations
#   scripts\pacing_test.ps1 -Settle 4 -Sample 7  timing per configuration (s)
param(
    [int]$Settle = 4,
    [int]$Sample = 7,
    [string]$Only = '*'
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device

$layer = "$PackageName/$ActivityName"
$keys  = @('res', 'swap', 'pace', 'load', 'ptime')

$configs = @(
    @{ Name = 'full 640x360';        res = '640x360'; swap = '1'; pace = 'full'; load = '0';  ptime = '1' },
    @{ Name = 'full native 854x480'; res = 'native';  swap = '1'; pace = 'full'; load = '0';  ptime = '1' },
    @{ Name = 'full 569x320';        res = '569x320'; swap = '1'; pace = 'full'; load = '0';  ptime = '1' },
    @{ Name = 'full 480x270';        res = '480x270'; swap = '1'; pace = 'full'; load = '0';  ptime = '1' },
    @{ Name = 'full 427x240';        res = '427x240'; swap = '1'; pace = 'full'; load = '0';  ptime = '1' },
    @{ Name = 'swap0 640x360';       res = '640x360'; swap = '0'; pace = 'full'; load = '0';  ptime = '1' },
    @{ Name = 'swap2 640x360';       res = '640x360'; swap = '2'; pace = 'full'; load = '0';  ptime = '1' },
    @{ Name = 'full load20';         res = '640x360'; swap = '1'; pace = 'full'; load = '20'; ptime = '1' },
    @{ Name = 'half ptime';          res = '640x360'; swap = '1'; pace = 'half'; load = '0';  ptime = '1' },
    @{ Name = 'half sleep-only';     res = '640x360'; swap = '1'; pace = 'half'; load = '0';  ptime = '0' },
    @{ Name = 'half ptime load20';   res = '640x360'; swap = '1'; pace = 'half'; load = '20'; ptime = '1' }
) | Where-Object { $_.Name -like $Only }

function Invoke-Shell([string]$cmd) { return Get-ToolOutput $Adb @('shell', $cmd) }

function Set-SrProps($cfg) {
    foreach ($k in $keys) {
        $v = if ($cfg) { $cfg[$k] } else { '' }
        if ($v -eq '') { $v = "''" }
        Invoke-Shell "setprop debug.sr.$k $v" | Out-Null
    }
}

function Get-PresentStats {
    $lines = @(Invoke-Shell "dumpsys SurfaceFlinger --latency $layer" | Where-Object { "$_".Trim() -ne '' })
    if ($lines.Count -lt 3) { return $null }
    $period = [int64]("$($lines[0])".Trim())
    $max = [int64]::MaxValue
    $t = @()
    $lagSum = 0.0; $lagN = 0
    foreach ($l in $lines[1..($lines.Count - 1)]) {
        $p = "$l".Trim() -split '\s+'
        if ($p.Count -ge 3) {
            $desired = [int64]$p[0]
            $actual = [int64]$p[1]
            if ($actual -gt 0 -and $actual -ne $max) {
                $t += $actual
                if ($desired -gt 0 -and $desired -ne $max) { $lagSum += ($actual - $desired); $lagN++ }
            }
        }
    }
    $t = $t | Sort-Object
    if ($t.Count -lt 3) { return $null }
    $h = @{ 1 = 0; 2 = 0; 3 = 0; 4 = 0 }
    $sum = 0.0
    for ($i = 1; $i -lt $t.Count; $i++) {
        $d = $t[$i] - $t[$i - 1]
        $sum += $d
        $v = [Math]::Round($d / $period)
        if ($v -lt 1) { $v = 1 }
        if ($v -gt 4) { $v = 4 }
        $h[[int]$v]++
    }
    $n = $t.Count - 1
    return [pscustomobject]@{
        PeriodMs = $period / 1e6
        Fps      = 1e9 / ($sum / $n)
        Frames   = $n
        Hist     = ('{0}/{1}/{2}/{3}' -f $h[1], $h[2], $h[3], $h[4])
        # actual - desired present. Auto timestamps: queue->display latency.
        # Seconds here = a stale (sticky) presentation timestamp.
        LagMs    = if ($lagN) { $lagSum / $lagN / 1e6 } else { 0 }
    }
}

function Get-Composition {
    $line = Invoke-Shell 'dumpsys SurfaceFlinger' |
        Where-Object { $_ -match '\|' -and $_ -match [regex]::Escape($PackageName) } | Select-Object -First 1
    if (-not $line) { return 'n/a' }
    $p = "$line" -split '\|' | ForEach-Object { $_.Trim() }
    # type | handle | hints | flags | tr | blend | format | source crop | frame | name
    return ('{0} tr={1} crop=[{2}]' -f $p[0], $p[4], $p[7])
}

# ---- Bring the app to the foreground with the screen on ----
Unlock-Phone
Invoke-Tool $Adb @('shell', 'am', 'start', '-n', $layer) | Out-Null
Start-Sleep -Seconds 2

$results = @()
try {
    foreach ($cfg in $configs) {
        Write-Host ("== {0}" -f $cfg.Name)
        Invoke-Tool $Adb @('logcat', '-c')
        Set-SrProps $cfg
        Start-Sleep -Seconds $Settle
        Invoke-Shell "dumpsys SurfaceFlinger --latency-clear $layer" | Out-Null
        Start-Sleep -Seconds $Sample

        $sf   = Get-PresentStats
        $comp = Get-Composition
        $log  = Get-ToolOutput $Adb @('logcat', '-d', '-s', "${PerfTag}:V", "${LogTag}:V")
        $perf = $log | Where-Object { $_ -match 'fps \d' } | Select-Object -Last 1
        $stall = $log | Where-Object { $_ -match 'resize stall' } | Select-Object -Last 1

        $app = ''
        if ($perf -match 'fps ([\d.]+).*p99 ([\d.]+).*missed (\d+).*cpu ([\d.]+)/([\d.]+)') {
            $app = 'fps {0} p99 {1} miss {2} cpu {3}/{4}' -f $Matches[1], $Matches[2], $Matches[3], $Matches[4], $Matches[5]
        }
        $stallMs = ''
        if ($stall -match 'resize stall ([\d.]+) ms \(surface recreate ([\d.]+)') { $stallMs = "$($Matches[1]) ($($Matches[2]))" }

        $r = [pscustomobject]@{
            Config      = $cfg.Name
            Composition = $comp
            App         = $app
            DisplayFps  = if ($sf) { '{0:N2}' -f $sf.Fps } else { 'n/a' }
            'Vsyncs 1/2/3/4+' = if ($sf) { $sf.Hist } else { 'n/a' }
            'Lag ms'    = if ($sf) { '{0:N1}' -f $sf.LagMs } else { 'n/a' }
            'Stall ms'  = $stallMs
        }
        $results += $r
        if ($sf) { Write-Host ("   display {0:N2} fps over {1} frames (period {2:N3} ms), vsync gaps {3}, lag {4:N1} ms" -f $sf.Fps, $sf.Frames, $sf.PeriodMs, $sf.Hist, $sf.LagMs) }
        Write-Host "   $comp"
        Write-Host "   app: $app  stall: $stallMs"
    }
} finally {
    Set-SrProps $null    # restore defaults (empty props)
}

Write-Host ''
$results | Format-Table -AutoSize | Out-String -Width 220 | Write-Host
