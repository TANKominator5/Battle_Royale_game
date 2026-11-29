# Survive Royale - collect device facts into docs\device\<date>.txt
#   scripts\devinfo.ps1                 write docs\device\yyyy-MM-dd.txt
#   scripts\devinfo.ps1 -Out file.txt   custom output path
# Privacy: only allow-listed system properties are kept, and the adb serial is
# redacted everywhere, so the report is safe to commit to a public repo.
param(
    [string]$Out
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device

if (-not $Out) {
    $dir = Join-Path $RepoRoot 'docs\device'
    New-Item -ItemType Directory -Force $dir | Out-Null
    $Out = Join-Path $dir ((Get-Date -Format 'yyyy-MM-dd') + '.txt')
}

$serial = ("" + (Get-ToolOutput $Adb @('get-serialno'))).Trim()
$sb = New-Object System.Text.StringBuilder

function Add-Section([string]$title, [string[]]$lines) {
    [void]$sb.AppendLine('')
    [void]$sb.AppendLine("==== $title ====")
    foreach ($l in $lines) { [void]$sb.AppendLine($l) }
}
function Get-Shell([string]$cmd) {
    return Get-ToolOutput $Adb @('shell', $cmd) | ForEach-Object { "$_".TrimEnd() } | Where-Object { $_ -ne '' }
}

[void]$sb.AppendLine("Survive Royale device report  $(Get-Date -Format 'yyyy-MM-dd HH:mm')")
[void]$sb.AppendLine("Collected by scripts/devinfo.ps1 (serial redacted, properties allow-listed)")

# ---- System properties (allow-list only) ----
$allow = '^\[(ro\.product\.(model|manufacturer|brand|board|device|name|cpu\.[a-z0-9_.]+)|' +
         'ro\.board\.platform|ro\.hardware|ro\.arch|ro\.chipname|' +
         'ro\.build\.(version\.(release|sdk|incremental|security_patch)|id|type|tags|fingerprint)|' +
         'ro\.sf\.lcd_density|ro\.opengles\.version|ro\.config\.(low_ram|[a-z_]*ram[a-z_]*)|' +
         'dalvik\.vm\.(heapsize|heapgrowthlimit|heapstartsize|heapminfree|heapmaxfree|heaptargetutilization)|' +
         'ro\.zygote|ro\.hwui\.[a-z_.]+|debug\.egl\.[a-z_.]+|persist\.sys\.dalvik\.vm\.lib\.2|ro\.kernel\.qemu)\]'
$props = Get-Shell 'getprop' | Where-Object { $_ -match $allow -and $_ -notmatch 'serial' }
Add-Section 'getprop (allow-listed)' $props

# ---- CPU ----
Add-Section '/proc/cpuinfo' (Get-Shell 'cat /proc/cpuinfo')
Add-Section 'cpufreq (cpu0)' (Get-Shell 'cat /sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_min_freq /sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq /sys/devices/system/cpu/possible /sys/devices/system/cpu/online 2>/dev/null')

# ---- Memory ----
Add-Section '/proc/meminfo' (Get-Shell 'cat /proc/meminfo')
$dm = Get-Shell 'dumpsys meminfo' | Where-Object { $_ -match 'Total RAM|Free RAM|Used RAM|Lost RAM|ZRAM|Tuning' }
Add-Section 'dumpsys meminfo (summary)' $dm

# ---- Display ----
Add-Section 'wm size / density' ((Get-Shell 'wm size') + (Get-Shell 'wm density'))
$disp = Get-Shell 'dumpsys display' | Where-Object { $_ -match 'DisplayDeviceInfo|mPhys=|refreshRate|fps' } | Select-Object -First 4
Add-Section 'dumpsys display (excerpt)' $disp

# ---- GPU (as reported to SurfaceFlinger; re-verified in-app at M1) ----
$sf = Get-Shell 'dumpsys SurfaceFlinger' | Where-Object { $_ -match '^GLES:|^GL_|^EGL_|refresh|h/w composer|HWC|numHwLayers|type    \|' } | Select-Object -First 40
Add-Section 'dumpsys SurfaceFlinger (GL/HWC excerpt)' $sf

# ---- Input (touch) ----
# Window list lines are dropped: they can name other apps' windows.
$inp = Get-Shell 'dumpsys input' |
    Where-Object { $_ -match 'Touch|touch|Pointer|Viewport|SurfaceOrientation|DeviceMode|Max|TrackingId' -and $_ -notmatch "name='Window\{" } |
    Select-Object -First 40
Add-Section 'dumpsys input (touch excerpt)' $inp

# ---- Storage ----
Add-Section 'df /data' (Get-Shell 'df /data')

$text = $sb.ToString()
if ($serial -and $serial -ne 'unknown') { $text = $text.Replace($serial, '<serial>') }
[IO.File]::WriteAllText($Out, $text, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "DEVINFO $Out ($((Get-Item $Out).Length) bytes)"
