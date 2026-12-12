# Survive Royale - host window-vault sweep (never part of the APK, no phone).
#   scripts\vault_test.ps1              -> sweep every window of the locked map, both sides
#   scripts\vault_test.ps1 -Verbose     -> one line per try
#   scripts\vault_test.ps1 -SelfTest    -> the player self-test (incl. the vault cases) on the host
#   scripts\vault_test.ps1 -Pose out.bmp -> side views of the vault pose (frames left to right)
# Builds tools\vault_test with MSVC x64 together with the game's own map loader,
# collision, player step and animation code (src\world, src\game).
param([switch]$Verbose, [switch]$SelfTest, [string]$Pose = '', [string]$Walk = '')
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"

$vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found (Visual Studio Installer)' }
$vs = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
if (-not $vs) { throw 'MSVC x64 build tools not found' }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$tool = Join-Path $RepoRoot 'tools\vault_test'
$src = Join-Path $RepoRoot 'src'
$shared = Join-Path $RepoRoot 'shared'
$out = Join-Path $RepoRoot 'build\vault_test'
New-Item -ItemType Directory -Force $out | Out-Null
$files = @((Join-Path $tool 'vault_test.c'), (Join-Path $src 'world\map.c'), (Join-Path $src 'world\collide.c'),
           (Join-Path $src 'game\game.c'), (Join-Path $src 'game\anim.c'), (Join-Path $src 'game\camera.c'))
$files = ($files | ForEach-Object { '"' + $_ + '"' }) -join ' '
$exe = Join-Path $out 'vault_test.exe'
# The shim folder comes first: it stands in for <android/...> and platform/clock.h.
$env_setup = "set `"PATH=%PATH%;$(Split-Path $vswhere)`" && call `"$vcvars`" >nul"
$cmd = "$env_setup && cl /nologo /std:c11 /O2 /fp:precise /W3 /D_CRT_SECURE_NO_WARNINGS " +
       "/I`"$tool\shim`" /I`"$src`" /I`"$shared`" /Fo`"$out\\`" /Fe`"$exe`" $files"
Write-Host '== cl (MSVC x64) vault_test'
if ($env:SR_ECHO) { Write-Host $cmd }
Invoke-Tool 'cmd.exe' @('/c', $cmd)

$assets = Join-Path $RepoRoot 'assets'
$args2 = @($assets)
if ($SelfTest) { $args2 += 'selftest' }
elseif ($Pose -ne '') { $args2 += @('pose', $Pose) }
elseif ($Walk -ne '') { $args2 += @('walk') + ($Walk -split ' ') }
else { $args2 += 'sweep' }
if ($Verbose) { $args2 += '-v' }
Invoke-Tool $exe $args2
