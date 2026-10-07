param([switch]$SkipPriorRegressions)
. "$PSScriptRoot/../scripts/Common.ps1"
try {
    if (!$SkipPriorRegressions) { & "$PSScriptRoot/Phase7B.ps1" }
    & "$PSScriptRoot/AhciHost.ps1"
    foreach ($irq in @('Default','INTx')) {
        & "$PSScriptRoot/../scripts/Build.ps1" -Phase7C1 -AhciIrq $irq
        & "$PSScriptRoot/Inspect-Elf.ps1"
        & "$PSScriptRoot/../scripts/New-Image.ps1"
        foreach ($uefi in @($false,$true)) {
            foreach ($multiple in @($false,$true)) {
                & "$PSScriptRoot/AhciStorageQemu.ps1" -Uefi:$uefi -MultipleDisks:$multiple -ExpectedIrq $(if ($irq -eq 'Default') {'MSI'} else {'INTx'})
            }
        }
        & "$PSScriptRoot/../scripts/Build.ps1" -AhciIrq $irq
        & "$PSScriptRoot/Inspect-Initramfs.ps1"
        & "$PSScriptRoot/../scripts/New-Image.ps1"
        foreach ($uefi in @($false,$true)) {
            foreach ($multiple in @($false,$true)) {
                & "$PSScriptRoot/AhciQemu.ps1" -Uefi:$uefi -MultipleDisks:$multiple -ExpectedIrq $(if ($irq -eq 'Default') {'MSI'} else {'INTx'})
            }
        }
        & "$PSScriptRoot/AhciQemu.ps1" -Uefi -MultipleDisks -MixedNvme -PhysicalSector 4096 -ExpectedIrq $(if ($irq -eq 'Default') {'MSI'} else {'INTx'})
    }
    & "$PSScriptRoot/AhciQemu.ps1" -ExpectedIrq INTx -Fault root-loop
    & "$PSScriptRoot/AhciQemu.ps1" -ExpectedIrq INTx -Fault premature
    & "$PSScriptRoot/AhciQemu.ps1" -ExpectedIrq INTx -Uefi -EmptyDisk
    & "$PSScriptRoot/AhciQemu.ps1" -ExpectedIrq INTx -Uefi -NoDisk
    @{status='PASS';priorRegressions=(!$SkipPriorRegressions);firmware=@('BIOS','UEFI');irq=@('MSI','INTx');
      hostLifecycleCases=180;hostDiagnosticCases=9;hostRecoveryCases=15;qemuCases=22;logicalSectorsHost=@(512,4096);logicalSectorsQemu=@(512);physicalSectorsQemu=@(512,4096);
      bootloader='Limine v10.8.5, pre-kernel write probes removed';wholeBootDiskWrites=0;
      limitation='QEMU ide-hd rejects 4Kn configuration; valid 4Kn geometry and DMA reads verified natively';physical='pending'} |
      ConvertTo-Json | Set-Content "$script:Build/verification/phase7c1/results.json"
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1" -BootCheckpoint 0
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
}
$physical="$script:Build/verification/phase7c1/physical"
New-Item -ItemType Directory -Force $physical | Out-Null
$physicalImage="$physical/seyrix-ordinary-ahci-uefi.img"
Copy-Item -LiteralPath "$script:Build/seyrix-usb.img" -Destination $physicalImage -Force
foreach ($file in @('seyrix-kernel.elf','kernel.map','initramfs.sxr')) { Copy-Item -LiteralPath "$script:Build/$file" -Destination "$physical/$file" -Force }
Copy-Item -LiteralPath "$script:Root/tools/limine/BOOTX64.EFI" -Destination "$physical/BOOTX64.EFI" -Force
Copy-Item -LiteralPath "$script:Root/tools/limine.conf" -Destination "$physical/limine.conf" -Force
& "$PSScriptRoot/AhciQemu.ps1" -RawUefi -BootImage $physicalImage -MultipleDisks -MixedNvme
& "$PSScriptRoot/AhciQemu.ps1" -RawUefi -BootImage $physicalImage -EmptyDisk
& "$PSScriptRoot/AhciQemu.ps1" -RawUefi -BootImage $physicalImage -NoDisk
$hashes=@()
foreach ($file in @('seyrix-ordinary-ahci-uefi.img','seyrix-kernel.elf','kernel.map','initramfs.sxr','BOOTX64.EFI','limine.conf')) {
    $hash=Get-FileHash -LiteralPath "$physical/$file" -Algorithm SHA256
    $hashes+="$($hash.Hash.ToLowerInvariant())  $file"
}
$hashes | Set-Content "$physical/SHA256SUMS.txt"
@{status='emulated PASS, physical pending';image=$physicalImage;sha256=(Get-FileHash $physicalImage -Algorithm SHA256).Hash;
  bytes=(Get-Item $physicalImage).Length;limineCommit=$script:LimineCommit;bootloader='v10.8.5';
  ordinary=$true;bootCheckpoint=0;diagnostics=$false;regression=$false;nvmeEnabled=$true;ahciEnabled=$true;
  cachedAhciPortDiagnostics=$true;diagnosticCommandDiskIo=0;irq='Default';rawUefiCases=3;wholeBootDiskWrites=0;physicalDevicesWritten=0} | ConvertTo-Json | Set-Content "$physical/artifacts.json"
Write-Host 'PASS: Phase7C1 read-only AHCI/SATA, generic block/GPT/VFS, native failures/ownership, BIOS/UEFI MSI/INTx storage and shell matrix.'
