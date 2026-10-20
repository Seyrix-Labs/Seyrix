param([ValidatePattern('^(?:phase9c|phase9d)(?:-[a-z0-9]+)?$')][string]$EvidenceName='phase9c')
. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-Wpedantic','-I',"$script:Root/kernel/include",'-c',"$PSScriptRoot/aero_shell_host.c",'-o',"$script:Build/aero_shell_host.obj")
Invoke-Tool $tools.Lld @('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/aero_shell_host.dll","$script:Build/aero_shell_host.obj")
Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c++17','-fno-exceptions','-fno-rtti','-fno-threadsafe-statics','-nostdinc++','-O2','-Wall','-Wextra','-Werror','-Wpedantic','-c',"$PSScriptRoot/cpp_host.cpp",'-o',"$script:Build/aero_cpp_host.obj")
Invoke-Tool $tools.Lld @('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/aero_cpp_host.dll","$script:Build/aero_cpp_host.obj")
$python=if($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/phase9c_host.py",$EvidenceName)
