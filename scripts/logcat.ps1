# Survive Royale - game log.
#   scripts\logcat.ps1            stream the game tag + crash tags (Ctrl+C to stop)
#   scripts\logcat.ps1 -Dump      print what is buffered and exit
#   scripts\logcat.ps1 -Clear     clear the device log buffer first
param(
    [switch]$Dump,
    [switch]$Clear
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device

if ($Clear) { Invoke-Tool $Adb @('logcat', '-c') }
$args2 = @('logcat', '-v', 'time')
if ($Dump) { $args2 += '-d' }
$args2 += @('-s', "${LogTag}:V", "${PerfTag}:V", 'AndroidRuntime:E', 'DEBUG:V', 'libc:F', 'ActivityManager:I')
Invoke-Tool $Adb $args2 -AllowFail
