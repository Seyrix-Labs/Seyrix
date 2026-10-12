param()
. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$directory="$script:Build/verification/phase8f-optimization"
New-Item -ItemType Directory -Force $directory | Out-Null
foreach($name in @('scheduler_latency','latency_clock')) {
    $object="$directory/$name.obj"
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-ffunction-sections','-fdata-sections','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-I',"$script:Root/kernel/include/third_party",'-c',"$PSScriptRoot/${name}_host.c",'-o',$object)
    Invoke-Tool $tools.Lld @('-flavor','link','/dll','/noentry','/nodefaultlib','/opt:ref',"/out:$directory/$name.dll",$object)
}
$python=if($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/phase8f_optimization_host.py")
