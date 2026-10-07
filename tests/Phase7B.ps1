param([switch]$FullRegression)
. "$PSScriptRoot/../scripts/Common.ps1"
try {
    & "$PSScriptRoot/Phase7A.ps1" -RuntimeOnly:(!$FullRegression)
    & "$PSScriptRoot/Fat32Host.ps1"
    foreach ($irq in @('Default','INTx')) {
        & "$PSScriptRoot/../scripts/Build.ps1" -NvmeIrq $irq
        & "$PSScriptRoot/Inspect-Elf.ps1"
        & "$PSScriptRoot/Inspect-Initramfs.ps1"
        & "$PSScriptRoot/../scripts/New-Image.ps1"
        foreach ($uefi in @($false,$true)) {
            foreach ($sector in @(512,4096)) {
                & "$PSScriptRoot/Fat32Qemu.ps1" -Sector $sector -Uefi:$uefi -ExpectedIrq $(if ($irq -eq 'Default') {'MSI-X'} else {'INTx'})
            }
        }
    }
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/Fat32Qemu.ps1" -Fault root-loop
    & "$PSScriptRoot/Fat32Qemu.ps1" -Sector 4096 -Fault premature
    & "$PSScriptRoot/VfsRegression.ps1"
    @{status='PASS';scope=$(if ($FullRegression) {'Phase0-7B full'} else {'Phase7A runtime/storage plus Phase7B'});
      firmware=@('BIOS','UEFI');sectorSizes=@(512,4096);irq=@('MSI-X','INTx');
      hostCases=42;qemuCases=10;initramfsRegressionMemoryMiB=@(64,128,256);lfn='ignored; validated ASCII short aliases only';physical='FAT32 not validated'} |
      ConvertTo-Json | Set-Content "$script:Build/verification/phase7b/results.json"
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
}
Write-Host 'PASS: Phase7B read-only VFS/FAT32 production NVMe/GPT shell, corruption rejection, resource recovery and Phase7A storage regressions.'
