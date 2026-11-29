# Survive Royale - screenshot from the phone into docs\shots\.
#   scripts\shot.ps1 -Name M0_hello              saved rotated to landscape (as the player sees it)
#   scripts\shot.ps1 -Name M0_hello -NoRotate    keep the panel's native portrait orientation
# Uses screencap on the device + adb pull (PowerShell 5.1 '>' would corrupt binary output).
param(
    [Parameter(Mandatory = $true)][string]$Name,
    [switch]$NoRotate
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device

$dir = Join-Path $RepoRoot 'docs\shots'
New-Item -ItemType Directory -Force $dir | Out-Null
$out = Join-Path $dir "$Name.png"
$remote = '/data/local/tmp/sr_shot.png'
Invoke-Tool $Adb @('shell', 'screencap', '-p', $remote)
Invoke-Tool $Adb @('pull', $remote, $out)
Invoke-Tool $Adb @('shell', 'rm', $remote) -AllowFail

if (-not $NoRotate) {
    # screencap on 5.1 returns the native 480x854 portrait frame; the game is
    # landscape (rotation 90), so turn the image 90 degrees counter-clockwise.
    Add-Type -AssemblyName System.Drawing
    $tmp = $null
    $img = [System.Drawing.Image]::FromFile($out)
    try {
        if ($img.Height -gt $img.Width) {
            $img.RotateFlip([System.Drawing.RotateFlipType]::Rotate270FlipNone)
            $tmp = "$out.tmp.png"
            $img.Save($tmp, [System.Drawing.Imaging.ImageFormat]::Png)
        }
    } finally { $img.Dispose() }
    if ($tmp -and (Test-Path $tmp)) { Move-Item -Force $tmp $out }
}
Write-Host "SHOT $out"
