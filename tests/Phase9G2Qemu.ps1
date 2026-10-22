. "$PSScriptRoot/../scripts/Common.ps1"
& "$PSScriptRoot/../scripts/Build.ps1" -VirtioGpuTest -BootCheckpoint 0
if (!$?) { throw 'VirtioGpuTest isolated kernel/ISO build failed.' }
$qemu=Get-Qemu
$firmware=Get-UefiFirmware
$python=if ($env:SEYRIX_PYTHON) {
    if (!(Test-Path -LiteralPath $env:SEYRIX_PYTHON -PathType Leaf)) { throw "SEYRIX_PYTHON points to a missing executable: $env:SEYRIX_PYTHON" }
    [IO.Path]::GetFullPath($env:SEYRIX_PYTHON)
} else {
    $runtimePython=Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'
    if (Test-Path -LiteralPath $runtimePython -PathType Leaf) { $runtimePython } else { Find-Tool 'python3' 'SEYRIX_PYTHON' }
}
$iso=Join-Path $script:Build 'virtio-gpu-test/seyrix-virtio-gpu-test.iso'
$output=Join-Path $script:Build 'verification/phase9g2'
& $python "$PSScriptRoot/phase9g2_qemu.py" --qemu $qemu --iso $iso --uefi-code $firmware.Code --uefi-vars $firmware.Vars --output $output
if ($LASTEXITCODE -ne 0) { throw 'Phase 9G.2 BIOS/UEFI QEMU verification failed.' }
