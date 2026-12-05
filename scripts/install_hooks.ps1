# Survive Royale - install the git pre-commit hook (PLAN.md 6.5).
#   scripts\install_hooks.ps1
# The hook runs verify_map.ps1 when a commit touches the generator (tools/baker,
# shared), assets/*.bin or config/map_lock.txt, and blocks it if the locked map
# would change.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
$hook = Join-Path $RepoRoot '.git\hooks\pre-commit'
$body = @'
#!/bin/sh
# Survive Royale: keep the locked map reproducible (scripts/install_hooks.ps1).
if git diff --cached --name-only | grep -qE '^(tools/baker/|shared/|assets/(map|props)\.bin|config/map_lock\.txt)'; then
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/verify_map.ps1 || exit 1
fi
exit 0
'@
[IO.File]::WriteAllText($hook, $body.Replace("`r`n", "`n"), (New-Object System.Text.ASCIIEncoding))
Write-Host "HOOK OK $hook"
