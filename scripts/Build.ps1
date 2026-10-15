param([switch]$Patriot4KActivation, [switch]$Patriot4KActivationVerifier, [switch]$Patriot4KActivationFixture, [switch]$Patriot4KActivationVerifierFixture, [switch]$Patriot4KCandidate, [switch]$Patriot4KVerifier, [switch]$GraphicsTest, [switch]$NoFramebuffer, [switch]$PhysicalAcceptance, [switch]$PhysicalPartitionPreflight, [switch]$PhysicalBootTrace, [ValidateRange(0,8)][int]$ConsoleVisibility=0, [ValidateRange(0,24)][int]$StartupCheckpoint=0, [ValidateRange(0,20)][int]$DescriptorCheckpoint=0, [switch]$EarlyFramebufferDiagnostic, [ValidateRange(0,11)][int]$BootCheckpoint=11, [switch]$NvmeDiagnostic, [switch]$DisableNvme, [switch]$PanicTest, [switch]$Regression, [switch]$UsbPoll, [switch]$Phase6B1, [switch]$Phase6B2, [switch]$Phase7A, [switch]$PciLegacy, [switch]$PciIrqDeliveryTest,
    [ValidateSet('None','Bar','Reset','Cnr','Capability','CommandError','CompletionTimeout')]
    [string]$UsbFault='None',
    [ValidateSet('Default','MSI','INTx')][string]$NvmeIrq='Default',
    [ValidateSet('Default','MSI','INTx')][string]$AhciIrq='Default', [switch]$UsbStorageReadOnlyDiagnostic,
    [switch]$Phase7C1, [switch]$Phase7C3, [switch]$Phase7D, [switch]$Phase8A, [switch]$Phase8B, [switch]$Phase8C, [ValidateRange(0,3)][int]$Phase8CInterruptionStage=0, [switch]$PhysicalStorageWriteTest, [switch]$PhysicalStorageIdentity, [switch]$PhysicalAuthorizationDiagnostic,
    [string]$PhysicalStorageWriteTarget='', [string]$PhysicalStorageWriteConfirmation='',
    [string]$PhysicalStorageWriteSerial='', [string]$PhysicalStorageWriteWwn='',
    [string]$PhysicalStorageWriteController='', [ValidateRange(-1,31)][int]$PhysicalStorageWritePort=-1,
    [ValidateSet('Normal', 'Divide', 'InvalidOpcode', 'PageFault', 'Guard', 'MissingResponse', 'MalformedResponse', 'Memory', 'StackOverflow', 'WriteProtect', 'NoExecute', 'Timer', 'Unrouted')]
    [string]$Test = 'Normal')
