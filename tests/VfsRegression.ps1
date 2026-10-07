. "$PSScriptRoot/../scripts/Common.ps1"
New-Item -ItemType Directory -Force "$script:Build/verification/phase7b" | Out-Null
try {
    & "$PSScriptRoot/../scripts/Build.ps1" -Regression
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($ram in @(64,128,256)) {
        & "$PSScriptRoot/Smoke.ps1" -MemoryMiB $ram -TimeoutSeconds 120
        $serial=Get-Content -LiteralPath "$script:Build/smoke-serial.log" -Raw
        foreach ($marker in @('PASS: Phase5B archive header, truncation, sizes, traversal, type, overlap, bounds and duplicate rejection.',
            'PASS: Phase5B handle pool exhaustion, descriptor isolation and process cleanup with exact recovery.',
            'PASS: Phase5B filetest 20 production syscall cycles with exact PMM and handle recovery.')) {
            if (!$serial.Contains($marker)) { throw "VFS regression missing marker: $marker" }
        }
        if ([regex]::Matches($serial,'USER: Phase5B contents, pointers, descriptors, seeks, exhaustion and leaked-exit assertions passed').Count -ne 20) { throw 'Missing production filetest repetitions.' }
        Copy-Item -LiteralPath "$script:Build/smoke-serial.log" -Destination "$script:Build/verification/phase7b/initramfs-$ram-serial.log" -Force
        Write-Host "PASS: preserved initramfs/VFS parser, descriptors and 20 production syscall/exit cycles at $ram MiB."
    }
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
}
