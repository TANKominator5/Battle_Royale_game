# Survive Royale - lock the map (PLAN.md 6.5, M14b). Run with the seed the user picked.
#   scripts\lock_map.ps1 -Seed 48
# Bakes assets\map.bin + assets\props.bin and writes config\map_lock.txt
# (seed, generator source hash, compiler version, sizes, CRC32, SHA-256).
# After the lock every change to tools\baker or shared that alters the output
# needs the user's approval (docs\decisions.md); verify_map.ps1 enforces it.
#   scripts\lock_map.ps1 -Design design\map_layout.txt   (the hand-made island)
param([string]$Seed = '', [string]$Design = '')
if (($Seed -eq '') -eq ($Design -eq '')) { throw 'pass -Seed N or -Design file' }
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"

& "$PSScriptRoot\build_baker.ps1" | Select-Object -Last 1 | Out-Host
$exe = Join-Path $RepoRoot 'build\baker\baker.exe'
$map = Join-Path $RepoRoot 'assets\map.bin'
$props = Join-Path $RepoRoot 'assets\props.bin'
New-Item -ItemType Directory -Force (Join-Path $RepoRoot 'previews') | Out-Null
$srcArgs = if ($Design) { @('--design', (Join-Path $RepoRoot $Design)) } else { @('--seed', $Seed) }
$tag0 = if ($Design) { 'design' } else { $Seed }
$out = Get-ToolOutput $exe ($srcArgs + @('--full', '--out', $map, '--props-out', $props,
                             '--preview-out', (Join-Path $RepoRoot "previews\seed_$tag0.bmp")))
if (($LASTEXITCODE -ne 0) -or !($out -match '^MAP .* crc32=[0-9A-F]{8}') -or !($out -match '^PROPS .* crc32=[0-9A-F]{8}')) {
    $out | Out-Host
    throw 'Bake failed or missing asset checksums; map lock not updated.'
}
$out | Where-Object { $_ -match '^(MAP|PROPS) ' } | Out-Host
$cl = (Get-Content (Join-Path $RepoRoot 'build\baker\cl_version.txt') -First 1).Trim()
$lines = @("# Survive Royale map lock (PLAN.md 6.5). Do not edit by hand: scripts\lock_map.ps1 writes it.",
           $(if ($Design) { "design=$($Design.Replace([char]92, [char]47))" } else { "seed=$Seed" }),
           "locked=$((Get-Date).ToString('yyyy-MM-dd'))",
           "baker_src_sha256=$(Get-BakerSourceHash)",
           "compiler=$cl")
if ($Design) { $lines += "design_sha256=$(Get-DesignHash)" }
foreach ($n in @('map', 'props')) {
    $f = Join-Path $RepoRoot "assets\$n.bin"
    $tag = $n.ToUpper()
    $crc = (($out | Where-Object { $_ -match "^$tag " } | Select-Object -First 1) -replace '^.* crc32=([0-9A-F]+).*$', '$1')
    $lines += "${n}_size=$((Get-Item $f).Length)"
    $lines += "${n}_crc32=$crc"
    $lines += "${n}_sha256=$((Get-FileHash $f -Algorithm SHA256).Hash)"
}
$lock = Join-Path $RepoRoot 'config\map_lock.txt'
[IO.File]::WriteAllText($lock, (($lines -join "`n") + "`n"), (New-Object System.Text.ASCIIEncoding))
Get-Content $lock | Out-Host
Write-Host "LOCKED $tag0 -> $lock"
