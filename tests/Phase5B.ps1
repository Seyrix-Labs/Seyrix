param([switch]$SkipClean)
. "$PSScriptRoot/../scripts/Common.ps1"
if (!$SkipClean) { & "$PSScriptRoot/../scripts/Clean.ps1" }
New-Item -ItemType Directory -Force "$script:Build/verification" | Out-Null
Start-Transcript -Path "$script:Build/verification/phase5b-suite.log" -Force | Out-Null
try {
    & "$PSScriptRoot/Phase5A.ps1" -SkipClean
    if (!$?) { throw 'Complete Phase0-5A regression suite failed.' }
    & "$PSScriptRoot/../scripts/Build.ps1" -Regression
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($ram in @(64,128,256)) {
        & "$PSScriptRoot/Smoke.ps1" -MemoryMiB $ram -TimeoutSeconds 120
        $serial = Get-Content -LiteralPath "$script:Build/smoke-serial.log" -Raw
        foreach ($marker in @('PASS: Phase5B validated initramfs mounted at root.',
            'PASS: Phase5B archive header, truncation, sizes, traversal, type, overlap, bounds and duplicate rejection.',
            'PASS: Phase5B handle pool exhaustion, descriptor isolation and process cleanup with exact recovery.',
            'PASS: Phase5B filetest 20 production syscall cycles with exact PMM and handle recovery.')) {
            if (!$serial.Contains($marker)) { throw "Missing Phase5B acceptance: $marker" }
        }
        if ([regex]::Matches($serial,'USER: Phase5B contents, pointers, descriptors, seeks, exhaustion and leaked-exit assertions passed').Count -ne 20 -or
            [regex]::Matches($serial,'USER: Seyrix Phase 5B').Count -ne 20) { throw 'Missing actual file contents or filetest executions.' }
        $counts = @{}
        foreach ($name in @('PMM baseline','PMM final','open handles final','cycles')) {
            if ($serial -notmatch ('Phase5B ' + $name + ': 0x([0-9a-f]+)')) { throw "Missing count $name" }
            $counts[$name] = [Convert]::ToUInt64($Matches[1],16)
        }
        if ($counts['PMM baseline'] -ne $counts['PMM final'] -or $counts['open handles final'] -ne 0 -or $counts['cycles'] -ne 20) { throw 'Phase5B exact recovery failed.' }
        foreach ($kind in @('serial','registers','qemu')) {
            Copy-Item -LiteralPath "$script:Build/smoke-$kind.log" -Destination "$script:Build/verification/Phase5B-$ram-$kind.log" -Force
        }
    }
    Write-Host 'PASS: Phase5B and complete Phase0-5A chain at 64/128/256 MiB; zero leaks and invariant failures.'
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1" -Regression
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    Stop-Transcript | Out-Null
}
