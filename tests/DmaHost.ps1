. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
foreach ($source in @('kernel/core/string.c','kernel/memory/pmm.c','kernel/memory/dma.c','tests/dma_host.c')) {
    $object=Join-Path $script:Build ('dma_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/dma_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes; d=ctypes.CDLL(r'$script:Build/dma_host.dll'); n=d.dma_host_validate(); assert not n, f'dma_host.c:{n}'; print('PASS: PMM reserve-preserving allocation, pin saturation, DMA ownership transitions, constrained allocation, stale handles, SG teardown, and permanent uncertain-DMA quarantine.')")