. "$PSScriptRoot/Common.ps1"
$runWriter=$Patriot4KActivation -or $Patriot4KActivationFixture
$runVerifier=$Patriot4KActivationVerifier -or $Patriot4KActivationVerifierFixture
$runFixture=$Patriot4KActivationFixture -or $Patriot4KActivationVerifierFixture
$profileSerial=if ($runFixture) {'QEMU4K-ACTIVATION-01'} else {'7FEF070A0C0800285881'}
if ($runWriter -or $runVerifier) {
    if (@($Patriot4KActivation,$Patriot4KActivationVerifier,$Patriot4KActivationFixture,$Patriot4KActivationVerifierFixture | Where-Object { $_ }).Count -ne 1 -or $Patriot4KCandidate -or $Patriot4KVerifier) { throw 'Choose one isolated run-bound profile; no mode overrides.' }
    if ($runWriter) { $Patriot4KCandidate=[switch]::new($true) } else { $Patriot4KVerifier=[switch]::new($true) }
}
if ($Patriot4KCandidate -or $Patriot4KVerifier) {
    if ($Patriot4KCandidate -and $Patriot4KVerifier) { throw 'Choose one 4KiB mode.' }
    if ($PhysicalAcceptance -or $PhysicalStorageIdentity -or $PhysicalAuthorizationDiagnostic -or $PhysicalPartitionPreflight -or $PhysicalStorageWriteTest -or $PhysicalStorageWriteSerial -or $PhysicalStorageWriteWwn -or $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1) { throw '4KiB mode uses only the compiled profile; overrides forbidden.' }
    if ($Patriot4KCandidate) { $PhysicalAcceptance=[switch]::new($true) }
    else {
        $PhysicalAuthorizationDiagnostic=[switch]::new($true)
        $PhysicalPartitionPreflight=[switch]::new($true)
        $PhysicalStorageWriteSerial=$profileSerial
        $PhysicalStorageWriteWwn='absent'
        $PhysicalStorageWriteController='0000:02:00.1'
        $PhysicalStorageWritePort=4
    }
}
if ($GraphicsTest -and ($Regression -or $PhysicalAcceptance -or $PhysicalAuthorizationDiagnostic -or $PhysicalStorageWriteTest -or $PhysicalStorageIdentity -or $PhysicalPartitionPreflight -or $Phase8A -or $Phase8B -or $Phase8C -or $NoFramebuffer -or $Test -ne 'Normal')) { throw 'GraphicsTest requires an isolated framebuffer QEMU fixture.' }
if ($Phase8CInterruptionStage -and !$Phase8C) { throw 'Interruption fixture requires Phase8C.' }
if (($Phase8C -and ($Phase8A -or $Phase8B)) -or ($Phase8B -and $Phase8A)) { throw 'Select one SXFS format version.' }
if ($Phase8B -or $Phase8C) { $Phase8A=[switch]::new($true) }
if ($Phase8A -and ($PhysicalAcceptance -or $PhysicalStorageIdentity -or $PhysicalStorageWriteTest -or $PhysicalAuthorizationDiagnostic -or $PhysicalPartitionPreflight -or $Phase7D -or $Regression -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Phase6B1 -or $Phase6B2 -or $Test -ne 'Normal')) { throw 'Phase8A requires an isolated virtual-filesystem build; physical and other test modes are forbidden.' }
if ($UsbStorageReadOnlyDiagnostic -and ($PhysicalAcceptance -or $PhysicalStorageIdentity -or $PhysicalStorageWriteTest -or $PhysicalAuthorizationDiagnostic -or $PhysicalPartitionPreflight -or $PhysicalBootTrace -or $EarlyFramebufferDiagnostic -or $NoFramebuffer -or $StartupCheckpoint -or $DescriptorCheckpoint -or $ConsoleVisibility -or $Phase7D -or $Regression -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Phase8A -or $Phase8B -or $Phase8C -or $Phase6B1 -or $Phase6B2 -or $GraphicsTest -or $PanicTest -or $UsbPoll -or $UsbFault -ne 'None' -or $NvmeDiagnostic -or $DisableNvme -or $PciLegacy -or $PciIrqDeliveryTest -or $NvmeIrq -ne 'Default' -or $AhciIrq -ne 'Default' -or $BootCheckpoint -ne 0 -or $Test -ne 'Normal')) { throw 'USB storage read-only diagnostic requires an isolated normal boot with no physical authorization or test mode.' }
$temporaryBuild = Join-Path $script:Build '.tmp/build'
if (Test-Path -LiteralPath $temporaryBuild) { Remove-Item -LiteralPath $temporaryBuild -Recurse -Force }
New-Item -ItemType Directory -Path $temporaryBuild -Force | Out-Null
if ($PhysicalAcceptance) {
    if ($PhysicalStorageWriteTest -or $PhysicalStorageIdentity -or $PhysicalAuthorizationDiagnostic -or $PhysicalPartitionPreflight -or $PhysicalStorageWriteConfirmation -or $PhysicalStorageWriteTarget -or $PhysicalStorageWriteSerial -or $PhysicalStorageWriteWwn -or $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1) { throw 'Acceptance uses only the compiled fixed profile; no overrides or legacy modes.' }
    $PhysicalAuthorizationDiagnostic=[switch]::new($true)
    $PhysicalPartitionPreflight=[switch]::new($true)
    $PhysicalStorageWriteSerial=$profileSerial
    $PhysicalStorageWriteWwn='absent'
    $PhysicalStorageWriteController='0000:02:00.1'
    $PhysicalStorageWritePort=4
}
if ($PhysicalPartitionPreflight -and !$PhysicalAuthorizationDiagnostic) { throw 'Partition preflight requires isolated authorization diagnostic.' }
if ($PhysicalBootTrace -and !$PhysicalAuthorizationDiagnostic) { throw "PhysicalBootTrace requires read-only authorization diagnostic." }
if ($PhysicalAuthorizationDiagnostic) {
    if ($PhysicalStorageWriteTest -or $PhysicalStorageIdentity -or $PhysicalStorageWriteConfirmation -or
        $PhysicalStorageWriteTarget -or $PhysicalStorageWriteSerial -cne $profileSerial -or
        $PhysicalStorageWriteWwn -cne 'absent' -or $PhysicalStorageWriteController -cne '0000:02:00.1' -or $PhysicalStorageWritePort -ne 4) {
        throw 'Authorization diagnostic requires the exact real Patriot identity/topology and excludes destructive mode/confirmation.'
    }
    $PhysicalStorageIdentity = [switch]::new($true)
}
if ($PhysicalStorageIdentity -and ($PhysicalStorageWriteTest -or ($EarlyFramebufferDiagnostic -and !$PhysicalBootTrace) -or $StartupCheckpoint -or $DescriptorCheckpoint -or $ConsoleVisibility -or $NvmeDiagnostic -or $PanicTest -or $Phase6B1 -or $Phase6B2 -or $PciIrqDeliveryTest -or $UsbPoll -or $UsbFault -ne 'None' -or $Phase7D -or $Regression -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Test -ne 'Normal' -or $BootCheckpoint -ne 0)) { throw 'PhysicalStorageIdentity requires an isolated normal-path build with BootCheckpoint 0; no writable/test modes.' }
if ($PhysicalStorageWriteTest) {
    throw 'Physical writer fenced: legacy mode lacks reviewed ownership manifest, replay/expiry validation and run-bound runtime confirmation. Use read-only PhysicalPartitionPreflight; no destructive candidate is authorized.'
    if ($EarlyFramebufferDiagnostic -or $StartupCheckpoint -or $DescriptorCheckpoint -or $ConsoleVisibility -or $NvmeDiagnostic -or $PanicTest -or $Phase6B1 -or $Phase6B2 -or $PciIrqDeliveryTest -or $UsbPoll -or $UsbFault -ne 'None' -or $Phase7D -or $Regression -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Test -ne 'Normal' -or ($PhysicalStorageWriteTarget -and $PhysicalStorageWriteTarget -notmatch '^sata[0-9]+$') -or $PhysicalStorageWriteConfirmation -cne 'PATRIOT BURST DESTRUCTIVE WRITE TEST') {
        throw 'PhysicalStorageWriteTest requires exact build confirmation PATRIOT BURST DESTRUCTIVE WRITE TEST, in a dedicated normal-path build.'
    }
    if ($PhysicalStorageWriteSerial -and ($PhysicalStorageWriteSerial.Length -gt 20 -or $PhysicalStorageWriteSerial -notmatch '^[A-Za-z0-9 .:_/-]+$')) { throw 'Invalid exact ATA serial.' }
    if ($PhysicalStorageWriteWwn -and $PhysicalStorageWriteWwn -cne 'absent' -and $PhysicalStorageWriteWwn -notmatch '^0x[0-9a-fA-F]{16}$') { throw 'WWN must be exact 0x plus 16 hex digits, or confirmed absent.' }
    if ($PhysicalStorageWriteController -and $PhysicalStorageWriteController -cne 'unstable' -and $PhysicalStorageWriteController -notmatch '^[0-9a-fA-F]{4}:[0-9a-fA-F]{2}:[0-1][0-9a-fA-F]\.[0-7]$') { throw 'Controller must be PCI ssss:bb:dd.f or confirmed unstable.' }
    if (($PhysicalStorageWriteController -and $PhysicalStorageWriteController -cne 'unstable') -and $PhysicalStorageWritePort -lt 0) { throw 'Stable controller requires exact AHCI port.' }
    if (($PhysicalStorageWriteController -eq 'unstable' -or !$PhysicalStorageWriteController) -and $PhysicalStorageWritePort -ne -1) { throw 'AHCI port requires a stable controller.' }
} elseif (!$PhysicalAuthorizationDiagnostic -and ($PhysicalStorageWriteTarget -or $PhysicalStorageWriteConfirmation -or $PhysicalStorageWriteSerial -or $PhysicalStorageWriteWwn -or $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1)) { throw 'Physical write target/confirmation require PhysicalStorageWriteTest.' }

