param(
    [string]$Qemu = '',
    [string]$Python = '',
    [ValidateRange(30,600)][int]$TimeoutSeconds = 180
)
. "$PSScriptRoot/../scripts/Common.ps1"

if (!$Python) { $Python = Find-Tool 'python.exe' 'SEYRIX_PYTHON' }
if (!(Test-Path -LiteralPath $Python -PathType Leaf)) { throw "Python executable is missing: $Python" }
if (!$Qemu) { $Qemu = Get-Qemu }
if (!(Test-Path -LiteralPath $Qemu -PathType Leaf)) { throw "QEMU executable is missing: $Qemu" }
$Qemu = [IO.Path]::GetFullPath($Qemu)
$Python = [IO.Path]::GetFullPath($Python)
$share = Join-Path (Split-Path -Parent $Qemu) 'share'
$runner = Join-Path $PSScriptRoot 'phase9g5c_ownership.py'
$ownershipTests = Join-Path $PSScriptRoot 'phase9g5c_ownership_test.py'

& $Python -m py_compile $runner $ownershipTests
if ($LASTEXITCODE -ne 0) { throw 'Phase 9G.5C ownership verifier syntax check failed.' }
& $Python $ownershipTests
if ($LASTEXITCODE -ne 0) { throw 'Phase 9G.5C ownership verifier deterministic tests failed.' }

& "$PSScriptRoot/../scripts/Build.ps1"
if (!$?) { throw 'Normal production kernel build failed.' }
& "$PSScriptRoot/../scripts/New-Image.ps1"
if (!$?) { throw 'Normal production BIOS ISO build failed.' }

$buildRoot = $script:Build
$outputRoot = Join-Path $buildRoot 'verification/phase9g5c'
New-Item -ItemType Directory -Force -Path $outputRoot | Out-Null
$iso = Join-Path $buildRoot 'seyrix.iso'
$marker = Join-Path $buildRoot 'virtio-gpu-production-build.json'
$map = Join-Path $buildRoot 'kernel.map'
$runOutput = @(& $Python $runner run `
    --qemu $Qemu `
    --share $share `
    --iso $iso `
    --build-marker $marker `
    --kernel-map $map `
    --output-root $outputRoot `
    --timeout $TimeoutSeconds `
    --scenario all)
$runExit = $LASTEXITCODE
$runOutput | ForEach-Object { Write-Host $_ }
if ($runExit -ne 0) { throw "Phase 9G.5C BIOS QEMU workflow was rejected or incomplete (exit $runExit). Preserve the evidence bundles and inspect them before continuing." }
Write-Host "Phase 9G.5C BIOS evidence bundles: $outputRoot"
Write-Host 'UEFI was not booted. Explicit GPU opt-in remains blocked until the guest can authenticate same-run host evidence.'
