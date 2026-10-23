param(
    [string]$Qemu = '',
    [string]$Python = '',
    [ValidateRange(15,600)][int]$TimeoutSeconds = 90
)
. "$PSScriptRoot/Common.ps1"

if (!$Python) { $Python = Find-Tool 'python.exe' 'SEYRIX_PYTHON' }
if (!(Test-Path -LiteralPath $Python -PathType Leaf)) { throw "Python executable is missing: $Python" }
if (!$Qemu) { $Qemu = Get-Qemu }
if (!(Test-Path -LiteralPath $Qemu -PathType Leaf)) { throw "QEMU executable is missing: $Qemu" }
$Qemu = [IO.Path]::GetFullPath($Qemu)
$Python = [IO.Path]::GetFullPath($Python)
$share = Join-Path (Split-Path -Parent $Qemu) 'share'
$uefiCode = $env:SEYRIX_UEFI_CODE
$uefiVars = $env:SEYRIX_UEFI_VARS
if (!$uefiCode) { $uefiCode = Join-Path $share 'edk2-x86_64-code.fd' }
if (!$uefiVars) { $uefiVars = Join-Path $share 'edk2-i386-vars.fd' }
foreach ($path in @($uefiCode,$uefiVars)) {
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing UEFI firmware evidence file: $path" }
}
$runner = Join-Path $PSScriptRoot '../tests/phase9g5b_ownership.py'
$negativeTests = Join-Path $PSScriptRoot '../tests/phase9g5b_ownership_test.py'

& $Python -m py_compile $runner $negativeTests
if ($LASTEXITCODE -ne 0) { throw 'Phase 9G.5B host verifier syntax check failed.' }
& $Python $negativeTests
if ($LASTEXITCODE -ne 0) { throw 'Phase 9G.5B ownership verifier negative tests failed.' }

& "$PSScriptRoot/Build.ps1" -FramebufferOwnershipDiagnostic
if (!$?) { throw 'Phase 9G.5B isolated diagnostic build failed.' }
$buildRoot = Join-Path $script:Build 'framebuffer-ownership-diagnostic'
$outputRoot = Join-Path $script:Build 'verification/phase9g5b'
New-Item -ItemType Directory -Force -Path $outputRoot | Out-Null
$iso = Join-Path $buildRoot 'seyrix-framebuffer-ownership-diagnostic.iso'
$marker = Join-Path $buildRoot 'framebuffer-ownership-build.json'
$map = Join-Path $buildRoot 'kernel.map'
$runOutput = @(& $Python $runner run `
    --qemu $Qemu `
    --share $share `
    --iso $iso `
    --build-marker $marker `
    --kernel-map $map `
    --uefi-code $uefiCode `
    --uefi-vars $uefiVars `
    --output-root $outputRoot `
    --timeout $TimeoutSeconds)
$runExit = $LASTEXITCODE
$runOutput | ForEach-Object { Write-Host $_ }
if ($runExit -notin @(0,1)) { throw "Phase 9G.5B QEMU run was incomplete with exit $runExit. Preserve and inspect the partial evidence bundle above." }
$runIdLine = $runOutput | Where-Object { $_ -match '^RUN_ID=[0-9a-f]{32}$' } | Select-Object -Last 1
$bundleLine = $runOutput | Where-Object { $_ -match '^BUNDLE=' } | Select-Object -Last 1
if (!$runIdLine -or !$bundleLine) { throw 'Phase 9G.5B runner omitted its run identity or evidence bundle path.' }
$runId = $runIdLine.Substring('RUN_ID='.Length)
$bundle = $bundleLine.Substring('BUNDLE='.Length)
& $Python $runner verify --bundle $bundle --expected-run-id $runId
if ($LASTEXITCODE -ne 0) { throw 'Phase 9G.5B saved evidence bundle failed independent re-verification.' }
Write-Host "Phase 9G.5B evidence bundle: $bundle"
if ($runExit -ne 0) { throw 'Phase 9G.5B ownership verifier returned REJECTED after independent re-verification; Phase 9G.5C remains NO-GO.' }
Write-Host 'UEFI: BLOCKED; no UEFI boot was attempted with a firmware profile that may initialize VirtIO-GPU.'
