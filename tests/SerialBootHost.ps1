. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$dir="$script:Build/verification/phase7f/serial-host"
New-Item -ItemType Directory -Force $dir | Out-Null
Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-O2','-std=c17','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$PSScriptRoot/serial_boot_host.c",'-o',"$dir/serial.obj")
Invoke-Tool $tools.Lld @('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$dir/serial.dll","$dir/serial.obj")
$python=if($env:SEYRIX_PYTHON){$env:SEYRIX_PYTHON}else{Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$dir/serial.dll').serial_boot_contract(); assert not n, f'serial boot assertion line {n}'; print('PASS: delayed UART receive, absent COM1, frozen receive/transmit, failure latch, disappearing UART.')")
