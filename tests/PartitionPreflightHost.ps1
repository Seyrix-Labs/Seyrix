. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
foreach ($source in @('kernel/core/string.c','kernel/drivers/ahci_model.c','tests/partition_preflight_host.c')) {
    $object=Join-Path $script:Build ('preflight_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-DSEYRIX_STORAGE_IDENTITY=1','-DSEYRIX_PARTITION_PREFLIGHT=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/preflight_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/preflight_host.dll').preflight_opcode_contract(); assert not n, f'opcode failure {n-1}'; print('PASS: all 256 ATA opcodes checked; preflight permits IDENTIFY and READ DMA EXT only; every write and flush opcode rejected.')")
