# Survive Royale - one-command rebake of assets\map.bin (+ preview image).
#   scripts\bake.ps1               the locked seed (config\map_lock.txt); verify_map.ps1 checks the result
#   scripts\bake.ps1 -Seed 42      any seed
#   scripts\bake.ps1 -PreviewOnly  fast stages + preview, no map.bin
# Preview: previews\seed_<N>.bmp (gitignored). Map: assets\map.bin (committed).
param(
    [string]$Seed = '',
    [switch]$PreviewOnly,
    [switch]$NoBuild
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"

if (-not $NoBuild) { & "$PSScriptRoot\build_baker.ps1" | Select-Object -Last 2 | ForEach-Object { Write-Host $_ } }
$exe = Join-Path $RepoRoot 'build\baker\baker.exe'

if ($Seed -eq '') {
    $lock = Join-Path $RepoRoot 'config\map_lock.txt'
    if (Test-Path $lock) { $Seed = ((Get-Content $lock | Where-Object { $_ -match '^seed=' }) -replace 'seed=', '').Trim() }
    else { throw 'no seed: pass -Seed or lock the map (scripts\lock_map.ps1)' }
}
$prevDir = Join-Path $RepoRoot 'previews'
New-Item -ItemType Directory -Force $prevDir | Out-Null
$sndDir = Join-Path $prevDir 'sounds'               # M30: every sound as a WAV to listen to
New-Item -ItemType Directory -Force $sndDir | Out-Null
$preview = Join-Path $prevDir ("seed_{0}.bmp" -f $Seed)
$map = Join-Path $RepoRoot 'assets\map.bin'
New-Item -ItemType Directory -Force (Split-Path $map) | Out-Null

$args2 = @('--seed', $Seed, '--preview-out', $preview)
if ($PreviewOnly) { $args2 = @('--seed', $Seed, '--preview', '--preview-out', $preview) }
else { $args2 += @('--full', '--out', $map, '--props-out', (Join-Path $RepoRoot 'assets\props.bin'), '--actors-out', (Join-Path $RepoRoot 'assets\actors.bin'), '--ui-out', (Join-Path $RepoRoot 'assets\ui.bin'), '--sights-out', (Join-Path $RepoRoot 'assets\sights.bin'), '--sounds-out', (Join-Path $RepoRoot 'assets\sounds.bin'), '--sounds-wav', $sndDir) }
$sw = [Diagnostics.Stopwatch]::StartNew()
Invoke-Tool $exe $args2
Write-Host ("BAKE OK seed {0} in {1:N2} s" -f $Seed, $sw.Elapsed.TotalSeconds)
if (-not $PreviewOnly) {
    Write-Host ("  map.bin   sha256 {0}" -f (Get-FileHash $map -Algorithm SHA256).Hash)
    Write-Host ("  props.bin sha256 {0}" -f (Get-FileHash (Join-Path $RepoRoot 'assets\props.bin') -Algorithm SHA256).Hash)
}
