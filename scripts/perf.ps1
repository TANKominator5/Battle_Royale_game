# Survive Royale - memory / CPU snapshot of the running app.
#   scripts\perf.ps1            dumpsys meminfo summary + TOTAL PSS
#   scripts\perf.ps1 -Top       also one 'top' sample (threads)
#   scripts\perf.ps1 -Full      print the whole meminfo report
param(
    [switch]$Top,
    [switch]$Full
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device

# toolbox on Android 5.1 has no pidof; use ps (column 2 = PID).
$line = Get-ToolOutput $Adb @('shell', 'ps') |
    Select-String -Pattern ([regex]::Escape($PackageName) + '\s*$') | Select-Object -First 1
if (-not $line) { throw "$PackageName is not running (scripts\run.ps1 first)" }
$appPid = ($line.Line.Trim() -split '\s+')[1]
Write-Host "== $PackageName pid $appPid"

$mem = Get-ToolOutput $Adb @('shell', 'dumpsys', 'meminfo', $PackageName)
if ($Full) {
    $mem | ForEach-Object { Write-Host $_ }
} else {
    $mem | Select-String -Pattern '^\s*(Native Heap|Dalvik Heap|Dalvik Other|Stack|Ashmem|Gfx dev|Other dev|\.so mmap|\.apk mmap|\.dex mmap|\.oat mmap|\.art mmap|Other mmap|Graphics|GL|EGL mtrack|GL mtrack|Unknown|TOTAL)\b' |
        ForEach-Object { Write-Host $_.Line }
}
$totalLine = $mem | Select-String -Pattern '^\s*TOTAL\s+(\d+)' | Select-Object -First 1
if ($totalLine) {
    $kb = [int]$totalLine.Matches[0].Groups[1].Value
    Write-Host ("TOTAL PSS: {0} KB ({1:N1} MB)" -f $kb, ($kb / 1024))
}

if ($Top) {
    Write-Host '== top (1 sample, threads)'
    Invoke-Tool $Adb @('shell', 'top', '-n', '1', '-t', '-m', '12')
}
