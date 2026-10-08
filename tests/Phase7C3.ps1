param([switch]$SkipPriorRegressions)
. "$PSScriptRoot/../scripts/Common.ps1"
if (!$SkipPriorRegressions) {
    & "$PSScriptRoot/Phase7B.ps1"
    & "$PSScriptRoot/AhciHost.ps1"
    & "$PSScriptRoot/UsbTopology.ps1"
    & "$PSScriptRoot/Pci.ps1"
    & "$PSScriptRoot/../scripts/Build.ps1" -BootCheckpoint 0
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($uefi in @($false,$true)) {
        & "$PSScriptRoot/AhciQemu.ps1" -Uefi:$uefi -MultipleDisks -MixedNvme
        & "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi:$uefi -MultipleDisks -MixedStorage
        & "$PSScriptRoot/UsbKeyboard.ps1" -Uefi:$uefi -IrqMode Both -HubDepth 1 -Hotplug
    }
}
& "$PSScriptRoot/VirtioHost.ps1"
try {
    & "$PSScriptRoot/../scripts/Build.ps1" -Phase7C3 -BootCheckpoint 0
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($uefi in @($false,$true)) {
        foreach ($sector in @(512,4096)) {
            foreach ($multiple in @($false,$true)) {
                foreach ($intx in @($false,$true)) {
                    & "$PSScriptRoot/VirtioStorageQemu.ps1" -Lifecycle -Uefi:$uefi -Sector $sector -MultipleDisks:$multiple -Intx:$intx
                }
            }
        }
    }
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1" -BootCheckpoint 0
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
}
foreach ($uefi in @($false,$true)) {
    foreach ($sector in @(512,4096)) {
        & "$PSScriptRoot/VirtioStorageQemu.ps1" -Uefi:$uefi -Sector $sector
        & "$PSScriptRoot/VirtioStorageQemu.ps1" -Uefi:$uefi -Sector $sector -MultipleDisks
        & "$PSScriptRoot/VirtioStorageQemu.ps1" -Uefi:$uefi -Sector $sector -MultipleDisks -MixedStorage
    }
    & "$PSScriptRoot/VirtioStorageQemu.ps1" -Uefi:$uefi -Intx
}
@{status='PASS';nativeLifecycleCases=270;qemuLifecycleCases=16;qemuShellCases=14;firmware=@('BIOS','UEFI');
    sectorSizes=@(512,4096);irq=@('MSI-X','INTx');mixedNvmeAhciUsbVirtio=$true;zeroDiskWrites=$true;
    priorRegressions=(!$SkipPriorRegressions);physicalValidation='not applicable; virtualization backend'} |
    ConvertTo-Json | Set-Content "$script:Build/verification/phase7c3/results.json"
Write-Host 'PASS: Phase7C3 modern read-only VirtIO Block, shared GPT/FAT32/readtest, real IRQ queues and exact teardown.'
