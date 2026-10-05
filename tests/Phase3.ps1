param([switch]$SkipClean)
# Phase 2 includes all Phase 0/1 checks; normal boots now require Phase 3 markers.
& "$PSScriptRoot/Phase2.ps1" -SkipClean:$SkipClean
if (!$?) { throw 'Phase 3 regression suite failed.' }
Write-Host 'PASS: Phase 3 scheduler and complete Phase 0-2 regression suite.'
