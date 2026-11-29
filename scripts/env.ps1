# Survive Royale - shared toolchain paths and helpers.
# Dot-source from other scripts:   . "$PSScriptRoot\env.ps1"
# Windows PowerShell 5.1. Keep this file ASCII-only (5.1 reads BOM-less files as ANSI).

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

# ---- Pinned versions (PLAN.md section 1.1) ----
$NdkVersion        = '26.3.11579264'   # r26d: min API 21, armeabi-v7a, ndk-build
$BuildToolsVersion = '34.0.0'          # aapt v1, zipalign, apksigner
$PlatformVersion   = 'android-33'      # android.jar used only to link the manifest

# ---- App identity ----
$PackageName  = 'com.surviveroyale.game'
$ActivityName = 'android.app.NativeActivity'
$LogTag       = 'SurviveRoyale'
$PerfTag      = 'SRPerf'
$ApkName      = 'survive-royale.apk'

# ---- SDK / NDK ----
if ($env:ANDROID_SDK_ROOT) { $SdkRoot = $env:ANDROID_SDK_ROOT }
elseif ($env:ANDROID_HOME) { $SdkRoot = $env:ANDROID_HOME }
else { $SdkRoot = Join-Path $env:LOCALAPPDATA 'Android\Sdk' }

$NdkRoot      = Join-Path $SdkRoot "ndk\$NdkVersion"
$NdkBuild     = Join-Path $NdkRoot 'ndk-build.cmd'
$BuildTools   = Join-Path $SdkRoot "build-tools\$BuildToolsVersion"
$Aapt         = Join-Path $BuildTools 'aapt.exe'
$Zipalign     = Join-Path $BuildTools 'zipalign.exe'
$ApksignerJar = Join-Path $BuildTools 'lib\apksigner.jar'
$PlatformJar  = Join-Path $SdkRoot "platforms\$PlatformVersion\android.jar"
$Adb          = Join-Path $SdkRoot 'platform-tools\adb.exe'

# ---- JDK (>= 11 needed by apksigner; the java on PATH here is 1.8, so never use it) ----
function Find-Jdk {
    if ($env:SR_JDK_HOME -and (Test-Path (Join-Path $env:SR_JDK_HOME 'bin\java.exe'))) { return $env:SR_JDK_HOME }
    $candidates = @()
    foreach ($base in @('C:\Program Files\Microsoft', 'C:\Program Files\Eclipse Adoptium', 'C:\Program Files\Java')) {
        if (Test-Path $base) {
            $candidates += Get-ChildItem $base -Directory -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -match '^jdk-?(1[1-9]|[2-9][0-9])' } |
                Sort-Object Name -Descending | ForEach-Object { $_.FullName }
        }
    }
    $candidates += 'C:\Program Files\Android\Android Studio\jbr'
    if ($env:JAVA_HOME) { $candidates += $env:JAVA_HOME.TrimEnd('\') }
    foreach ($c in $candidates) {
        if (Test-Path (Join-Path $c 'bin\java.exe')) { return $c }
    }
    return $null
}
$JdkHome = Find-Jdk
if ($JdkHome) {
    $Java    = Join-Path $JdkHome 'bin\java.exe'
    $Keytool = Join-Path $JdkHome 'bin\keytool.exe'
}

# ---- Signing (standard Android debug key) ----
$DebugKeystore = Join-Path $env:USERPROFILE '.android\debug.keystore'
$DebugKeyAlias = 'androiddebugkey'
$DebugKeyPass  = 'android'

# ---- Helpers ----
function Invoke-Tool {
    # Runs a native tool, streams its output, throws on a non-zero exit code
    # unless -AllowFail. Callers can read $LASTEXITCODE afterwards.
    param(
        [Parameter(Mandatory = $true)][string]$Exe,
        [string[]]$ArgList = @(),
        [switch]$AllowFail
    )
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & $Exe @ArgList
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $prev
    }
    if (($code -ne 0) -and (-not $AllowFail)) {
        throw ("{0} failed with exit code {1}" -f [IO.Path]::GetFileName($Exe), $code)
    }
}

function Get-ToolOutput {
    # Runs a native tool and returns its stdout lines; stderr is discarded.
    # Safe under $ErrorActionPreference='Stop' (PS 5.1 turns redirected stderr into errors).
    param(
        [Parameter(Mandatory = $true)][string]$Exe,
        [string[]]$ArgList = @()
    )
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $lines = & $Exe @ArgList 2>$null
    } finally {
        $ErrorActionPreference = $prev
    }
    return $lines
}

function Assert-Toolchain {
    param([switch]$NeedDevice)
    $missing = @()
    foreach ($p in @($NdkBuild, $Aapt, $Zipalign, $ApksignerJar, $PlatformJar, $Adb)) {
        if (-not (Test-Path $p)) { $missing += $p }
    }
    if (-not $JdkHome) { $missing += 'JDK >= 11 (set SR_JDK_HOME)' }
    if ($missing.Count -gt 0) {
        throw ("Missing toolchain parts:`n  " + ($missing -join "`n  "))
    }
    if ($NeedDevice) { Assert-Device }
}

function Assert-Device {
    $state = Get-ToolOutput $Adb @('get-state')
    if ("$state".Trim() -ne 'device') {
        throw 'No authorized Android device. Connect the phone with USB debugging on (adb devices).'
    }
}

function Unlock-Phone {
    # Wake the screen and dismiss a non-secure keyguard. KEYCODE_MENU is sent
    # ONLY while the lock screen shows: delivered to the game it would reach
    # the app instead (historically it opened NativeActivity's options panel).
    Get-ToolOutput $Adb @('shell', 'input keyevent 224') | Out-Null    # KEYCODE_WAKEUP
    Start-Sleep -Milliseconds 400
    $policy = Get-ToolOutput $Adb @('shell', 'dumpsys window policy')
    if ($policy -match 'mShowingLockscreen=true') {
        Get-ToolOutput $Adb @('shell', 'input keyevent 82') | Out-Null
        Start-Sleep -Milliseconds 600
    }
}

function Ensure-DebugKeystore {
    if (Test-Path $DebugKeystore) { return }
    $dir = Split-Path $DebugKeystore
    if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Force $dir | Out-Null }
    Write-Host "Creating debug keystore at $DebugKeystore"
    Invoke-Tool $Keytool @('-genkeypair', '-v', '-keystore', $DebugKeystore,
        '-storepass', $DebugKeyPass, '-keypass', $DebugKeyPass, '-alias', $DebugKeyAlias,
        '-keyalg', 'RSA', '-keysize', '2048', '-validity', '10000',
        '-dname', 'CN=Android Debug,O=Android,C=US')
}

function Format-Bytes([long]$n) {
    if ($n -ge 1MB) { return ('{0:N2} MB' -f ($n / 1MB)) }
    if ($n -ge 1KB) { return ('{0:N1} KB' -f ($n / 1KB)) }
    return "$n B"
}
