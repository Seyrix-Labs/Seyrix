param()
. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$directory=Join-Path $script:Build 'verification/phase9e/host-build'
New-Item -ItemType Directory -Force $directory | Out-Null
$include=@('-I',"$script:Root/userland/libc/include",'-I',"$script:Root/userland/include",'-I',"$script:Root/kernel/include",'-I',"$script:Root/userland/aero",'-I',"$script:Root/userland/libraries/aero-ui/include")
$cFlags=@('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O1','-Wall','-Wextra','-Werror','-Wpedantic')+$include
$cppFlags=@('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c++17','-O1','-Wall','-Wextra','-Werror','-Wpedantic','-fno-exceptions','-fno-rtti','-fno-threadsafe-statics','-fno-aligned-new','-nostdinc++')+$include
$objects=@();$index=0
foreach($source in @('userland/libc/string.c','userland/aero/render.c')) {
    $object=Join-Path $directory "$index.obj";++$index
    Invoke-Tool $tools.Clang ($cFlags+@('-c',"$script:Root/$source",'-o',$object));$objects+=$object
}
foreach($source in @('placement_new.cpp','theme.cpp','font.cpp','canvas.cpp','widget.cpp','container.cpp','layout.cpp','label.cpp','button.cpp','textfield.cpp','scrollview.cpp','listview.cpp','window.cpp','application.cpp')) {
    $object=Join-Path $directory "$index.obj";++$index
    Invoke-Tool $tools.Clang ($cppFlags+@('-c',"$script:Root/userland/libraries/aero-ui/src/$source",'-o',$object));$objects+=$object
}
$testObject=Join-Path $directory "$index.obj"
Invoke-Tool $tools.Clang ($cppFlags+@('-c',"$PSScriptRoot/phase9e_host.cpp",'-o',$testObject));$objects+=$testObject
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/phase9e_host.dll")+$objects)
$python=Find-Tool 'python3' 'SEYRIX_PYTHON'
Invoke-Tool $python @("$PSScriptRoot/phase9e_host.py")
Write-Host 'PASS: production Aero UI framework lifecycle, IPC validation, widgets, layout, pointer capture, editing, font fallback, canvas bounds, allocation failure and cleanup.'
