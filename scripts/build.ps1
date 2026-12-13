# Survive Royale - build, package, align and sign the APK (no Gradle).
#   scripts\build.ps1            dev build (debuggable, -O2)
#   scripts\build.ps1 -Release   release build (-flto, not debuggable)
#   scripts\build.ps1 -Clean     wipe build\ first
# Output: build\survive-royale.apk
param(
    [switch]$Release,
    [switch]$NoAudio,                                # M30: FEATURE_AUDIO 0 (no OpenSL ES)
    [switch]$Clean,
    [int]$Jobs = 4
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Toolchain
Ensure-DebugKeystore

$build  = Join-Path $RepoRoot 'build'
$objDir = Join-Path $build 'obj'
$apkDir = Join-Path $build 'apk'                  # staging: lib/armeabi-v7a/libgame.so
$unaligned = Join-Path $build 'unaligned.apk'
$aligned   = Join-Path $build 'aligned.apk'
$final     = Join-Path $build $ApkName
$typeName  = if ($Release) { 'release' } else { 'dev' }
if ($NoAudio) { $typeName += '-noaudio' }             # a different stamp forces the full rebuild below

if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }
New-Item -ItemType Directory -Force $build | Out-Null

$sw = [Diagnostics.Stopwatch]::StartNew()

# Release builds ship only the locked map (PLAN.md 6.5): rebake and compare first.
if ($Release) {
    & "$PSScriptRoot\verify_map.ps1"
    if ($LASTEXITCODE -ne 0) { throw 'verify_map failed: assets\map.bin does not match config\map_lock.txt' }
}

# ---- 1. Native code (ndk-build) ----
# Force a full rebuild when switching dev <-> release (make does not track flags).
$stamp = Join-Path $build 'buildtype.txt'
$force = @()
if ((Test-Path $stamp) -and ((Get-Content $stamp -Raw).Trim() -ne $typeName)) { $force = @('-B') }

$fwd = { param($p) $p -replace '\\', '/' }
$ndkArgs = @(
    "NDK_PROJECT_PATH=$(& $fwd $RepoRoot)",
    "APP_BUILD_SCRIPT=$(& $fwd (Join-Path $RepoRoot 'jni\Android.mk'))",
    "NDK_APPLICATION_MK=$(& $fwd (Join-Path $RepoRoot 'jni\Application.mk'))",
    "NDK_OUT=$(& $fwd $objDir)",
    "NDK_LIBS_OUT=$(& $fwd (Join-Path $apkDir 'lib'))",
    'NDK_DEBUG=0',
    ("SR_RELEASE=" + $(if ($Release) { '1' } else { '0' })),
    ("SR_AUDIO=" + $(if ($NoAudio) { '0' } else { '1' })),
    "-j$Jobs"
) + $force
Write-Host "== ndk-build ($typeName)"
Invoke-Tool $NdkBuild $ndkArgs
Set-Content -Path $stamp -Value $typeName -Encoding ascii

$so = Join-Path $apkDir 'lib\armeabi-v7a\libgame.so'
if (-not (Test-Path $so)) { throw "libgame.so not produced at $so" }

# ---- 2. Package manifest + assets (aapt v1), then add the native lib ----
Write-Host '== aapt package'
foreach ($f in @($unaligned, $aligned, $final)) { if (Test-Path $f) { Remove-Item -Force $f } }
$aaptArgs = @('package', '-f',
    '-M', (Join-Path $RepoRoot 'AndroidManifest.xml'),
    '-I', $PlatformJar,
    '-F', $unaligned,
    '-S', (Join-Path $RepoRoot 'res'),             # the app icon (res/mipmap-*/ic_launcher.png, tools/logo/make_logo.py)
    '-0', 'bin')                                   # .bin assets stored uncompressed (mmap-able)
$assets = Join-Path $RepoRoot 'assets'
if ((Test-Path $assets) -and (Get-ChildItem $assets -File -Recurse | Select-Object -First 1)) {
    $aaptArgs += @('-A', $assets)
}
if (-not $Release) { $aaptArgs += '--debug-mode' }   # android:debuggable="true"
Invoke-Tool $Aapt $aaptArgs

Push-Location $apkDir
try {
    # Path inside the APK must use forward slashes.
    Invoke-Tool $Aapt @('add', $unaligned, 'lib/armeabi-v7a/libgame.so') | Out-Null
} finally { Pop-Location }

# ---- 3. Align (4-byte, page-align uncompressed .so/.bin) ----
Write-Host '== zipalign'
Invoke-Tool $Zipalign @('-f', '-p', '4', $unaligned, $aligned)

# ---- 4. Sign with the debug key (v1 JAR signing is required on API 22) ----
Write-Host '== apksigner'
Invoke-Tool $Java @('-jar', $ApksignerJar, 'sign',
    '--ks', $DebugKeystore, '--ks-key-alias', $DebugKeyAlias,
    '--ks-pass', "pass:$DebugKeyPass", '--key-pass', "pass:$DebugKeyPass",
    '--min-sdk-version', '21',
    '--out', $final, $aligned)
Invoke-Tool $Java @('-jar', $ApksignerJar, 'verify', '--min-sdk-version', '21', $final)
Invoke-Tool $Zipalign @('-c', '-p', '4', $final)

foreach ($f in @($unaligned, $aligned)) { if (Test-Path $f) { Remove-Item -Force $f } }
$idsig = "$final.idsig"; if (Test-Path $idsig) { Remove-Item -Force $idsig }

$sw.Stop()
Write-Host ''
Write-Host ("BUILD OK ({0}) in {1:N1} s" -f $typeName, $sw.Elapsed.TotalSeconds)
Write-Host ("  apk         {0}  ({1})" -f $final, (Format-Bytes (Get-Item $final).Length))
Write-Host ("  libgame.so  {0}" -f (Format-Bytes (Get-Item $so).Length))
