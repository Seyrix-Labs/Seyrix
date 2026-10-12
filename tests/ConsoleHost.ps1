. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
foreach ($source in @('kernel/drivers/console.c','kernel/drivers/keyboard.c','kernel/drivers/ps2_keyboard.c','kernel/drivers/usb/hid_keyboard.c','tests/console_host.c')) {
    $object=Join-Path $script:Build ('console_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-I',"$script:Root/kernel/include/third_party",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/console_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes, concurrent.futures; d=ctypes.CDLL(r'$script:Build/console_host.dll'); n=d.console_host_validate(); assert not n, f'console_host.c:{n}'; n=d.console_host_graphics(); assert not n, f'graphics renderer:{n}'; pool=concurrent.futures.ThreadPoolExecutor(4); jobs=[pool.submit(f) for f in [d.console_host_write,d.console_host_write,d.console_host_navigate,d.console_host_navigate]]; [j.result() for j in jobs]; n=d.console_host_concurrent_check(); assert not n, f'concurrency:{n}'; print('PASS: production console model, renderer guards/pitches/16/24/32bpp, wrap/CR/tab/backspace, overwrite/viewport, PS2 E0/Pause/modifiers, HID navigation/held keys, concurrent writers/navigation; graphics gate, negative/extreme clipping, RGB conversion and terminal restoration.')")
