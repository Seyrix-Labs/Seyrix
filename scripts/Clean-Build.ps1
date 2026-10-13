param(
    [switch]$Full,
    [switch]$Apply
)

# Compatibility entry point. Clean.ps1 owns the allowlist, dry-run and prompt.
& "$PSScriptRoot/Clean.ps1" -Full:$Full -Apply:$Apply
if (!$?) { throw 'Build cleanup failed.' }
