param(
    [string]$Qemu = '',
    [string]$Python = '',
    [ValidateRange(30,300)][int]$TimeoutSeconds = 120
)
. "$PSScriptRoot/../scripts/Common.ps1"

if (!$Python) {
    $Python = Find-Tool 'python.exe' 'SEYRIX_PYTHON'
    if (!(Test-Path -LiteralPath $Python -PathType Leaf)) {
        $fallbackPython = Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'
        if (Test-Path -LiteralPath $fallbackPython -PathType Leaf) { $Python = $fallbackPython }
    }
}
if (!$Qemu) { $Qemu = Get-Qemu }
foreach ($path in @($Python, $Qemu)) {
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Required executable is unavailable: $path" }
}
$Python = [IO.Path]::GetFullPath($Python)
$Qemu = [IO.Path]::GetFullPath($Qemu)
$share = Join-Path (Split-Path -Parent $Qemu) 'share'
$buildRoot = $script:Build
$iso = Join-Path $buildRoot 'seyrix.iso'
$buildMarker = Join-Path $buildRoot 'virtio-gpu-production-build.json'
$kernelMap = Join-Path $buildRoot 'kernel.map'
$verificationRoot = Join-Path $buildRoot 'verification/phase9g5e'
$keyPath = Join-Path $env:LOCALAPPDATA 'Seyrix/keys/gpu-auth-ed25519.seed'

function Invoke-PythonCase {
    param([string]$Runner, [string[]]$Arguments, [string]$FailureMessage)
    & $Python $Runner @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$FailureMessage (exit $LASTEXITCODE). Preserve the evidence bundles for diagnosis." }
}

function Invoke-AuthenticatedCase {
    param([string]$Scenario, [string]$Scope, [string]$OutputName)
    $runner = Join-Path $PSScriptRoot 'phase9g5d_ownership.py'
    $outputRoot = Join-Path $verificationRoot $OutputName
    New-Item -ItemType Directory -Force -Path $outputRoot | Out-Null
    Invoke-PythonCase $runner @(
        'run', '--qemu', $Qemu, '--share', $share, '--iso', $iso,
        '--build-marker', $buildMarker, '--kernel-map', $kernelMap,
        '--output-root', $outputRoot, '--timeout', "$TimeoutSeconds",
        '--scenario', $Scenario, '--scope', $Scope
    ) "Phase 9G.5E $Scope/$Scenario BIOS/QEMU run failed"
}

if (!(Test-Path -LiteralPath $keyPath -PathType Leaf)) {
    throw 'The host-only signing seed is unavailable outside the repository.'
}
if (!(Test-Path -LiteralPath $iso -PathType Leaf) -or
    !(Test-Path -LiteralPath $buildMarker -PathType Leaf) -or
    !(Test-Path -LiteralPath $kernelMap -PathType Leaf)) {
    throw 'Run the Phase 9G.5D baseline first to build the canonical production ISO and marker.'
}

$previousKey = $env:SEYRIX_GPU_AUTH_KEY
try {
    $env:SEYRIX_GPU_AUTH_KEY = [IO.Path]::GetFullPath($keyPath)

    & (Join-Path $PSScriptRoot 'VirtioGpuDriverHost.ps1')
    if (!$?) { throw 'VirtIO-GPU host fault-injection suite failed.' }

    & (Join-Path $PSScriptRoot 'Phase9G5D.ps1') -Qemu $Qemu -Python $Python -TimeoutSeconds $TimeoutSeconds
    if (!$?) { throw 'Phase 9G.5D BIOS/QEMU regressions failed.' }

    $legacyRunner = Join-Path $PSScriptRoot 'phase9g5c_ownership.py'
    $gpuAbsentRoot = Join-Path $verificationRoot 'gpu-absent'
    New-Item -ItemType Directory -Force -Path $gpuAbsentRoot | Out-Null
    Invoke-PythonCase $legacyRunner @(
        'run', '--qemu', $Qemu, '--share', $share, '--iso', $iso,
        '--build-marker', $buildMarker, '--kernel-map', $kernelMap,
        '--output-root', $gpuAbsentRoot, '--timeout', "$TimeoutSeconds",
        '--scenario', 'gpu-absent'
    ) 'Phase 9G.5C GPU-absent BIOS/QEMU regression failed'

    Invoke-AuthenticatedCase 'forged-signature' 'resources-v2' 'resource-invalid-authorization'
    Invoke-AuthenticatedCase 'forged-signature' 'scanout-v2' 'scanout-invalid-authorization'

    Invoke-AuthenticatedCase 'authorized' 'resources-v2' 'resource-only'
    Write-Host 'PASS: resource-only authorization completed before the scanout experiment.'

    Invoke-AuthenticatedCase 'authorized' 'scanout-v2' 'scanout'
    Write-Host "Phase 9G.5E evidence bundles: $verificationRoot"
    Write-Host 'Only pinned BIOS/QEMU TCG was exercised. No UEFI, physical GPU, physical disk, passthrough, Aero migration, or Phase 9G.6 operation was run.'
}
finally {
    if ($null -eq $previousKey) { Remove-Item Env:\SEYRIX_GPU_AUTH_KEY -ErrorAction SilentlyContinue }
    else { $env:SEYRIX_GPU_AUTH_KEY = $previousKey }
}
