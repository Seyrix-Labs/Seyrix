# Focused read-only storage workloads with existing read-only/snapshot fixtures
# and zero-write assertions. No Phase7D/write/scratch test is invoked.
. "$PSScriptRoot/../scripts/Common.ps1"
$evidence=Join-Path $script:Build 'verification/console'
New-Item -ItemType Directory -Force $evidence | Out-Null
Start-Transcript -Path "$evidence/read-only-regressions.log" -Force | Out-Null
try {
    foreach ($test in @('StorageHost','NvmeHost','AhciHost','UsbTopology','VirtioHost','Fat32Host','DmaHost','PhysicalBlockHost','Acpi','Pci','Routing','SharedIntx','FramebufferLayout','ConsoleHost')) { & "$PSScriptRoot/$test.ps1" }
    & "$PSScriptRoot/../scripts/Build.ps1" -BootCheckpoint 0
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($uefi in @($false,$true)) {
        & "$PSScriptRoot/Fat32Qemu.ps1" -Uefi:$uefi
        & "$PSScriptRoot/AhciQemu.ps1" -Uefi:$uefi -MultipleDisks -MixedNvme
        & "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi:$uefi -MultipleDisks -MixedStorage -Hotplug
        & "$PSScriptRoot/VirtioStorageQemu.ps1" -Uefi:$uefi -MultipleDisks -MixedStorage
        & "$PSScriptRoot/UsbKeyboard.ps1" -Uefi:$uefi -IrqMode Both -HubDepth 1 -Hotplug
    }
    & "$PSScriptRoot/Fat32Qemu.ps1" -Uefi -Sector 4096
    & "$PSScriptRoot/AhciQemu.ps1" -Uefi -PhysicalSector 4096
    & "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi -SuperSpeed -Sector 4096
    & "$PSScriptRoot/VirtioStorageQemu.ps1" -Uefi -Sector 4096 -Intx
    & "$PSScriptRoot/../scripts/Build.ps1" -Phase7A -BootCheckpoint 0
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/StorageQemu.ps1" -DualController -MultipleNamespaces
    & "$PSScriptRoot/StorageQemu.ps1" -Uefi -Sector 4096
    & "$PSScriptRoot/../scripts/Build.ps1" -Phase7C1 -BootCheckpoint 0
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/AhciStorageQemu.ps1" -Uefi -MultipleDisks
    & "$PSScriptRoot/../scripts/Build.ps1" -Phase7C3 -BootCheckpoint 0
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/VirtioStorageQemu.ps1" -Uefi -Lifecycle
    [ordered]@{status='PASS';scope='existing read-only storage, IRQ/DMA/resource recovery, USB keyboard/hub/hotplug, BIOS/UEFI';guestWrites='not run';physical='PENDING'} | ConvertTo-Json | Set-Content "$evidence/read-only-regressions.json"
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1" -BootCheckpoint 0
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    Stop-Transcript | Out-Null
}
