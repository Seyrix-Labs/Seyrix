param([ValidatePattern('^phase8f(?:-[a-z0-9]+)?$')][string]$EvidenceName='phase8f')
. "$PSScriptRoot/../scripts/Common.ps1"
& "$PSScriptRoot/UsbTopology.ps1"
& "$PSScriptRoot/ConsoleHost.ps1"
$tools=Get-KernelTools; $objects=@()
foreach ($source in @('kernel/drivers/graphics.c','kernel/ipc/ipc.c','kernel/drivers/usb/hid_keyboard.c','tests/graphics_host.c')) {
    $object=Join-Path $script:Build ('graphics_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-I',"$script:Root/kernel/include/third_party",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/graphics_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/phase8f_host.py",$EvidenceName)
