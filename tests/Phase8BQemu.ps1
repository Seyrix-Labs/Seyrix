param([switch]$Production)
. "$PSScriptRoot/../scripts/Common.ps1"
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$output="$script:Build/verification/phase8b"
if ($Production) {
    Invoke-Tool $python @("$PSScriptRoot/phase8b_qemu.py",'--qemu',(Get-Qemu),'--iso',"$script:Build/seyrix.iso",'--out',"$output/production-protection",'--production')
    return
}
$artifacts="$output/artifacts"; New-Item -ItemType Directory -Force $artifacts | Out-Null
foreach ($name in @('seyrix.iso','seyrix-kernel.elf','kernel.map','initramfs.sxr','sxfstest.elf')) { Copy-Item -LiteralPath "$script:Build/$name" -Destination "$artifacts/$name" -Force }
Invoke-Tool $python @("$PSScriptRoot/phase8b_qemu.py",'--qemu',(Get-Qemu),'--iso',"$script:Build/seyrix.iso",'--out',$output)
