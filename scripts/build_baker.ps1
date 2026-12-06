# Survive Royale - build the host map baker with MSVC x64 (never part of the APK).
#   scripts\build_baker.ps1    -> build\baker\baker.exe
# Flags: /O2 /fp:precise (never fast-math: the output must be bit-reproducible).
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"

$vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found (Visual Studio Installer)' }
$vs = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
if (-not $vs) { throw 'MSVC x64 build tools not found' }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$src = Join-Path $RepoRoot 'tools\baker'
$out = Join-Path $RepoRoot 'build\baker'
New-Item -ItemType Directory -Force $out | Out-Null
$files = (Get-ChildItem $src -Filter *.c | ForEach-Object { '"' + $_.FullName + '"' }) -join ' '
# The 5x7 dev font table is shared with the game (pure data, no GL): ui.bin bakes its atlas (M18).
$files += ' "' + (Join-Path $RepoRoot 'src\ui\font.c') + '"'
$gamesrc = Join-Path $RepoRoot 'src'
$shared = Join-Path $RepoRoot 'shared'
$exe = Join-Path $out 'baker.exe'

# vcvars64.bat calls vswhere.exe itself, so its folder must be on PATH.
$env_setup = "set `"PATH=%PATH%;$(Split-Path $vswhere)`" && call `"$vcvars`" >nul"
$cmd = "$env_setup && cl /nologo /std:c11 /O2 /fp:precise /openmp /W4 /WX /D_CRT_SECURE_NO_WARNINGS " +
       "/I`"$shared`" /I`"$gamesrc`" /Fo`"$out\\`" /Fe`"$exe`" $files"
Write-Host '== cl (MSVC x64) baker'
Invoke-Tool 'cmd.exe' @('/c', $cmd)
$ver = (Get-ToolOutput 'cmd.exe' @('/c', "$env_setup && cl 2>&1") | Select-Object -First 1)
Set-Content -Path (Join-Path $out 'cl_version.txt') -Value $ver -Encoding ascii
Write-Host "BAKER OK $exe"
Write-Host "  compiler: $ver"
