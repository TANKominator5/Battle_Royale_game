# Survive Royale - M31 full-match profile against the PLAN.md section 3 budgets.
#   scripts\match_profile.ps1                 3 autopilot matches (debug.sr.soak 1, god mode), ~32 min
#   scripts\match_profile.ps1 -MatchCount 1
#   scripts\match_profile.ps1 -Analyze build\profile_log.txt    re-read a log
# The dev autopilot plays whole 10-minute matches: helicopter, jump, descent, ground with
# 20 bots looting, fighting each other and the last one hunting the player. Every 5 s the
# game logs the frame statistics and the "prof:" line (thread CPU per subsystem: mean and
# worst frame). GPU fence timing (debug.sr.gputime) is on every other minute only, because
# waiting on the fence costs frames: the frame-rate figures use the minutes without it.
param(
    [int]$MatchCount = 3,
    [double]$MaxMinutes = 0,       # quick check: stop after this long
    [string]$Analyze = '',
    [int]$Swap = 1                 # vsync on while profiling (never measure with swap interval 0, AGENTS.md); -1 = the saved setting
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"

$buildDir = Join-Path $RepoRoot 'build'
New-Item -ItemType Directory -Force $buildDir | Out-Null
$logFile = if ($Analyze) { $Analyze } else { Join-Path $buildDir 'profile_log.txt' }

if (-not $Analyze) {
    Assert-Device
    $component = "$PackageName/$ActivityName"
    function Invoke-Shell([string]$cmd) { return Get-ToolOutput $Adb @('shell', $cmd) }
    foreach ($p in 'tp','give','botsnear','botdump','botfight','god','matchtime','botkill','hurt','load','res','pace','swap','ctxlost','soak','where','lootstress','dummies','gputime') {
        Invoke-Shell "setprop debug.sr.$p ''" | Out-Null
    }
    Unlock-Phone
    Invoke-Shell "am start -S -W -n $component" | Out-Null
    Start-Sleep -Seconds 3
    $errFile = Join-Path $buildDir 'profile_log.err'
    Invoke-Tool $Adb @('logcat', '-c')
    $logProc = Start-Process -FilePath $Adb -NoNewWindow -PassThru `
        -RedirectStandardOutput $logFile -RedirectStandardError $errFile `
        -ArgumentList @('logcat', '-v', 'time', '-s', "${LogTag}:V", "${PerfTag}:V",
                        'AndroidRuntime:E', 'DEBUG:V', 'libc:F')
    Start-Sleep -Seconds 1
    if ($Swap -ge 0) { Invoke-Shell "setprop debug.sr.swap $Swap" | Out-Null }   # the saved 'uncapped' turns vsync off
    Invoke-Shell 'setprop debug.sr.soak 1' | Out-Null
    $t0 = Get-Date
    $limit = if ($MaxMinutes -gt 0) { $MaxMinutes } else { 11.5 * $MatchCount + 1 }
    $minute = -1
    while (((Get-Date) - $t0).TotalMinutes -lt $limit) {
        Start-Sleep -Seconds 10
        $m = [int][math]::Floor(((Get-Date) - $t0).TotalMinutes)
        if ($m -ne $minute) {
            $minute = $m
            Invoke-Shell "setprop debug.sr.gputime $(if ($m % 2) { '1' } else { '0' })" | Out-Null
        }
        $ended = @(Get-Content $logFile | Where-Object { $_ -match 'match: (WINNER|SURVIVED|died)' }).Count
        if ($ended -ge $MatchCount) { break }
        $alive = "$(Invoke-Shell "ps | grep $PackageName")".Trim()
        if (-not $alive) { Write-Host 'the game process is gone'; break }
        if ($m -ne $script:lastShown) { $script:lastShown = $m; Write-Host ("  {0,3} min, matches ended {1}" -f $m, $ended) }
    }
    foreach ($p in 'soak','gputime','swap') { Invoke-Shell "setprop debug.sr.$p ''" | Out-Null }
    Start-Sleep -Seconds 2
    Stop-Process -Id $logProc.Id -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 300
}

# ---- analysis ------------------------------------------------------------------
$lines = Get-Content $logFile
$crash = @($lines | Where-Object { $_ -match 'FATAL EXCEPTION|Fatal signal|backtrace:' })
$windows = New-Object System.Collections.ArrayList
$cur = $null
$matchNo = 0
foreach ($l in $lines) {
    if ($l -match 'soak: match (\d+)') { $matchNo = [int]$Matches[1] }
    if ($l -match 'fps ([\d.]+) frames (\d+) \| interval mean ([\d.]+) p50 [\d.]+ p99 ([\d.]+) max ([\d.]+) ms \| missed (\d+) \| cpu ([\d.]+)/([\d.]+).* pss (\d+) KB') {
        $cur = [pscustomobject]@{ match = $matchNo; fps = [double]$Matches[1]; frames = [int]$Matches[2]; p99 = [double]$Matches[4];
            max = [double]$Matches[5]; missed = [int]$Matches[6]; pss = [int]$Matches[9]; gpu = $null; gpumax = $null; prof = $null;
            mix = $null; phase = -1 }
        [void]$windows.Add($cur)
        continue
    }
    if (-not $cur) { continue }
    if ($l -match 'gpu: frame work ([\d.]+)/([\d.]+) ms') { $cur.gpu = [double]$Matches[1]; $cur.gpumax = [double]$Matches[2] }
    elseif ($l -match 'audio: mix ([\d.]+) ms') { $cur.mix = [double]$Matches[1] }
    elseif ($l -match 'prof: (.*) \| rays ([\d.]+)/(\d+) draws max (\d+) tris max (\d+) .*\| match (\d+)') {
        $h = @{}
        foreach ($m in [regex]::Matches($Matches[1], '(\w+) ([\d.]+)/([\d.]+)')) {
            $h[$m.Groups[1].Value] = @([double]$m.Groups[2].Value, [double]$m.Groups[3].Value)
        }
        $h['rays'] = @([double]$Matches[2], [double]$Matches[3])
        $h['draws'] = [int]$Matches[4]
        $h['tris'] = [int]$Matches[5]
        $cur.prof = $h
        $cur.phase = [int]$Matches[6]
    }
}
# windows that straddle a new match (the bots' counters restart) are left out
$all = @($windows | Where-Object { $_.prof -and $_.match -ge 1 -and $_.prof.ContainsKey('perc') -and $_.prof['perc'][0] -ge 0 -and
                                   $_.prof['rays'][0] -lt 100000 })
$play = @($all | Where-Object { $_.phase -ge 1 -and $_.phase -le 3 })   # flight, drop, ground
$clean = @($play | Where-Object { $null -eq $_.gpu })                   # no fence timing in this window
$gpuw = @($play | Where-Object { $null -ne $_.gpu })

function Get-Col($set, [string]$k, [int]$i) { return @($set | ForEach-Object { $_.prof[$k][$i] }) }
function Get-Max($arr) { if (-not $arr -or $arr.Count -eq 0) { return 0 } ; return ($arr | Measure-Object -Maximum).Maximum }
function Get-Avg($arr) { if (-not $arr -or $arr.Count -eq 0) { return 0 } ; return ($arr | Measure-Object -Average).Average }
function Get-Pct($arr, [double]$p) {
    if (-not $arr -or $arr.Count -eq 0) { return 0 }
    $s = @($arr | Sort-Object)
    return $s[[math]::Min($s.Count - 1, [math]::Floor($p * ($s.Count - 1)))]
}

Write-Host ''
Write-Host ("windows: {0} in matches ({1} playing; {2} without fence timing, {3} with)" -f $all.Count, $play.Count, $clean.Count, $gpuw.Count)
Write-Host "crash lines: $($crash.Count)"
for ($m = 1; $m -le ($all | ForEach-Object { $_.match } | Measure-Object -Maximum).Maximum; $m++) {
    $w = @($clean | Where-Object { $_.match -eq $m })
    if (-not $w.Count) { continue }
    $fr = ($w | Measure-Object frames -Sum).Sum
    $ms = ($w | Measure-Object missed -Sum).Sum
    Write-Host ("match {0}: {1:N2} FPS mean, lowest 5 s window {2:N1} FPS, missed {3}/{4} ({5:N2} %), worst window p99 {6:N1} ms -> 1% low >= {7:N1} FPS, worst frame {8:N1} ms" -f `
        $m, (Get-Avg ($w | ForEach-Object { $_.fps })), (($w | Measure-Object fps -Minimum).Minimum), $ms, $fr, (100.0 * $ms / [math]::Max(1, $fr)),
        (Get-Max ($w | ForEach-Object { $_.p99 })), (1000.0 / (Get-Max ($w | ForEach-Object { $_.p99 }))), (Get-Max ($w | ForEach-Object { $_.max })))
}

# CPU budgets (PLAN.md 3.2, at 16.7 ms)
$rows = @(
    @('Events + input', 'in', 0.2),
    @('Fixed-step sim (without bots)', 'simonly', 0.6),
    @('Bot FSM + steering (20 bots)', 'fsm', 1.5),
    @('Perception raycasts', 'perc', 0.6),
    @('Loot / inventory / match (logic)', 'loot', 0.1),
    @('Camera + culling + GL submit', 'sceneonly', 3.5),
    @('  (of which soldiers)', 'act', 0),
    @('Dynamic batches (loot drawing)', 'ldraw', 0.4),
    @('HUD build', 'hud', 0.5),
    @('Swap / driver', 'swap', 1.0),
    @('Debug overlay', 'ovl', 0.3),
    @('Sound (game side)', 'sfx', 0),
    @('Total (thread CPU)', 'total', 8.7)
)
foreach ($w in $play) {
    $p = $w.prof
    $p['simonly'] = @(($p['sim'][0] - $p['bots'][0]), ($p['sim'][1]))
    $p['fsm'] = @(($p['bots'][0] - $p['perc'][0]), ($p['bots'][1]))
    $p['sceneonly'] = @(($p['scene'][0] - $p['ldraw'][0]), ($p['scene'][1]))
}
Write-Host ''
Write-Host ('{0,-40} {1,8} {2,10} {3,10} {4,10}  {5}' -f 'CPU per frame (ms)', 'budget', 'mean', 'worst 5 s', 'worst frm', 'ok')
$cpuOk = $true
foreach ($r in $rows) {
    $means = Get-Col $play $r[1] 0
    $maxes = Get-Col $play $r[1] 1
    $ok = ($r[2] -eq 0) -or ((Get-Max $means) -le $r[2])
    if (-not $ok) { $cpuOk = $false }
    Write-Host ('{0,-40} {1,8} {2,10:N3} {3,10:N3} {4,10:N2}  {5}' -f $r[0], $(if ($r[2]) { '{0:N1}' -f $r[2] } else { '-' }), (Get-Avg $means), (Get-Max $means), (Get-Max $maxes), $(if ($r[2] -eq 0) { '' } elseif ($ok) { 'yes' } else { 'NO' }))
}
$rays = Get-Col $play 'rays' 0
Write-Host ('{0,-40} {1,8} {2,10:N1} {3,10:N1} {4,10}' -f 'perception rays per frame', '', (Get-Avg $rays), (Get-Max $rays), (Get-Max (Get-Col $play 'rays' 1)))

$draws = Get-Max ($play | ForEach-Object { $_.prof['draws'] })
$tris = Get-Max ($play | ForEach-Object { $_.prof['tris'] })
$gpuMean = Get-Avg ($gpuw | ForEach-Object { $_.gpu })
$gpuWorst = Get-Max ($gpuw | ForEach-Object { $_.gpu })
$gpuFrame = Get-Max ($gpuw | ForEach-Object { $_.gpumax })
$pssMax = (Get-Max ($all | ForEach-Object { $_.pss })) / 1024.0
$mix = @($play | Where-Object { $null -ne $_.mix } | ForEach-Object { $_.mix })
Write-Host ''
Write-Host ('{0,-40} {1,8} {2,10} {3,10}  {4}' -f 'GPU / scene / memory', 'budget', 'measured', '', 'ok')
Write-Host ('{0,-40} {1,8} {2,10} {3,10}  {4}' -f 'draws per frame (heavy cap)', '90', $draws, '', $(if ($draws -le 90) { 'yes' } else { 'NO' }))
Write-Host ('{0,-40} {1,8} {2,10} {3,10}  {4}' -f 'triangles per frame (heavy cap)', '20000', $tris, '', $(if ($tris -le 20000) { 'yes' } else { 'NO' }))
Write-Host ('{0,-40} {1,8} {2,10:N2} {3,10}  {4}' -f 'GPU ms (fence) mean / worst 5 s', '8.0', $gpuMean, ('{0:N2}' -f $gpuWorst), $(if ($gpuWorst -le 8) { 'yes' } else { 'NO' }))
Write-Host ('{0,-40} {1,8} {2,10:N2} {3,10}' -f 'GPU ms worst single frame', '', $gpuFrame, '')
Write-Host ('{0,-40} {1,8} {2,10:N1} {3,10}  {4}' -f 'PSS max (MB)', '100', $pssMax, '', $(if ($pssMax -le 100) { 'yes' } else { 'NO' }))
Write-Host ('{0,-40} {1,8} {2,10:N3} {3,10:N3}  {4}' -f 'sound mixer (audio thread) mean / worst', '0.5', (Get-Avg $mix), (Get-Max $mix), $(if ((Get-Max $mix) -le 0.5) { 'yes' } else { 'NO' }))

$lows = @($clean | ForEach-Object { 1000.0 / $_.p99 })
$lowOk = (Get-Max ($clean | ForEach-Object { $_.p99 })) -le 35.7
$ok = ($crash.Count -eq 0) -and $cpuOk -and ($draws -le 90) -and ($tris -le 20000) -and ($gpuWorst -le 8) -and ($pssMax -le 100) -and $lowOk
Write-Host ''
Write-Host "log: $logFile"
if ($ok) { Write-Host 'PROFILE PASS' } else { Write-Host 'PROFILE: budgets exceeded (see NO above)'; exit 1 }
