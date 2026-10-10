. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools;$dir="$script:Build/verification/phase7e-power";New-Item -ItemType Directory -Force $dir|Out-Null
$objects=@();foreach($source in @('kernel/core/string.c','kernel/drivers/block.c','kernel/firmware/power_sync.c','tests/power_sync_host.c')){$o=Join-Path $dir (($source-replace '[/\\.]','_')+'.o');Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-O2','-std=c17','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$o);$objects+=$o}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$dir/power_sync_host.dll")+$objects)
$python=if($env:SEYRIX_PYTHON){$env:SEYRIX_PYTHON}else{Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$dir/power_sync_host.dll').power_sync_host_contract(); assert not n, f'power sync assertion line {n}'; print('PASS: read-only skip; writable flush; unsupported, offline, I/O failure and timeout refuse power with identity/driver/reason diagnostics.')")
