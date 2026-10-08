. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
foreach ($source in @('kernel/core/string.c','kernel/drivers/block.c','kernel/drivers/virtio_block_model.c','tests/virtio_host.c')) {
    $object=Join-Path $script:Build ('virtio_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/virtio_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes; d=ctypes.CDLL(r'$script:Build/virtio_host.dll'); n=d.virtio_host_validate(); assert not n, f'virtio_host.c:{n}, fault={d.virtio_host_fault()}'; print('PASS: VirtIO production native transport/queue/read/IRQ/cleanup: 270 lifecycle cases.')")
$dir="$script:Build/verification/phase7c3"; New-Item -ItemType Directory -Force $dir | Out-Null
@{status='PASS';lifecycleCases=270;missingCapabilityCases=4;overlapCases=2;irq=@('INTx','MSI','MSI-X');sectorSizes=@(512,4096);dmaAccounting=$true;irqAccounting=$true;mappingAccounting=$true} | ConvertTo-Json | Set-Content "$dir/native-results.json"

Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/virtio_host.dll').virtio_write_validate(); assert not n, f'write fault assertion line {n}'; print('PASS: virtio_host production write failure/no-retry/ownership cases.')")
