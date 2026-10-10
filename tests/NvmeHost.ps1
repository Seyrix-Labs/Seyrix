. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
foreach ($source in @('kernel/core/string.c','kernel/drivers/block.c','kernel/drivers/nvme_model.c','tests/nvme_host.c')) {
    $object=Join-Path $script:Build ('nvme_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/nvme_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes; d=ctypes.CDLL(r'$script:Build/nvme_host.dll'); n=d.nvme_host_validate(); assert not n, f'nvme_host.c:{n}'; print('PASS: production NVMe initialization, IRQ-only sleeping completion, queue wrap, CAP/page/ready/fatal/Identify/CID/status/timeouts/full-queue rejection, release and DMA quarantine.')")

Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/nvme_host.dll').nvme_write_validate(); assert not n, f'write fault assertion line {n}'; print('PASS: nvme_host production write failure/no-retry/ownership cases.')")

Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/nvme_host.dll').nvme_retire_validate(); assert not n, f'retirement assertion line {n}'; print('PASS: test-only NVMe retirement guards ownership, durability and quarantine; submits no commands.')")
