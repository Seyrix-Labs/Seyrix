. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
foreach ($source in @('kernel/core/string.c','kernel/drivers/block.c','kernel/drivers/ahci_model.c','kernel/drivers/physical_acceptance.c','tests/patriot_4k_host.c','tests/patriot_4k_ahci_host.c')) {
    $object=Join-Path $script:Build ('ahci_acceptance_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-DSEYRIX_PATRIOT_4K=1','-DSEYRIX_PHYSICAL_ACCEPTANCE=1','-DSEYRIX_STORAGE_IDENTITY=1','-DSEYRIX_AUTH_DIAGNOSTIC=1','-DSEYRIX_PARTITION_PREFLIGHT=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/patriot_4k_ahci_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/patriot_4k_ahci_host.dll').ahci_acceptance_contract(); assert not n, f'AHCI acceptance assertion line {n}'; print('PASS: actual acceptance AHCI fresh IDENTIFY, serial/controller/port/WWN/geometry/offline/duplicate/handle/GPT/signature/link rejection, disarmed/out-of-scratch submission, inactive reservation cannot authorize even exact 4KiB write or flush; zero destructive submissions.')")