if ($DescriptorCheckpoint -and (!$EarlyFramebufferDiagnostic -or $BootCheckpoint -ne 0)) { throw "DescriptorCheckpoint requires EarlyFramebufferDiagnostic and BootCheckpoint 0." }
if ($StartupCheckpoint -and (!$EarlyFramebufferDiagnostic -or $BootCheckpoint -ne 0 -or $DescriptorCheckpoint -or !$DisableNvme -or $NvmeDiagnostic -or $Regression -or $Phase7A -or $Phase6B1 -or $Phase6B2 -or $PanicTest -or $Test -ne 'Normal')) { throw 'StartupCheckpoint requires EarlyFramebufferDiagnostic, BootCheckpoint 0, DisableNvme and the normal startup path.' }
# A failed build must leave no usable stale deliverable.
if ($ConsoleVisibility -and ($EarlyFramebufferDiagnostic -or $StartupCheckpoint -or $DescriptorCheckpoint -or !$DisableNvme -or $NvmeDiagnostic -or $Regression -or $Phase7A -or $Phase6B1 -or $Phase6B2 -or $PanicTest -or $Test -ne 'Normal')) { throw 'ConsoleVisibility requires DisableNvme and ordinary startup without early fills, startup checkpoints or alternate test modes.' }
foreach ($name in @('seyrix-kernel.elf','libseyrix.o','hello.elf','abihello.elf','filetest.elf','fatfiletest.elf','sh.elf','ttytest.elf','ttyfault.elf','ttyprogress.elf','sxfstest.elf','initramfs.sxr','seyrix.iso')) {
    $outputPath = Join-Path $script:Build $name
    if (Test-Path -LiteralPath $outputPath) { Remove-Item -LiteralPath $outputPath -Force }
}
& "$PSScriptRoot/Configure.ps1"
$tools = Get-Content -LiteralPath "$script:Build/toolchain.json" -Raw | ConvertFrom-Json
$objects = @()
$sources = @('kernel/arch/x86_64/boot.c', 'kernel/arch/x86_64/serial.c',
    'kernel/arch/x86_64/cpu.S', 'kernel/arch/x86_64/descriptors.c',
    'kernel/arch/x86_64/interrupts.S', 'kernel/arch/x86_64/paging.c',
    'kernel/core/main.c', 'kernel/core/boot_checkpoint.c', 'kernel/core/panic.c', 'kernel/core/log.c',
    'kernel/core/string.c', 'kernel/memory/pmm.c', 'kernel/memory/vmm_test.c',
    'kernel/interrupts/exceptions.c', 'kernel/interrupts/irq.c', 'kernel/interrupts/irq_test.c',
    'kernel/arch/x86_64/irq_state.c', 'kernel/arch/x86_64/pic.c', 'kernel/arch/x86_64/pit.c', 'kernel/arch/x86_64/context.S', 'kernel/scheduler/scheduler.c', 'kernel/process/process.c', 'kernel/process/regions.c', 'kernel/process/startup.c', 'kernel/memory/process_memory_test.c', 'kernel/arch/x86_64/user.S')
