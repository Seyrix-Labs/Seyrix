param([switch]$RuntimeOnly)
. "$PSScriptRoot/../scripts/Common.ps1"
try {
    if (!$RuntimeOnly) {
        & "$PSScriptRoot/Phase6B4.ps1"
        if (!$?) { throw 'Phase0-6B4 full regression chain failed.' }
    }
    & "$PSScriptRoot/StorageHost.ps1"
    & "$PSScriptRoot/NvmeHost.ps1"
    & "$PSScriptRoot/DmaHost.ps1"
    & "$PSScriptRoot/../scripts/Build.ps1" -Phase7A
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($uefi in @($false,$true)) {
        foreach ($sector in @(512,4096)) {
            & "$PSScriptRoot/StorageQemu.ps1" -Sector $sector -Uefi:$uefi
            & "$PSScriptRoot/StorageQemu.ps1" -Sector $sector -DualController -MultipleNamespaces -Uefi:$uefi
        }
    }
    & "$PSScriptRoot/../scripts/Build.ps1" -Phase7A -NvmeIrq INTx
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($uefi in @($false,$true)) {
        foreach ($sector in @(512,4096)) {
            & "$PSScriptRoot/StorageQemu.ps1" -Sector $sector -Uefi:$uefi -ExpectedIrq INTx
            & "$PSScriptRoot/StorageQemu.ps1" -Sector $sector -DualController -MultipleNamespaces -Uefi:$uefi -ExpectedIrq INTx
        }
    }
    @{status='PASS';scope=$(if ($RuntimeOnly) {'Phase7A focused'} else {'Phase0-7A full'});
        firmware=@('BIOS','UEFI');sectorSizes=@(512,4096);maxTestNamespaces=3;controllers=2;
        irq='MSI-X and forced INTx hardware; MSI native and generic PCI regressions (QEMU NVMe has no conventional MSI capability)';
        physical='not validated'} | ConvertTo-Json | Set-Content "$script:Build/verification/phase7a/results.json"
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
}
Write-Host 'PASS: selected Phase7A scope, generic read-only storage, NVMe interrupt reads, GPT/partitions, fault rejection and ownership accounting.'
