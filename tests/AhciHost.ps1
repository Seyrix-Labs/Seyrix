. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
foreach ($source in @('kernel/core/string.c','kernel/drivers/block.c','kernel/drivers/ahci_model.c','tests/ahci_host.c')) {
    $object=Join-Path $script:Build ('ahci_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/ahci_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes; d=ctypes.CDLL(r'$script:Build/ahci_host.dll'); n=d.ahci_host_validate(); assert not n, f'ahci_host.c:{n}, fault={d.ahci_host_fault()}'; print('PASS: production AHCI CAP/BAR/PI/ownership/reset/ports/IDENTIFY/LBA48/512/4096/32-bit DMA/PRDT/ranges/bounce/IRQ-only sleeping completion/timeouts/task/FIS/link/controller failure/cleanup/quarantine; 180 lifecycle cases plus model checks and 9 cached physical diagnostic failure cases and 15 pre-reset-link recovery cases (5 scenarios x 3 IRQ modes).')")

Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/ahci_host.dll').ahci_write_validate(); assert not n, f'write fault assertion line {n}'; print('PASS: ahci_host production write failure/no-retry/ownership cases.')")
