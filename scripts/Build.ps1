param([switch]$PanicTest)
. "$PSScriptRoot/Common.ps1"
& "$PSScriptRoot/Configure.ps1"
$tools = Get-Content -LiteralPath "$script:Build/toolchain.json" -Raw | ConvertFrom-Json
$objects = @()
$sources = @('kernel/arch/x86_64/boot.c', 'kernel/arch/x86_64/serial.c',
    'kernel/arch/x86_64/cpu.S', 'kernel/core/main.c', 'kernel/core/panic.c')
$flags = @('--target=x86_64-unknown-none-elf', '-ffreestanding', '-fno-stack-protector',
    '-fno-pic', '-fno-pie', '-mno-red-zone', '-mcmodel=kernel', '-mgeneral-regs-only',
    '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-g', '-O2',
    '-I', "$script:Root/kernel/include", '-I', "$script:Root/kernel/include/third_party")
foreach ($source in $sources) {
    $object = Join-Path $script:Build (($source -replace '[/\\.]', '_') + '.o')
    $arguments = $flags
    if ($source.EndsWith('.c')) { $arguments += @('-std=c17', '-Wall', '-Wextra', '-Werror', '-Wpedantic') }
    if ($PanicTest) { $arguments += '-DCALYX_TEST_PANIC=1' }
    Invoke-Tool $tools.Clang ($arguments + @('-c', "$script:Root/$source", '-o', $object))
    $objects += $object
}
Invoke-Tool $tools.Lld (@('-m', 'elf_x86_64', '-static', '--no-undefined', '--fatal-warnings',
    '-z', 'max-page-size=0x1000', '-z', 'noexecstack', '-T', "$script:Root/kernel/arch/x86_64/linker.ld",
    '-Map', "$script:Build/kernel.map", '-o', "$script:Build/calyx-kernel.elf") + $objects)
Write-Host "Built $script:Build/calyx-kernel.elf (PanicTest=$PanicTest)"
