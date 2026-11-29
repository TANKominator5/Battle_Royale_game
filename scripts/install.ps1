# Survive Royale - install the built APK on the connected phone.
#   scripts\install.ps1                 installs build\survive-royale.apk (keeps app data)
#   scripts\install.ps1 -Fresh          uninstalls first (use after a signing-key change)
param(
    [string]$Apk,
    [switch]$Fresh
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Assert-Device

if (-not $Apk) { $Apk = Join-Path $RepoRoot "build\$ApkName" }
if (-not (Test-Path $Apk)) { throw "APK not found: $Apk (run scripts\build.ps1 first)" }

if ($Fresh) {
    Write-Host "== uninstall $PackageName"
    Invoke-Tool $Adb @('uninstall', $PackageName) -AllowFail
}

Write-Host "== install $Apk"
Invoke-Tool $Adb @('install', '-r', $Apk) -AllowFail
if ($LASTEXITCODE -ne 0) {
    Write-Host 'Install failed. If the message says UPDATE_INCOMPATIBLE (different signing key), run: scripts\install.ps1 -Fresh'
    exit 1
}
Write-Host 'INSTALL OK'
