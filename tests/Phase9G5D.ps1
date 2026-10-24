param(
    [string]$Qemu = '',
    [string]$Python = '',
    [ValidateRange(30,300)][int]$TimeoutSeconds = 120
)
. "$PSScriptRoot/../scripts/Common.ps1"

if (!$Python) { $Python = Find-Tool 'python.exe' 'SEYRIX_PYTHON' }
if (!(Test-Path -LiteralPath $Python -PathType Leaf)) {
    $fallbackPython = 'C:\Users\quake\.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe'
    if (Test-Path -LiteralPath $fallbackPython -PathType Leaf) { $Python = $fallbackPython }
}
if (!(Test-Path -LiteralPath $Python -PathType Leaf)) { throw 'Python executable is unavailable.' }
if (!$Qemu) { $Qemu = Get-Qemu }
if (!(Test-Path -LiteralPath $Qemu -PathType Leaf)) { throw 'Pinned QEMU executable is unavailable.' }
$Qemu = [IO.Path]::GetFullPath($Qemu)
$Python = [IO.Path]::GetFullPath($Python)
$share = Join-Path (Split-Path -Parent $Qemu) 'share'

& "$PSScriptRoot/../scripts/Build.ps1"
if (!$?) { throw 'Normal production kernel build failed.' }
& "$PSScriptRoot/../scripts/New-Image.ps1"
if (!$?) { throw 'Canonical BIOS ISO build failed.' }
& "$PSScriptRoot/BuildVirtioGpuAuthHost.ps1"
if (!$?) { throw 'Host-only Ed25519 signer/verifier build failed.' }

$runner = Join-Path $PSScriptRoot 'phase9g5d_ownership.py'
$authTests = Join-Path $PSScriptRoot 'phase9g5d_auth_test.py'
$legacyProofTests = Join-Path $PSScriptRoot 'phase9g5c_ownership_test.py'
& $Python -m py_compile $runner $authTests $legacyProofTests
if ($LASTEXITCODE -ne 0) { throw 'Phase 9G.5D Python syntax verification failed.' }
& $Python $legacyProofTests
if ($LASTEXITCODE -ne 0) { throw 'Phase 9G.5C ownership proof regression tests failed.' }
& $Python $authTests
if ($LASTEXITCODE -ne 0) { throw 'Phase 9G.5D Ed25519, replay, and QEMU profile rejection tests failed.' }

$keyPath = Join-Path $env:LOCALAPPDATA 'Seyrix\keys\gpu-auth-ed25519.seed'
if (!(Test-Path -LiteralPath $keyPath -PathType Leaf)) {
    throw 'The host-only signing seed is unavailable outside the repository.'
}
$previousKey = $env:SEYRIX_GPU_AUTH_KEY
try {
    $env:SEYRIX_GPU_AUTH_KEY = $keyPath
    $buildRoot = $script:Build
    $outputRoot = Join-Path $buildRoot 'verification/phase9g5d'
    New-Item -ItemType Directory -Force -Path $outputRoot | Out-Null
    $runOutput = @(& $Python $runner run `
        --qemu $Qemu `
        --share $share `
        --iso (Join-Path $buildRoot 'seyrix.iso') `
        --build-marker (Join-Path $buildRoot 'virtio-gpu-production-build.json') `
        --kernel-map (Join-Path $buildRoot 'kernel.map') `
        --output-root $outputRoot `
        --timeout $TimeoutSeconds `
        --scenario all)
    $runExit = $LASTEXITCODE
    $runOutput | ForEach-Object { Write-Host $_ }
    if ($runExit -ne 0) {
        throw "Phase 9G.5D BIOS/QEMU handoff failed (exit $runExit). Preserve the evidence bundles for diagnosis."
    }
    Write-Host "Phase 9G.5D BIOS/QEMU evidence bundles: $outputRoot"
    Write-Host 'Only the pinned BIOS/QEMU TCG profile was exercised; UEFI, hardware GPUs, disks, and passthrough were not used.'
}
finally {
    if ($null -eq $previousKey) { Remove-Item Env:\SEYRIX_GPU_AUTH_KEY -ErrorAction SilentlyContinue }
    else { $env:SEYRIX_GPU_AUTH_KEY = $previousKey }
}
