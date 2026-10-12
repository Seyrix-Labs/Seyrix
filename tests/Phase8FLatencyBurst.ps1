param()
. "$PSScriptRoot/../scripts/Common.ps1"
& "$PSScriptRoot/Phase8FHost.ps1" -EvidenceName phase8f-latency
$directory="$script:Build/verification/phase8f-latency"
$original="$script:Build/verification/phase8f-latency/graphics.c"
if (!(Test-Path $original)) { throw 'Retained original graphics.c required for comparison.' }
$tools=Get-KernelTools
$object="$directory/original-graphics.obj"
Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-I',"$script:Root/kernel/include/third_party",'-c',$original,'-o',$object)
Invoke-Tool $tools.Lld @('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$directory/original-graphics.dll",$object,"$script:Build/graphics_host_kernel_drivers_usb_hid_keyboard_c.obj","$script:Build/graphics_host_tests_graphics_host_c.obj")
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/phase8f_latency_burst.py")
