param([switch]$SkipBuild,[switch]$SkipQemu)
. "$PSScriptRoot/../scripts/Common.ps1"
if(!$SkipBuild){& "$script:Root/scripts/Build.ps1";& "$script:Root/scripts/New-Image.ps1"}
$tools=Get-KernelTools;$dir="$script:Build/verification/phase7e";New-Item -ItemType Directory -Force $dir|Out-Null
$objects=@();foreach($source in @('kernel/core/string.c','kernel/firmware/acpi.c','tests/phase7e_host.c')){$o=Join-Path $dir (($source-replace '[/\\.]','_')+'.o');Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-O2','-std=c17','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$o);$objects+=$o}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$dir/phase7e_host.dll")+$objects)
$python=if($env:SEYRIX_PYTHON){$env:SEYRIX_PYTHON}else{Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$dir/phase7e_host.dll').phase7e_host_contract(); assert not n, f'Phase7E host assertion line {n}'; print('PASS: invalid FADT checksum/length, GAS address space/offset/access-size, and invalid/missing S5 rejected.')")
& "$PSScriptRoot/PowerSyncHost.ps1"
if(!$SkipQemu){$fw=Get-UefiFirmware;Invoke-Tool $python @("$PSScriptRoot/phase7e_qemu.py",'--qemu',(Get-Qemu),'--iso',"$script:Build/seyrix.iso",'--code',$fw.Code,'--vars',$fw.Vars);Invoke-Tool $python @("$PSScriptRoot/phase7e_qemu.py",'--qemu',(Get-Qemu),'--iso',"$script:Build/seyrix.iso",'--code',$fw.Code,'--vars',$fw.Vars,'--storage-status')}
