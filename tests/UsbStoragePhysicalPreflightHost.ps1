. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$hostExecutable=Join-Path $script:Build 'usb_preflight_host.exe'
$hostArguments=@('-std=c17','-Wall','-Wextra','-Werror','-Wpedantic','-I',"$script:Root/kernel/include",
    "$script:Root/tests/usb_preflight_host.c","$script:Root/kernel/drivers/usb/usb_preflight.c",'-o',$hostExecutable)
if ($IsWindows) { $hostArguments=@('-fuse-ld=link')+$hostArguments }
Invoke-Tool $tools.Clang $hostArguments
& $hostExecutable
if ($LASTEXITCODE -ne 0) { throw "USB preflight host tests failed with exit code $LASTEXITCODE." }
& "$PSScriptRoot/UsbTopology.ps1"
if (!$?) { throw 'USB topology/storage host profile checks failed.' }
