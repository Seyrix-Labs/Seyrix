param([switch]$SkipClean)
# Invoke the complete Phase0-3 suite; every live image requires Phase4 markers.
& "$PSScriptRoot/Phase3.ps1" -SkipClean:$SkipClean
if (!$?) { throw 'Phase4 complete regression suite failed.' }
Write-Host 'PASS: Phase4 userspace/isolation/stress and complete Phase0-3 regression suite.'
