. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$objects=@()
foreach ($source in @('kernel/arch/x86_64/ioapic.c','kernel/interrupts/ioapic_model.c','kernel/interrupts/irq.c','kernel/core/string.c','tests/shared_host.c')) {
    $object=Join-Path $script:Build ('shared_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-DSEYRIX_IOAPIC_HOST=1','-ffreestanding','-fno-builtin','-fno-stack-protector','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/shared_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes; d=ctypes.CDLL(r'$script:Build/shared_host.dll'); n=d.shared_validate(); assert not n, f'shared_host.c:{n}'; print('PASS: production shared IOAPIC registration, dispatch, claims, exact EOI, removal, conflicts, bounded storm masking and vector quarantine.')")
