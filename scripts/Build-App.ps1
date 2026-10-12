param([Parameter(Mandatory=$true)][string]$Source, [string]$Output='')
. "$PSScriptRoot/Common.ps1"
$sourcePath = (Resolve-Path -LiteralPath $Source).Path
if (!$Output) { $Output = Join-Path $script:Build 'nativehello.elf' }
$outputPath = [IO.Path]::GetFullPath($Output)
New-Item -ItemType Directory -Force (Split-Path $outputPath) | Out-Null
$tools = Get-KernelTools
$temporary = Join-Path $script:Build ('.app-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $temporary | Out-Null
$flags = @('--target=x86_64-unknown-none-elf','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-pic','-fno-pie','-mno-red-zone','-mgeneral-regs-only','-mcmodel=small','-fno-unwind-tables','-fno-asynchronous-unwind-tables','-O2','-I',"$script:Root/userland/libc/include",'-I',"$script:Root/userland/include",'-I',"$script:Root/kernel/include")
try {
    $objects = @(); $index = 0
    foreach ($inputPath in @("$script:Root/userland/crt/start.S","$script:Root/userland/lib/syscall.S","$script:Root/userland/libc/string.c","$script:Root/userland/libc/syscalls.c","$script:Root/userland/libc/stdio.c",$sourcePath)) {
        $object = Join-Path $temporary "$index.o"; ++$index
        $arguments = $flags
        if ($inputPath.EndsWith('.c')) { $arguments += @('-std=c17','-Wall','-Wextra','-Werror','-Wpedantic') }
        Invoke-Tool $tools.Clang ($arguments + @('-c',$inputPath,'-o',$object))
        $objects += $object
    }
    $linked = Join-Path $temporary 'application.elf'
    Invoke-Tool $tools.Lld (@('-m','elf_x86_64','-static','--no-undefined','--fatal-warnings','-z','max-page-size=0x1000','-z','noexecstack','-T',"$script:Root/userland/linker.ld",'-o',$linked) + $objects)
    & "$PSScriptRoot/Validate-App.ps1" -Path $linked
    Copy-Item -LiteralPath $linked -Destination $outputPath -Force
    Write-Host "Built independent native application: $outputPath"
} finally {
    # This directory is generated beneath the fixed build workspace.
    $resolved = [IO.Path]::GetFullPath($temporary)
    if (!$resolved.StartsWith($script:Build + [IO.Path]::DirectorySeparatorChar)) { throw 'Unsafe app temporary directory.' }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
