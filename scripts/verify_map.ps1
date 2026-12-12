# Survive Royale - verify the locked map (PLAN.md 6.5, M14b).
#   scripts\verify_map.ps1          rebake into build\verify, compare with the lock
#   scripts\verify_map.ps1 -NoBuild skip rebuilding the baker
# FAIL (exit 1) if the rebake or the committed assets\*.bin differ from the
# SHA-256 in config\map_lock.txt. A generator source change that leaves the
# output identical is only reported (no approval needed: nothing changed).
param([switch]$NoBuild)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"

$lock = Read-MapLock
if (-not $lock) { Write-Host 'VERIFY SKIP: no config\map_lock.txt (map not locked yet)'; exit 0 }
if (-not $NoBuild) { & "$PSScriptRoot\build_baker.ps1" | Out-Null }
$exe = Join-Path $RepoRoot 'build\baker\baker.exe'
$dir = Join-Path $RepoRoot 'build\verify'
New-Item -ItemType Directory -Force $dir | Out-Null
$sw = [Diagnostics.Stopwatch]::StartNew()
$null = Get-ToolOutput $exe ((Get-MapSourceArgs $lock) + @('--full', '--out', "$dir\map.bin", '--props-out', "$dir\props.bin"))
$bad = @()
foreach ($n in @('map', 'props')) {
    $want = $lock["${n}_sha256"]
    $re = (Get-FileHash "$dir\$n.bin" -Algorithm SHA256).Hash
    $as = (Get-FileHash (Join-Path $RepoRoot "assets\$n.bin") -Algorithm SHA256).Hash
    if ($re -ne $want) { $bad += "rebaked $n.bin $re <> lock $want" }
    if ($as -ne $want) { $bad += "assets\$n.bin $as <> lock $want" }
}
$src = Get-BakerSourceHash
if ($src -ne $lock['baker_src_sha256']) {
    Write-Host 'NOTE: generator sources differ from the lock; the output is checked below.'
}
if ($bad.Count -gt 0) {
    $bad | ForEach-Object { Write-Host "  $_" }
    Write-Host 'VERIFY FAIL: the map differs from config\map_lock.txt. Changing the locked map needs the user''s approval (docs\decisions.md), then scripts\lock_map.ps1.'
    exit 1
}
$what = if ($lock['design']) { 'design ' + $lock['design'] } else { 'seed ' + $lock['seed'] }
if ($lock['design'] -and $lock['design_sha256'] -and ((Get-DesignHash) -ne $lock['design_sha256'])) {
    Write-Host 'NOTE: design inputs differ from the lock; the output is checked above.'
}
Write-Host ("VERIFY OK {0}: map.bin + props.bin match the lock ({1:N1} s)" -f $what, $sw.Elapsed.TotalSeconds)
