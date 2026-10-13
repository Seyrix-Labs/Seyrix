param([switch]$SkipRegression, [ValidatePattern('^phase8d(?:-[a-z0-9]+)?$')][string]$EvidenceName='phase8d', [switch]$SnapshotPriorEvidence)
. "$PSScriptRoot/../scripts/Common.ps1"
$directory = "$script:Build/verification/$EvidenceName"
New-Item -ItemType Directory -Force $directory | Out-Null
if (!$SkipRegression -and !(Test-Path -LiteralPath "$directory/prior-phase8c")) {
    $prior = Join-Path $directory 'prior-phase8c'
    if ($SnapshotPriorEvidence) {
        Copy-Item -LiteralPath "$script:Build/verification/phase8c" -Destination $prior -Recurse
    } else {
        $files = @(Get-ChildItem -LiteralPath "$script:Build/verification/phase8c" -File -Force -Recurse)
        [pscustomobject]@{
            mode='reference-only'
            path='build/verification/phase8c'
            files=$files.Count
            bytes=[int64](($files | Measure-Object -Property Length -Sum).Sum)
            lastWriteUtc=(Get-Item -LiteralPath "$script:Build/verification/phase8c").LastWriteTimeUtc.ToString('o')
        } | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$directory/prior-phase8c-manifest.json"
    }
}
Start-Transcript -Path "$directory/suite.log" -Force | Out-Null
$results = @()
@{ status='RUNNING'; fullRegressionRequested=(!$SkipRegression) } | ConvertTo-Json |
    Set-Content "$directory/runner-summary.json"
try {
    & "$script:Root/scripts/Build.ps1" -Regression
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$script:Root/scripts/New-Image.ps1"
    Copy-Item "$script:Build/seyrix-kernel.elf" "$directory/regression-kernel.elf" -Force
    Copy-Item "$script:Build/seyrix.iso" "$directory/regression.iso" -Force
    Get-ChildItem "$script:Root/kernel" -Recurse -File |
        Where-Object { $_.Extension -in @('.c','.h','.S') } |
        ForEach-Object { @{ path=$_.FullName.Substring($script:Root.Length+1); sha256=(Get-FileHash $_.FullName).Hash } } |
        ConvertTo-Json -Depth 4 | Set-Content "$directory/source-sha256.json"
    @('regression-kernel.elf','regression.iso') | ForEach-Object {
        @{ path=$_; sha256=(Get-FileHash "$directory/$_").Hash }
    } | ConvertTo-Json | Set-Content "$directory/artifact-sha256.json"
    foreach ($ram in @(64,128,256)) {
        & "$PSScriptRoot/Smoke.ps1" -MemoryMiB $ram -TimeoutSeconds 120
        if (!$?) { throw "Phase8D QEMU failed at $ram MiB." }
        $serial = Get-Content "$script:Build/smoke-serial.log" -Raw
        foreach ($marker in @(
            'PASS: Phase8D regions zero-fill, overlap, alignment, overflow, stack reservations, limits, isolation, active protect/unmap and I/O pin.',
            'PASS: Phase8D real PMM exhaustion, partial region/table rollback and exact recovery.',
            'PASS: Phase8D anonymous read-only write fault contained.',
            'PASS: Phase8D anonymous NX execution fault contained.',
            'PASS: Phase8D real blocked diagnostic worker cancellation, busy-state unwind and exact PMM recovery.',
            'PASS: Phase8D VFS worker retains cancelled blocked syscall request/argument stacks through yield and repeated exact recovery.',
            'PASS: Phase8D multi-page usercopy, RO destination, bad tail atomicity, canonical/overflow/kernel rejection and zero-length compatibility.',
            'PASS: Process termination deferred through outstanding filesystem I/O ownership.',
            'PASS: Phase4 fault containment and 100 process cycles with exact PMM recovery.',
            'PASS: Phase5B filetest 20 production syscall cycles with exact PMM and handle recovery.')) {
            if (!$serial.Contains($marker)) { throw "Missing acceptance: $marker" }
        }
        $counts = @{}
        foreach ($name in @('baseline','final')) {
            if ($serial -notmatch ('Phase8D PMM ' + $name + ': 0x([0-9a-f]+)')) { throw "Missing PMM $name" }
            $counts[$name] = [Convert]::ToUInt64($Matches[1],16)
        }
        if ($counts.baseline -ne $counts.final) { throw 'Phase8D frame leak.' }
        foreach ($kind in @('serial','registers','qemu','stdout')) {
            Copy-Item "$script:Build/smoke-$kind.log" "$directory/ram-$ram-$kind.log" -Force
        }
        Copy-Item "$script:Build/smoke-result.json" "$directory/ram-$ram-result.json" -Force
        $results += @{ ramMiB=$ram; status='PASS'; runnerExit=0; baseline=$counts.baseline; final=$counts.final; cpuCount=1; acceleration='tcg' }
        $results | ConvertTo-Json -Depth 5 | Set-Content "$directory/results.json"
    }
    if (!$SkipRegression) {
        & "$PSScriptRoot/Phase5C.ps1" -SkipClean
        if (!$?) { throw 'Phase0-5C regression failed.' }
        & "$PSScriptRoot/PhysicalOwnershipFence.ps1"
        & "$PSScriptRoot/PhysicalBlockHost.ps1"
        & "$PSScriptRoot/Fat32Host.ps1"
        & "$PSScriptRoot/SxfsV3VfsHost.ps1"
        & "$PSScriptRoot/Phase8C.ps1" -SkipRegression
        if (!$?) { throw 'Phase8C regression failed.' }
        & "$PSScriptRoot/Phase7E.ps1"
        if (!$?) { throw 'Power regression failed.' }
    }
} catch {
    @{ status='FAIL'; error=$_.Exception.Message; completedMemoryProfiles=$results } |
        ConvertTo-Json -Depth 6 | Set-Content "$directory/runner-summary.json"
    throw
} finally {
    & "$script:Root/scripts/Build.ps1"
    & "$script:Root/scripts/New-Image.ps1"
    Stop-Transcript | Out-Null
}
@{ memoryMatrix=$results; fullRegressionExecuted=(!$SkipRegression); status='PASS'; productionIsoSHA256=(Get-FileHash "$script:Build/seyrix.iso").Hash } |
    ConvertTo-Json -Depth 6 | Set-Content "$directory/runner-summary.json"
if ($SkipRegression) { Write-Host 'PASS: Phase8D memory matrix. Regression acceptance requires a separate completed full run.' }
else { Write-Host 'PASS: Phase8D memory matrix and full configured regressions; ordinary production image restored.' }
