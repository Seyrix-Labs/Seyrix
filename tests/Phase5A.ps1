param([switch]$SkipClean)
. "$PSScriptRoot/../scripts/Common.ps1"
if (!$SkipClean) { & "$PSScriptRoot/../scripts/Clean.ps1" }
New-Item -ItemType Directory -Force "$script:Build/verification" | Out-Null
Start-Transcript -Path "$script:Build/verification/phase5a-suite.log" -Force | Out-Null
try {
    # Clean happens before the transcript is opened because Phase1 removes the
    # whole build tree. Its remaining clean-build and regression flow is intact.
    & "$PSScriptRoot/Phase4.ps1" -SkipClean
    if (!$?) { throw 'Complete Phase0–4 regression suite failed.' }
    & "$PSScriptRoot/../scripts/Build.ps1" -Regression
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($ram in @(64, 128, 256)) {
        & "$PSScriptRoot/Smoke.ps1" -MemoryMiB $ram -TimeoutSeconds 120
        foreach ($kind in @('serial','registers','qemu')) {
            Copy-Item -LiteralPath "$script:Build/smoke-$kind.log" -Destination "$script:Build/verification/Phase5A-$ram-$kind.log" -Force
        }
    }
    Write-Host 'PASS: Phase5A plus complete Phase0–4 regression suite at 64, 128 and 256 MiB.'
} finally {
    # Leave the ordinary normal boot image available even if a validation fails.
    & "$PSScriptRoot/../scripts/Build.ps1" -Regression
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    Stop-Transcript | Out-Null
}
