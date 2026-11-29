# Survive Royale - one-command rebake of assets\map.bin (+ preview image).
#   scripts\bake.ps1               dev seed (config\dev_seed.txt) until the map is locked (M14b)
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
    $dev = Join-Path $RepoRoot 'config\dev_seed.txt'
    if (Test-Path $lock) { $Seed = ((Get-Content $lock | Where-Object { $_ -match '^seed=' }) -replace 'seed=', '').Trim() }
    elseif (Test-Path $dev) { $Seed = (Get-Content $dev -First 1).Trim() }
    else { throw 'no seed: pass -Seed or create config\dev_seed.txt' }
}
$prevDir = Join-Path $RepoRoot 'previews'
New-Item -ItemType Directory -Force $prevDir | Out-Null
$preview = Join-Path $prevDir ("seed_{0}.bmp" -f $Seed)
$map = Join-Path $RepoRoot 'assets\map.bin'
New-Item -ItemType Directory -Force (Split-Path $map) | Out-Null

$args2 = @('--seed', $Seed, '--preview-out', $preview)
if ($PreviewOnly) { $args2 = @('--seed', $Seed, '--preview', '--preview-out', $preview) }
else { $args2 += @('--full', '--out', $map, '--props-out', (Join-Path $RepoRoot 'assets\props.bin')) }
$sw = [Diagnostics.Stopwatch]::StartNew()
Invoke-Tool $exe $args2
Write-Host ("BAKE OK seed {0} in {1:N2} s" -f $Seed, $sw.Elapsed.TotalSeconds)
if (-not $PreviewOnly) {
    Write-Host ("  map.bin   sha256 {0}" -f (Get-FileHash $map -Algorithm SHA256).Hash)
    Write-Host ("  props.bin sha256 {0}" -f (Get-FileHash (Join-Path $RepoRoot 'assets\props.bin') -Algorithm SHA256).Hash)
}
