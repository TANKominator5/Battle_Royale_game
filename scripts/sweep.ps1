# Survive Royale - seed sweep (PLAN.md 6.4): bake many seeds, rank, preview page.
#   scripts\sweep.ps1 -From 1 -To 200 -Jobs 4
# Writes previews\stats.csv, previews\seed_<N>.png and previews\index.html
# (PASS rows first by soft score; FAIL rows greyed with their reasons).
# Every seed gets a full bake (the worst-view audit needs the meshes) into
# build\sweep\, which is deleted afterwards. Nothing in assets\ is touched.
param(
    [int]$From = 1,
    [int]$To = 200,
    [int]$Jobs = 4,
    [switch]$NoBuild
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Add-Type -AssemblyName System.Drawing

if (-not $NoBuild) { & "$PSScriptRoot\build_baker.ps1" | Select-Object -Last 1 | ForEach-Object { Write-Host $_ } }
$exe = Join-Path $RepoRoot 'build\baker\baker.exe'
$work = Join-Path $RepoRoot 'build\sweep'
$prev = Join-Path $RepoRoot 'previews'
New-Item -ItemType Directory -Force $work, $prev | Out-Null

# ---- bake, up to $Jobs at a time ----
$sw = [Diagnostics.Stopwatch]::StartNew()
$queue = New-Object System.Collections.Queue
for ($s = $From; $s -le $To; $s++) { $queue.Enqueue($s) }
$running = @()
while (($queue.Count -gt 0) -or ($running.Count -gt 0)) {
    while (($queue.Count -gt 0) -and ($running.Count -lt $Jobs)) {
        $s = $queue.Dequeue()
        $a = "--seed $s --full --force --out `"$work\m_$s.bin`" --props-out `"$work\p_$s.bin`" --preview-out `"$work\seed_$s.bmp`""
        $p = Start-Process -FilePath $exe -ArgumentList $a -NoNewWindow -PassThru `
            -RedirectStandardOutput "$work\out_$s.txt" -RedirectStandardError "$work\err_$s.txt"
        $running += $p
    }
    Start-Sleep -Milliseconds 50
    $running = @($running | Where-Object { -not $_.HasExited })
}
Write-Host ("baked seeds {0}..{1} in {2:N1} s" -f $From, $To, $sw.Elapsed.TotalSeconds)

# ---- parse STATS lines ----
function Get-Num($h, $k) { if ($h.ContainsKey($k)) { return [double]$h[$k] } else { return 0.0 } }
function Clamp01([double]$v) { if ($v -lt 0) { return 0.0 } elseif ($v -gt 1) { return 1.0 } else { return $v } }
$rows = @()
for ($s = $From; $s -le $To; $s++) {
    $line = Get-Content "$work\out_$s.txt" -ErrorAction SilentlyContinue | Where-Object { $_ -like 'STATS *' } | Select-Object -First 1
    if (-not $line) { $rows += [pscustomobject]@{ seed = $s; verdict = 'FAIL'; reasons = 'baker_error'; score = 0 }; continue }
    $h = @{}
    foreach ($t in ($line -split ' ')) { $kv = $t -split '=', 2; if ($kv.Count -eq 2) { $h[$kv[0]] = $kv[1] } }
    # Soft score (ranking aid only; the hard checks decide PASS/FAIL), 0..100:
    #  towns 4..6 (20), buildings toward 100 (15), a lake (8), water near 14 % (12),
    #  relief h_max-h_min up to 45 m (10), bunkers 4..6 (10), worst-view headroom
    #  below 12k tris (15), compound well away from towns (10).
    $sc = 20 * (Clamp01(((Get-Num $h 'towns') - 3) / 3)) +
          15 * (Clamp01((Get-Num $h 'houses') / 100)) +
          8 * (Get-Num $h 'lake') +
          12 * (Clamp01(1 - [Math]::Abs((Get-Num $h 'water_pct') - 14) / 11)) +
          10 * (Clamp01(((Get-Num $h 'h_max') - (Get-Num $h 'h_min')) / 45)) +
          10 * (Clamp01(((Get-Num $h 'bunkers') - 3) / 3)) +
          15 * (Clamp01((12000 - (Get-Num $h 'audit_tris')) / 1500)) +
          10 * (Clamp01(((Get-Num $h 'comp_town_m') - 150) / 150))
    $rows += [pscustomobject]@{
        seed = $s; verdict = $h['verdict']; reasons = $h['reasons']
        water_pct = $h['water_pct']; slope_max = $h['slope_max_pct']; slope_mean = $h['slope_mean_pct']
        settlements = $h['towns']; farms = $h['farms']; houses = $h['houses']; two_storey = $h['two_storey']
        bunkers = $h['bunkers']; compound_x = $h['comp_x']; compound_z = $h['comp_z']; compound_town_m = $h['comp_town_m']
        lake = $h['lake']; relief_m = '{0:N1}' -f ((Get-Num $h 'h_max') - (Get-Num $h 'h_min'))
        road_m = $h['road_m']; trees = $h['trees']; rocks = $h['rocks']; loot = ''; landing = ''
        worst_tris = $h['audit_tris']; worst_draws = $h['audit_draws']; score = [Math]::Round($sc, 1)
    }
    $bmp = "$work\seed_$s.bmp"
    if (Test-Path $bmp) {
        $img = [Drawing.Image]::FromFile($bmp)
        $img.Save("$prev\seed_$s.png", [Drawing.Imaging.ImageFormat]::Png)
        $img.Dispose()
    }
}
$ranked = @($rows | Where-Object { $_.verdict -eq 'PASS' } | Sort-Object -Property @{ Expression = 'score'; Descending = $true }, seed) +
          @($rows | Where-Object { $_.verdict -ne 'PASS' } | Sort-Object seed)
$ranked | Export-Csv -NoTypeInformation -Encoding ASCII "$prev\stats.csv"

# ---- index.html ----
$npass = @($rows | Where-Object { $_.verdict -eq 'PASS' }).Count
$sb = New-Object System.Text.StringBuilder
[void]$sb.Append(@"
<!DOCTYPE html><html><head><meta charset="utf-8"><title>Survive Royale seed sweep $From-$To</title><style>
body{font:14px system-ui,sans-serif;background:#1e1f1c;color:#ddd;margin:16px}
h1{font-size:20px;margin:0 0 4px} p{margin:4px 0 12px;color:#aaa}
.grid{display:flex;flex-wrap:wrap;gap:12px}
.card{background:#2a2b27;border-radius:6px;padding:8px;width:300px}
.card img{width:300px;height:300px;image-rendering:pixelated;display:block;border-radius:3px}
.card.fail{opacity:.35}
.t{font-weight:600;font-size:15px;margin:6px 0 2px} .t span{float:right;color:#e7c46a}
.k{color:#aaa;font-size:12px;line-height:1.45} .r{color:#e88;font-size:12px}
</style></head><body>
<h1>Seed sweep ${From}&ndash;${To}: $npass of $($rows.Count) pass</h1>
<p>PASS maps first, best soft score first (score 0&ndash;100: towns, buildings, lake, water near 14 %, relief, bunkers, worst-view headroom, compound spacing). FAIL maps greyed with their reasons. Map preview: 2 m per pixel, north up.</p>
<div class="grid">
"@)
foreach ($r in $ranked) {
    $cls = if ($r.verdict -eq 'PASS') { 'card' } else { 'card fail' }
    [void]$sb.Append("<div class=`"$cls`"><img src=`"seed_$($r.seed).png`" loading=`"lazy`"><div class=`"t`">Seed $($r.seed)<span>$($r.score)</span></div>")
    if ($r.verdict -eq 'PASS') {
        [void]$sb.Append("<div class=`"k`">$($r.settlements) towns + $($r.farms) farms &middot; $($r.houses) buildings ($($r.two_storey) two-storey) &middot; $($r.bunkers) bunkers<br>water $($r.water_pct) % &middot; lake $(if ($r.lake -eq '1') { 'yes' } else { 'no' }) &middot; relief $($r.relief_m) m &middot; roads $($r.road_m) m<br>worst view $($r.worst_tris) tris &middot; compound $($r.compound_town_m) m from towns</div>")
    } else {
        [void]$sb.Append("<div class=`"r`">FAIL: $($r.reasons)</div>")
    }
    [void]$sb.Append("</div>`n")
}
[void]$sb.Append("</div></body></html>`n")
[IO.File]::WriteAllText("$prev\index.html", $sb.ToString(), (New-Object System.Text.UTF8Encoding($false)))
Remove-Item -Recurse -Force $work
Write-Host ("SWEEP OK {0} of {1} PASS; top: {2}" -f $npass, $rows.Count, (($ranked | Select-Object -First 5 | ForEach-Object { "$($_.seed) ($($_.score))" }) -join ', '))
Write-Host "  $prev\index.html"