$sources += @('kernel/arch/x86_64/syscall.c', 'kernel/arch/x86_64/syscall.S', 'kernel/syscall/syscall.c', 'kernel/memory/usercopy.c', 'kernel/process/elf.c')
$sources += 'kernel/ipc/ipc.c'
if ($Regression) { $sources += @('kernel/ipc/ipc_test.c','kernel/ipc/ipc_test.S') }
$sources += @('kernel/fs/vfs.c', 'kernel/fs/fat32.c', 'kernel/fs/io.c', 'kernel/fs/initramfs.c', 'kernel/fs/fs_test.c', 'kernel/process/fd.c', 'kernel/syscall/file_syscalls.c')
if ($Phase8C) { $sources += @('kernel/fs/snapshotfs_v3.c','kernel/fs/sxfs_kernel.c') }
elseif ($Phase8B) { $sources += @('kernel/fs/snapshotfs_v2.c','kernel/fs/sxfs_kernel.c') }
elseif ($Phase8A) { $sources += @('kernel/fs/snapshotfs.c','kernel/fs/sxfs_kernel.c') }
$testMode = @('Normal', 'Divide', 'InvalidOpcode', 'PageFault', 'Guard', 'MissingResponse', 'MalformedResponse', 'Memory', 'StackOverflow', 'WriteProtect', 'NoExecute', 'Timer', 'Unrouted').IndexOf($Test)
$sources += @('kernel/drivers/graphics.c','kernel/drivers/framebuffer.c','kernel/drivers/console.c','kernel/drivers/console_benchmark.c','kernel/drivers/tty.c','kernel/drivers/keyboard.c','kernel/drivers/ps2_keyboard.c','kernel/syscall/tty_syscalls.c','kernel/syscall/process_syscalls.c')
$sources += @('kernel/arch/x86_64/lapic.c','kernel/arch/x86_64/pci.c','kernel/drivers/pci.c','kernel/drivers/pci_irq.c','kernel/drivers/pci_mapping.c','kernel/drivers/phase6b2_test.c','kernel/drivers/usb/usb.c','kernel/drivers/usb/xhci_irq.c','kernel/drivers/usb/xhci.c','kernel/drivers/usb/xhci_ring.c','kernel/drivers/usb/xhci_device.c','kernel/drivers/usb/hid_keyboard.c')
$sources += @('kernel/firmware/acpi.c','kernel/firmware/acpi_boot.c','kernel/firmware/acpi_routing.c','kernel/firmware/power.c','kernel/firmware/power_sync.c','kernel/drivers/pci_routing.c')
$sources += @('kernel/arch/x86_64/ioapic.c','kernel/arch/x86_64/physical.c','kernel/interrupts/ioapic_model.c','kernel/interrupts/phase6b1_test.c')
$sources += @('kernel/memory/dma.c','kernel/drivers/block.c','kernel/drivers/gpt.c','kernel/drivers/mbr.c','kernel/drivers/nvme_model.c','kernel/drivers/nvme.c','kernel/drivers/storage_test.c')
$sources += @('kernel/drivers/ahci_model.c','kernel/drivers/ahci.c','kernel/drivers/storage.c')
$sources += @('kernel/drivers/usb/usb_storage.c','kernel/drivers/virtio_block_model.c','kernel/drivers/virtio_block.c')
if ($PhysicalAcceptance -or $Patriot4KVerifier) { $sources += 'kernel/drivers/physical_acceptance.c' }
if ($runWriter -or $runVerifier) { $sources += 'kernel/drivers/physical_run.c' }
if ($PhysicalStorageIdentity) {
    $sources = @($sources | Where-Object { ($_ -notlike 'kernel/drivers/usb/*' -or ($PhysicalAuthorizationDiagnostic -and $_ -ne 'kernel/drivers/usb/usb_storage.c')) -and $_ -notin @('kernel/drivers/nvme.c','kernel/drivers/nvme_model.c','kernel/drivers/virtio_block.c','kernel/drivers/virtio_block_model.c','kernel/drivers/storage_test.c') })
}
if ($PanicTest -and $Test -ne 'Normal') { throw 'PanicTest cannot be combined with another test mode.' }
$flags = @('--target=x86_64-unknown-none-elf', '-ffreestanding', '-fno-stack-protector',
    '-fno-pic', '-fno-pie', '-mno-red-zone', '-mcmodel=kernel', '-mgeneral-regs-only',
    '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-g', '-O2',
    '-I', "$script:Root/kernel/include", '-I', "$script:Root/kernel/include/third_party")
