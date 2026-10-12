param([string]$EvidenceName='phase8g')
. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-Wpedantic','-I',"$script:Root/kernel/include",'-c',"$PSScriptRoot/ipc_host.c",'-o',"$script:Build/ipc_host.obj")
Invoke-Tool $tools.Lld @('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/ipc_host.dll","$script:Build/ipc_host.obj")
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/phase8g_host.py",$EvidenceName)
