param([string]$Seed='', [string]$NormalIso='')
. "$PSScriptRoot/../scripts/Common.ps1"
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
if (!$Seed) { $Seed="$script:Build/verification/phase8c/sxfs-disposable.img" }
if (!$NormalIso) { $NormalIso="$script:Build/verification/phase8c/artifacts/seyrix.iso" }
$directory="$script:Build/verification/phase8c/live"
Invoke-Tool $python @("$PSScriptRoot/phase8c_live_qemu.py",'--qemu',(Get-Qemu),'--iso',$NormalIso,'--seed',$Seed,'--out',"$directory/baseline",'--stage','0')
try {
    foreach ($stage in @(1,2,3)) {
        & "$script:Root/scripts/Build.ps1" -Phase8C -Phase8CInterruptionStage $stage -BootCheckpoint 0
        if (!$?) { throw 'Live fixture build failed.' }
        & "$script:Root/scripts/New-Image.ps1" -Phase8C
        if (!$?) { throw 'Live fixture image failed.' }
        $artifacts="$directory/stage$stage/artifacts"; New-Item -ItemType Directory -Force $artifacts | Out-Null
        foreach ($name in @('seyrix.iso','seyrix-kernel.elf','kernel.map','initramfs.sxr','sxfstest.elf')) { Copy-Item -LiteralPath "$script:Build/$name" -Destination "$artifacts/$name" -Force }
        Invoke-Tool $python @("$PSScriptRoot/phase8c_live_qemu.py",'--qemu',(Get-Qemu),'--iso',"$artifacts/seyrix.iso",'--recover-iso',$NormalIso,'--seed',"$directory/baseline/live-disposable.img",'--out',"$directory/stage$stage",'--stage',"$stage")
    }
} finally {
    & "$script:Root/scripts/Build.ps1" -Phase8C -BootCheckpoint 0
    & "$script:Root/scripts/New-Image.ps1" -Phase8C
}