if ($GraphicsTest) { $flags += '-DSEYRIX_GRAPHICS_TEST' }
foreach ($source in $sources) {
    $object = Join-Path $temporaryBuild (($source -replace '[/\\.]', '_') + '.o')
    $arguments = $flags
    if ($source.EndsWith('.c')) { $arguments += @('-std=c17', '-Wall', '-Wextra', '-Werror', '-Wpedantic') }
    if ($NoFramebuffer) { $arguments += '-DSEYRIX_NO_FRAMEBUFFER=1' }
    if ($PanicTest) { $arguments += '-DSEYRIX_TEST_PANIC=1' }
    $arguments += "-DSEYRIX_TEST_MODE=$testMode"
    if ($PhysicalAcceptance) { $arguments += '-DSEYRIX_PHYSICAL_ACCEPTANCE=1' }
    if ($Patriot4KCandidate) { $arguments += '-DSEYRIX_PATRIOT_4K=1' }
    if ($runWriter) { $arguments += '-DSEYRIX_4K_RUNBOUND=1' }
    if ($runVerifier) { $arguments += '-DSEYRIX_4K_RUNBOUND_VERIFY=1' }
    if ($runFixture) { $arguments += '-DSEYRIX_4K_FIXTURE=1' }
    if ($Patriot4KVerifier) { $arguments += '-DSEYRIX_PATRIOT_4K_VERIFY=1' }
    if ($Phase7D) { $arguments += "-DSEYRIX_PHASE7D=1" }
    if ($Phase8A) { $arguments += '-DSEYRIX_PHASE8A=1' }
    if ($UsbStorageReadOnlyDiagnostic) { $arguments += '-DSEYRIX_USB_STORAGE_READONLY_DIAGNOSTIC=1' }
    if ($Phase8B) { $arguments += '-DSEYRIX_PHASE8B=1' }
    if ($Phase8C) { $arguments += '-DSEYRIX_PHASE8C=1' }
    if ($Phase8CInterruptionStage) { $arguments += "-DSEYRIX_PHASE8C_INTERRUPT=$Phase8CInterruptionStage" }
    if ($PhysicalPartitionPreflight) { $arguments += '-DSEYRIX_PARTITION_PREFLIGHT=1' }
    if ($PhysicalStorageIdentity) { $arguments += '-DSEYRIX_STORAGE_IDENTITY=1' }
    if ($PhysicalAuthorizationDiagnostic) { $arguments += '-DSEYRIX_AUTH_DIAGNOSTIC=1' }
    if ($PhysicalStorageWriteTest -or $PhysicalAuthorizationDiagnostic) {
        if ($PhysicalStorageWriteTest) { $arguments += '-DSEYRIX_PHYSICAL_WRITE=1' }
        $arguments += ('-DSEYRIX_PHYSICAL_SERIAL="'+$PhysicalStorageWriteSerial+'"')
        $pinned = [int][bool]($PhysicalStorageWriteSerial -and $PhysicalStorageWriteWwn -and $PhysicalStorageWriteController)
        $arguments += "-DSEYRIX_PHYSICAL_PINNED=$pinned"
        $hasWwn = [int][bool]($PhysicalStorageWriteWwn -and $PhysicalStorageWriteWwn -cne 'absent')
        $arguments += "-DSEYRIX_PHYSICAL_WWN_PRESENT=$hasWwn"
        $wwn = if ($hasWwn) {$PhysicalStorageWriteWwn} else {'0'}
        $arguments += "-DSEYRIX_PHYSICAL_WWN=${wwn}ULL"
        $stable = [int][bool]($PhysicalStorageWriteController -and $PhysicalStorageWriteController -cne 'unstable')
        $arguments += "-DSEYRIX_PHYSICAL_PORT_STABLE=$stable"
        $arguments += "-DSEYRIX_PHYSICAL_PORT=$PhysicalStorageWritePort"
        $fields = if ($stable) {$PhysicalStorageWriteController -split '[:.]'} else {@('0','0','0','0')}
        foreach ($i in 0..3) { $key=@('SEGMENT','BUS','DEVICE','FUNCTION')[$i]; $arguments += "-DSEYRIX_PHYSICAL_${key}=0x$($fields[$i])" }
    }
    $arguments += "-DSEYRIX_EARLY_FB=$([int]($EarlyFramebufferDiagnostic.IsPresent -or $PhysicalBootTrace.IsPresent))"
    $arguments += "-DSEYRIX_BOOT_TRACE=$([int]$PhysicalBootTrace.IsPresent)"
    $arguments += "-DSEYRIX_BOOT_STOP=$BootCheckpoint"
    $arguments += "-DSEYRIX_DESCRIPTOR_STOP=$DescriptorCheckpoint"
    $arguments += "-DSEYRIX_STARTUP_STOP=$StartupCheckpoint"
    $arguments += "-DSEYRIX_CONSOLE_VISIBILITY=$ConsoleVisibility"
    $usbFaultMode = @('None','Bar','Reset','Cnr','Capability','CommandError','CompletionTimeout').IndexOf($UsbFault)
    $arguments += "-DSEYRIX_USB_FAULT=$usbFaultMode"
    $arguments += "-DSEYRIX_USB_POLL=$([int]$UsbPoll.IsPresent)"
    $arguments += "-DSEYRIX_PCI_IRQ_DELIVERY=$([int]$PciIrqDeliveryTest.IsPresent)"
    $arguments += "-DSEYRIX_PCI_LEGACY=$([int]$PciLegacy.IsPresent)"
    $arguments += "-DSEYRIX_PHASE6B2=$([int]$Phase6B2.IsPresent)"
    $arguments += "-DSEYRIX_PHASE6B1=$([int]$Phase6B1.IsPresent)"
    $arguments += "-DSEYRIX_PHASE7A=$([int]$Phase7A.IsPresent)"
    $arguments += "-DSEYRIX_PHASE7C3=$([int]$Phase7C3.IsPresent)"
    $arguments += "-DSEYRIX_PHASE7C1=$([int]$Phase7C1.IsPresent)"
    $arguments += "-DSEYRIX_NVME_DIAGNOSTIC=$([int]$NvmeDiagnostic.IsPresent)"
    $arguments += "-DSEYRIX_NVME_DISABLE=$([int]$DisableNvme.IsPresent)"
    $arguments += "-DSEYRIX_NVME_IRQ=$(@{Default=7;MSI=2;INTx=1}[$NvmeIrq])"
    $arguments += "-DSEYRIX_AHCI_IRQ=$(@{Default=7;MSI=2;INTx=1}[$AhciIrq])"
    if ($Regression -or $Test -ne 'Normal' -or $PanicTest) { $arguments += '-DSEYRIX_REGRESSION=1' }
    Invoke-Tool $tools.Clang ($arguments + @('-c', "$script:Root/$source", '-o', $object))
    $objects += $object
}
Invoke-Tool $tools.Lld (@('-m', 'elf_x86_64', '-static', '--no-undefined', '--fatal-warnings',
    '-z', 'max-page-size=0x1000', '-z', 'noexecstack', '-T', "$script:Root/kernel/arch/x86_64/linker.ld",
    '-Map', "$script:Build/kernel.map", '-o', "$script:Build/seyrix-kernel.elf") + $objects)
