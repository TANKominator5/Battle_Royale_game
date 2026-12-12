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

function Get-PresentStats {
    # Real display present times of our layer from SurfaceFlinger (last ~127
    # frames). Gaps are rounded to whole vsyncs: 1/2/3/4+ histogram.
    # Call 'dumpsys SurfaceFlinger --latency-clear <layer>' first for a fresh window.
    $layer = "$PackageName/$ActivityName"
    $lines = @(Get-ToolOutput $Adb @('shell', "dumpsys SurfaceFlinger --latency $layer") | Where-Object { "$_".Trim() -ne '' })
    if ($lines.Count -lt 3) { return $null }
    $period = [int64]("$($lines[0])".Trim())
    $max = [int64]::MaxValue
    $t = @()
    $lagSum = 0.0; $lagN = 0
    foreach ($l in $lines[1..($lines.Count - 1)]) {
        $p = "$l".Trim() -split '\s+'
        if ($p.Count -ge 3) {
            $desired = [int64]$p[0]
            $actual = [int64]$p[1]
            if ($actual -gt 0 -and $actual -ne $max) {
                $t += $actual
                if ($desired -gt 0 -and $desired -ne $max) { $lagSum += ($actual - $desired); $lagN++ }
            }
        }
    }
    $t = $t | Sort-Object
    if ($t.Count -lt 3) { return $null }
    $h = @{ 1 = 0; 2 = 0; 3 = 0; 4 = 0 }
    $sum = 0.0
    for ($i = 1; $i -lt $t.Count; $i++) {
        $d = $t[$i] - $t[$i - 1]
        $sum += $d
        $v = [Math]::Round($d / $period)
        if ($v -lt 1) { $v = 1 }
        if ($v -gt 4) { $v = 4 }
        $h[[int]$v]++
    }
    $n = $t.Count - 1
    return [pscustomobject]@{
        PeriodMs = $period / 1e6
        Fps      = 1e9 / ($sum / $n)
        Frames   = $n
        Hist     = ('{0}/{1}/{2}/{3}' -f $h[1], $h[2], $h[3], $h[4])
        # actual - desired present. Auto timestamps: queue->display latency.
        # Seconds here = a stale (sticky) presentation timestamp.
        LagMs    = if ($lagN) { $lagSum / $lagN / 1e6 } else { 0 }
    }
}

function Get-Composition {
    # How SurfaceFlinger composites our layer: HWC overlay or GLES (GPU), plus crop.
    $line = Get-ToolOutput $Adb @('shell', 'dumpsys SurfaceFlinger') |
        Where-Object { $_ -match '\|' -and $_ -match [regex]::Escape($PackageName) } | Select-Object -First 1
    if (-not $line) { return 'n/a' }
    $p = "$line" -split '\|' | ForEach-Object { $_.Trim() }
    # type | handle | hints | flags | tr | blend | format | source crop | frame | name
    return ('{0} tr={1} crop=[{2}]' -f $p[0], $p[4], $p[7])
}

function Set-DevProp([string]$key, [string]$value) {
    # debug.sr.<key>; empty value restores the app default.
    if ($value -eq '') { $value = "''" }
    Get-ToolOutput $Adb @('shell', "setprop debug.sr.$key $value") | Out-Null
}

function Get-LastPerf {
    # Parses the newest SRPerf frame line in the device log.
    $line = Get-ToolOutput $Adb @('logcat', '-d', '-s', "${PerfTag}:V") | Where-Object { $_ -match 'fps \d' } | Select-Object -Last 1
    if ("$line" -notmatch 'fps ([\d.]+) frames (\d+) \| interval mean ([\d.]+) p50 ([\d.]+) p99 ([\d.]+) max ([\d.]+) ms \| missed (\d+) \| cpu ([\d.]+)/([\d.]+) prep [\d.]+/[\d.]+ swap [\d.]+/[\d.]+ sub ([\d.]+) ms \| draws (\d+) tris (\d+) \| pss (\d+) KB \| (\d+)x(\d+)') { return $null }
    return [pscustomobject]@{
        Fps = [double]$Matches[1]; Frames = [int]$Matches[2]; MeanMs = [double]$Matches[3]; P50 = [double]$Matches[4]
        P99 = [double]$Matches[5]; MaxMs = [double]$Matches[6]; Missed = [int]$Matches[7]
        Cpu = [double]$Matches[8]; CpuMax = [double]$Matches[9]; Sub = [double]$Matches[10]
        Draws = [int]$Matches[11]; Tris = [int]$Matches[12]; PssKb = [int]$Matches[13]
        W = [int]$Matches[14]; H = [int]$Matches[15]
    }
}

function Get-LastGpu {
    # Newest fence-timed GPU line (dev prop debug.sr.gputime 1): avg / max ms.
    $line = Get-ToolOutput $Adb @('logcat', '-d', '-s', "${PerfTag}:V") | Where-Object { $_ -match 'gpu: frame work' } | Select-Object -Last 1
    if ("$line" -match 'gpu: frame work ([\d.]+)/([\d.]+) ms') {
        return [pscustomobject]@{ Avg = [double]$Matches[1]; Max = [double]$Matches[2] }
    }
    return $null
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

# Map lock (M14b): SHA-256 over the generator sources (tools\baker + shared), line
# endings normalised to LF so a CRLF checkout hashes the same.
function Get-BakerSourceHash {
    $files = @(Get-ChildItem (Join-Path $RepoRoot 'tools\baker') -Include *.c, *.h -Recurse) +
             @(Get-ChildItem (Join-Path $RepoRoot 'shared') -Include *.c, *.h -Recurse)
    $sb = New-Object System.Text.StringBuilder
    foreach ($f in ($files | Sort-Object { $_.FullName.Substring($RepoRoot.Length).Replace('\', '/') })) {
        $rel = $f.FullName.Substring($RepoRoot.Length + 1).Replace('\', '/')
        [void]$sb.Append("== $rel`n").Append(([IO.File]::ReadAllText($f.FullName)).Replace("`r`n", "`n"))
    }
    $sha = [Security.Cryptography.SHA256]::Create()
    $bytes = $sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($sb.ToString()))
    return (($bytes | ForEach-Object { $_.ToString('X2') }) -join '')
}

# Baker source selection for a lock: the hand-made layout (design=...) or a seed.
function Get-MapSourceArgs($lock) {
    if ($lock -and $lock['design']) { return @('--design', (Join-Path $RepoRoot $lock['design'])) }
    if ($lock -and $lock['seed']) { return @('--seed', $lock['seed']) }
    throw 'no map source in config\map_lock.txt'
}

# SHA-256 of the design inputs (layout + masks) so a layout edit shows up in the lock.
function Get-DesignHash {
    $dir = Join-Path $RepoRoot 'design'
    $files = @(Get-ChildItem $dir -Include map_layout.txt, *.pgm -Recurse | Sort-Object Name)
    $sha = [Security.Cryptography.SHA256]::Create()
    $ms = New-Object IO.MemoryStream
    foreach ($f in $files) { $b = [IO.File]::ReadAllBytes($f.FullName); $ms.Write($b, 0, $b.Length) }
    return (($sha.ComputeHash($ms.ToArray()) | ForEach-Object { $_.ToString('X2') }) -join '')
}

function Read-MapLock {
    $p = Join-Path $RepoRoot 'config\map_lock.txt'
    if (-not (Test-Path $p)) { return $null }
    $h = @{}
    foreach ($l in (Get-Content $p)) { if ($l -match '^([a-z0-9_]+)=(.*)$') { $h[$Matches[1]] = $Matches[2].Trim() } }
    return $h
}
