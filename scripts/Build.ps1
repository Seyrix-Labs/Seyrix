param([switch]$PanicTest,
    [ValidateSet('Normal', 'Divide', 'InvalidOpcode', 'PageFault', 'Guard', 'MissingResponse', 'MalformedResponse', 'Memory', 'StackOverflow', 'WriteProtect', 'NoExecute', 'Timer', 'Unrouted')]
    [string]$Test = 'Normal')
. "$PSScriptRoot/Common.ps1"
& "$PSScriptRoot/Configure.ps1"
$tools = Get-Content -LiteralPath "$script:Build/toolchain.json" -Raw | ConvertFrom-Json
$objects = @()
$sources = @('kernel/arch/x86_64/boot.c', 'kernel/arch/x86_64/serial.c',
    'kernel/arch/x86_64/cpu.S', 'kernel/arch/x86_64/descriptors.c',
    'kernel/arch/x86_64/interrupts.S', 'kernel/arch/x86_64/paging.c',
    'kernel/core/main.c', 'kernel/core/panic.c', 'kernel/core/log.c',
    'kernel/core/string.c', 'kernel/memory/pmm.c', 'kernel/memory/vmm_test.c',
    'kernel/interrupts/exceptions.c', 'kernel/interrupts/irq.c', 'kernel/interrupts/irq_test.c',
    'kernel/arch/x86_64/irq_state.c', 'kernel/arch/x86_64/pic.c', 'kernel/arch/x86_64/pit.c', 'kernel/arch/x86_64/context.S', 'kernel/scheduler/scheduler.c', 'kernel/process/process.c', 'kernel/arch/x86_64/user.S')
$testMode = @('Normal', 'Divide', 'InvalidOpcode', 'PageFault', 'Guard', 'MissingResponse', 'MalformedResponse', 'Memory', 'StackOverflow', 'WriteProtect', 'NoExecute', 'Timer', 'Unrouted').IndexOf($Test)
$sources += 'kernel/drivers/framebuffer.c'
if ($PanicTest -and $Test -ne 'Normal') { throw 'PanicTest cannot be combined with another test mode.' }
$flags = @('--target=x86_64-unknown-none-elf', '-ffreestanding', '-fno-stack-protector',
    '-fno-pic', '-fno-pie', '-mno-red-zone', '-mcmodel=kernel', '-mgeneral-regs-only',
    '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-g', '-O2',
    '-I', "$script:Root/kernel/include", '-I', "$script:Root/kernel/include/third_party")
foreach ($source in $sources) {
    $object = Join-Path $script:Build (($source -replace '[/\\.]', '_') + '.o')
    $arguments = $flags
    if ($source.EndsWith('.c')) { $arguments += @('-std=c17', '-Wall', '-Wextra', '-Werror', '-Wpedantic') }
    if ($PanicTest) { $arguments += '-DSEYRIX_TEST_PANIC=1' }
    $arguments += "-DSEYRIX_TEST_MODE=$testMode"
    Invoke-Tool $tools.Clang ($arguments + @('-c', "$script:Root/$source", '-o', $object))
    $objects += $object
}
Invoke-Tool $tools.Lld (@('-m', 'elf_x86_64', '-static', '--no-undefined', '--fatal-warnings',
    '-z', 'max-page-size=0x1000', '-z', 'noexecstack', '-T', "$script:Root/kernel/arch/x86_64/linker.ld",
    '-Map', "$script:Build/kernel.map", '-o', "$script:Build/seyrix-kernel.elf") + $objects)
Write-Host "Built $script:Build/seyrix-kernel.elf (PanicTest=$PanicTest, Test=$Test)"