Write-Host "Built $script:Build/seyrix-kernel.elf (PanicTest=$PanicTest, Test=$Test)"

$userFlags = @('--target=x86_64-unknown-none-elf', '-std=c17', '-Wall', '-Wextra', '-Werror', '-Wpedantic', '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-fno-pic', '-fno-pie', '-mno-red-zone', '-mgeneral-regs-only', '-mcmodel=small', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-O2', '-I', "$script:Root/userland/libc/include", '-I', "$script:Root/userland/include", '-I', "$script:Root/kernel/include")
$library = @()
if ($Phase8B) { $userFlags += '-DSEYRIX_PHASE8B=1' }
if ($Phase8C) { $userFlags += '-DSEYRIX_PHASE8C=1' }
foreach ($source in @('userland/libc/string.c','userland/libc/syscalls.c','userland/libc/stdio.c','userland/lib/syscall.S')) {
    $object = Join-Path $temporaryBuild (($source -replace '[/\\.]','_') + '.o')
    Invoke-Tool $tools.Clang ($userFlags + @('-c', "$script:Root/$source", '-o', $object))
    $library += $object
}
Invoke-Tool $tools.Lld (@('-r','-m','elf_x86_64','-o',"$script:Build/libseyrix.o") + $library)
$crt = "$temporaryBuild/userland_crt_start.o"
Invoke-Tool $tools.Clang @('--target=x86_64-unknown-none-elf','-c',"$script:Root/userland/crt/start.S",'-o',$crt)
$apps=@('hello','filetest','fatfiletest','sh','abihello','ttytest','ttyfault','ttyprogress')
if ($Phase8A) { $apps+='sxfstest' }
foreach ($app in $apps) {
    $object = "$temporaryBuild/userland_apps_${app}_main.o"
    Invoke-Tool $tools.Clang ($userFlags + @('-c', "$script:Root/userland/apps/$app/main.c", '-o', $object))
    $inputs = @($crt,$object,"$script:Build/libseyrix.o")
    if ($app -eq 'abihello') { $inputs = @($object,"$script:Build/libseyrix.o") }
    Invoke-Tool $tools.Lld (@('-m','elf_x86_64','-static','--no-undefined','--fatal-warnings','-z','max-page-size=0x1000','-z','noexecstack','-T',"$script:Root/userland/linker.ld",'-o',"$script:Build/$app.elf") + $inputs)
}
& "$PSScriptRoot/New-Initramfs.ps1" -Phase8A:$Phase8A
Remove-Item -LiteralPath $temporaryBuild -Recurse -Force
$temporaryRoot = Split-Path -Parent $temporaryBuild
if ((Test-Path -LiteralPath $temporaryRoot) -and !(Get-ChildItem -LiteralPath $temporaryRoot -Force)) {
    Remove-Item -LiteralPath $temporaryRoot -Force
}
