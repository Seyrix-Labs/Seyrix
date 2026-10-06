param([switch]$SkipClean)
. "$PSScriptRoot/../scripts/Common.ps1"
if (!$SkipClean) { & "$PSScriptRoot/../scripts/Clean.ps1" }
New-Item -ItemType Directory -Force "$script:Build/verification" | Out-Null
Start-Transcript -Path "$script:Build/verification/phase1-suite.log" -Force | Out-Null
function Save-Evidence {
    param([string]$Name, [switch]$NoRegisters)
    $kinds = @('serial', 'qemu')
    if (!$NoRegisters) { $kinds += 'registers' }
    foreach ($kind in $kinds) {
        Copy-Item -LiteralPath "$script:Build/smoke-$kind.log" -Destination "$script:Build/verification/$Name-$kind.log"
    }
}
function Invoke-Phase1Suite {
try {
    & "$PSScriptRoot/../scripts/Validate-Tools.ps1"
    & "$PSScriptRoot/../scripts/Build.ps1" -Regression
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($ram in @(64, 128, 256)) {
        & "$PSScriptRoot/Smoke.ps1" -MemoryMiB $ram
        Save-Evidence "Normal-$ram"
    }
    foreach ($mode in @('Divide', 'InvalidOpcode', 'PageFault', 'Guard', 'StackOverflow', 'WriteProtect', 'NoExecute', 'MissingResponse', 'MalformedResponse', 'Memory')) {
        & "$PSScriptRoot/../scripts/Build.ps1" -Regression -Test $mode
        & "$PSScriptRoot/Inspect-Elf.ps1"
        & "$PSScriptRoot/../scripts/New-Image.ps1"
        & "$PSScriptRoot/Smoke.ps1" -Test $mode
        Save-Evidence $mode
    }
    & "$PSScriptRoot/../scripts/Build.ps1" -Regression -PanicTest
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/Smoke.ps1" -PanicTest
    Save-Evidence 'Panic'
    $previousCompiler = $env:SEYRIX_CLANG
    try {
        $env:SEYRIX_CLANG = Join-Path $script:Build 'deliberately-missing-clang.exe'
        $rejected = $false
        try { & "$PSScriptRoot/../scripts/Configure.ps1" } catch {
            if ($_.Exception.Message -notmatch 'SEYRIX_CLANG points to a missing executable') { throw }
            $rejected = $true
        }
        if (!$rejected) { throw 'Missing compiler negative control did not fail.' }
        Write-Host 'PASS: missing compiler rejected.'
    } finally { $env:SEYRIX_CLANG = $previousCompiler }
} finally {
    # Always restore the normal deliverable; failures are still propagated.
    & "$PSScriptRoot/../scripts/Build.ps1" -Regression
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/Smoke.ps1"
    Save-Evidence 'Final-Normal'
}
# A mismatched expectation must fail against the restored normal image.
$rejected = $false
try { & "$PSScriptRoot/Smoke.ps1" -PanicTest -TimeoutSeconds 3 } catch {
    if ($_.Exception.Message -notmatch 'Boot smoke test timed out') { throw }
    $rejected = $true
}
if (!$rejected) { throw 'Smoke negative control did not fail.' }
Save-Evidence 'Negative-Smoke' -NoRegisters
Write-Host 'PASS: smoke negative control rejected mismatched image.'
& "$PSScriptRoot/Smoke.ps1"
Write-Host 'PASS: Phase 1 suite; normal ISO restored and retested.'
}
try { Invoke-Phase1Suite } finally { Stop-Transcript | Out-Null }
