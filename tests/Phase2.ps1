param([switch]$SkipClean)
. "$PSScriptRoot/../scripts/Common.ps1"
# Phase 1 suite includes clean build, all old fault/memory/panic/negative tests,
# multiple RAM sizes, and always restores a production ISO.
& "$PSScriptRoot/Phase1.ps1" -SkipClean:$SkipClean
Start-Transcript -Path "$script:Build/verification/phase2-suite.log" -Force | Out-Null
function Save-Phase2Evidence {
    param([string]$Name, [switch]$Pic)
    $kinds = @('serial', 'registers', 'qemu')
    if ($Pic) { $kinds += 'pic' }
    foreach ($kind in $kinds) {
        Copy-Item -LiteralPath "$script:Build/smoke-$kind.log" -Destination "$script:Build/verification/$Name-$kind.log"
    }
}
try {
    try {
        & "$PSScriptRoot/../scripts/Build.ps1" -Regression -Test Timer
        & "$PSScriptRoot/Inspect-Elf.ps1"
        & "$PSScriptRoot/../scripts/New-Image.ps1"
        & "$PSScriptRoot/Smoke.ps1" -Test Timer -TimeoutSeconds 90
        Save-Phase2Evidence 'Extended-Timer' -Pic
        & "$PSScriptRoot/../scripts/Build.ps1" -Regression -Test Unrouted
        & "$PSScriptRoot/Inspect-Elf.ps1"
        & "$PSScriptRoot/../scripts/New-Image.ps1"
        & "$PSScriptRoot/Smoke.ps1" -Test Unrouted
        Save-Phase2Evidence 'Unrouted'
    } finally {
        & "$PSScriptRoot/../scripts/Build.ps1" -Regression
        & "$PSScriptRoot/Inspect-Elf.ps1"
        & "$PSScriptRoot/../scripts/New-Image.ps1"
        foreach ($ram in @(64, 128, 256)) {
            & "$PSScriptRoot/Smoke.ps1" -MemoryMiB $ram
            Save-Phase2Evidence "Phase2-Normal-$ram" -Pic
        }
    }
    Write-Host 'PASS: Phase 2 suite, all Phase 0/1 regressions, normal ISO restored.'
} finally { Stop-Transcript | Out-Null }
