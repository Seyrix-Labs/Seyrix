param([Parameter(Mandatory=$true)][string]$Source, [string]$Output='', [switch]$AeroUi)
. "$PSScriptRoot/Common.ps1"
$sourcePath = (Resolve-Path -LiteralPath $Source).Path
if (!$Output) { $Output = Join-Path $script:Build 'nativehello.elf' }
$isCpp = [IO.Path]::GetExtension($sourcePath).Equals('.cpp',[StringComparison]::OrdinalIgnoreCase)
if ([IO.Path]::GetExtension($sourcePath) -notin @('.c','.cpp')) { throw 'Native applications must use a .c or .cpp source file.' }
if ($AeroUi -and !$isCpp) { throw 'Aero UI applications must use a C++ source file.' }
$outputPath = [IO.Path]::GetFullPath($Output)
New-Item -ItemType Directory -Force (Split-Path $outputPath) | Out-Null
$tools = Get-KernelTools
$temporary = Join-Path $script:Build ('.app-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $temporary | Out-Null
$flags = @('--target=x86_64-unknown-none-elf','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-pic','-fno-pie','-mno-red-zone','-mgeneral-regs-only','-mcmodel=small','-fno-unwind-tables','-fno-asynchronous-unwind-tables','-O2','-I',"$script:Root/userland/libc/include",'-I',"$script:Root/userland/include",'-I',"$script:Root/kernel/include")
$cppFlags = $flags + @('-x','c++','-std=c++17','-Wall','-Wextra','-Werror','-Wpedantic','-fno-exceptions','-fno-rtti','-fno-threadsafe-statics','-fno-aligned-new','-nostdinc++')
if ($AeroUi) {
    $flags += @('-I',"$script:Root/userland/aero")
    $cppFlags += @('-I',"$script:Root/userland/aero",'-I',"$script:Root/userland/libraries/aero-ui/include")
}
try {
    $objects = @(); $index = 0
    $startup = if ($isCpp) { "$script:Root/userland/crt/cpp_start.S" } else { "$script:Root/userland/crt/start.S" }
    $inputs = @($startup,"$script:Root/userland/lib/syscall.S","$script:Root/userland/libc/string.c","$script:Root/userland/libc/syscalls.c","$script:Root/userland/libc/stdio.c",$sourcePath)
    if ($isCpp) { $inputs += "$script:Root/userland/libc/cpp_runtime.cpp" }
    if ($AeroUi) {
        foreach ($librarySource in @('placement_new.cpp','theme.cpp','font.cpp','canvas.cpp','widget.cpp','container.cpp','layout.cpp','label.cpp','button.cpp','textfield.cpp','scrollview.cpp','listview.cpp','window.cpp','application.cpp')) {
            $inputs += Join-Path $script:Root "userland/libraries/aero-ui/src/$librarySource"
        }
        $inputs += "$script:Root/userland/aero/render.c"
    }
    foreach ($inputPath in $inputs) {
        $object = Join-Path $temporary "$index.o"; ++$index
        $arguments = if ($inputPath.EndsWith('.cpp',[StringComparison]::OrdinalIgnoreCase)) { $cppFlags } else { $flags }
        if ($inputPath.EndsWith('.c',[StringComparison]::OrdinalIgnoreCase)) { $arguments += @('-std=c17','-Wall','-Wextra','-Werror','-Wpedantic') }
        Invoke-Tool $tools.Clang ($arguments + @('-c',$inputPath,'-o',$object))
        $objects += $object
    }
    $linked = Join-Path $temporary 'application.elf'
    Invoke-Tool $tools.Lld (@('-m','elf_x86_64','-static','--no-undefined','--fatal-warnings','-z','max-page-size=0x1000','-z','noexecstack','-T',"$script:Root/userland/linker.ld",'-o',$linked) + $objects)
    & "$PSScriptRoot/Validate-App.ps1" -Path $linked
    Copy-Item -LiteralPath $linked -Destination $outputPath -Force
    $language = if ($isCpp) { 'C++' } else { 'C' }
    Write-Host "Built freestanding native $language application: $outputPath"
} finally {
    # This directory is generated beneath the fixed build workspace.
    $resolved = [IO.Path]::GetFullPath($temporary)
    if (!$resolved.StartsWith($script:Build + [IO.Path]::DirectorySeparatorChar)) { throw 'Unsafe app temporary directory.' }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
