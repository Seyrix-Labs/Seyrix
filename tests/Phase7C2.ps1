param([switch]$SkipPriorRegressions)
. "$PSScriptRoot/../scripts/Common.ps1"
$dir="$script:Build/verification/phase7c2"
New-Item -ItemType Directory -Force $dir | Out-Null
if (!$SkipPriorRegressions) {
    & "$PSScriptRoot/Phase7C1.ps1"
    & "$PSScriptRoot/Phase6B4.ps1" -RuntimeOnly
}
& "$PSScriptRoot/UsbTopology.ps1"
& "$PSScriptRoot/../scripts/Build.ps1" -BootCheckpoint 0
& "$PSScriptRoot/Inspect-Elf.ps1"
& "$PSScriptRoot/Inspect-Initramfs.ps1"
& "$PSScriptRoot/../scripts/New-Image.ps1"
foreach ($uefi in @($false,$true)) {
    & "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi:$uefi
    & "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi:$uefi -MultipleDisks -MixedStorage -Hotplug
    & "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi:$uefi -SuperSpeed
    & "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi:$uefi -SuperSpeed -Sector 4096
    & "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi:$uefi -Sector 4096
    & "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi:$uefi -HighSpeed -MultipleDisks -Hotplug
}
& "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi -HighSpeed -Sector 4096
& "$PSScriptRoot/../scripts/New-UsbImage.ps1"
& "$PSScriptRoot/Inspect-UsbImage.ps1" -NegativeControls
$physical="$dir/physical"; New-Item -ItemType Directory -Force $physical | Out-Null
$physicalImage="$physical/seyrix-ordinary-usb-storage-uefi.img"
Copy-Item -LiteralPath "$script:Build/seyrix-usb.img" -Destination $physicalImage -Force
foreach ($file in @('seyrix-kernel.elf','kernel.map','initramfs.sxr')) { Copy-Item -LiteralPath "$script:Build/$file" -Destination "$physical/$file" -Force }
Copy-Item -LiteralPath "$script:Root/tools/limine/BOOTX64.EFI" -Destination "$physical/BOOTX64.EFI" -Force
Copy-Item -LiteralPath "$script:Root/tools/limine.conf" -Destination "$physical/limine.conf" -Force
& "$PSScriptRoot/UsbStorageQemu.ps1" -Uefi -RawUsbBoot -BootImage $physicalImage -MultipleDisks -MixedStorage
$hashes=@()
foreach ($file in @('seyrix-ordinary-usb-storage-uefi.img','seyrix-kernel.elf','kernel.map','initramfs.sxr','BOOTX64.EFI','limine.conf')) {
    $hash=Get-FileHash -LiteralPath "$physical/$file" -Algorithm SHA256
    $hashes+="$($hash.Hash.ToLowerInvariant())  $file"
}
$hashes | Set-Content "$physical/SHA256SUMS.txt"
@{status='emulated/native PASS; physical pending';image=$physicalImage;sha256=(Get-FileHash $physicalImage -Algorithm SHA256).Hash;
    bytes=(Get-Item $physicalImage).Length;ordinary=$true;bootCheckpoint=0;diagnostics=$false;regression=$false;
    nvmeEnabled=$true;ahciEnabled=$true;usbStorageEnabled=$true;logicalSectors=@(512,4096);lun=0;wholeBootDiskWrites=0;physicalDevicesWritten=0;
    limineCommit=$script:LimineCommit;rawUsbUefiCases=1} | ConvertTo-Json | Set-Content "$physical/artifacts.json"
@{status='PASS';priorRegressions=(!$SkipPriorRegressions);firmware=@('BIOS','UEFI');logicalSectors=@(512,4096);usb=@('USB2 hub','High-speed root','SuperSpeed root');
    qemuCases=14;multipleUsb=$true;mixedNvmeSataUsb=$true;usbKeyboard=$true;mountedDisconnectReplug=$true;wholeBootDiskWrites=0;physical='pending'} | ConvertTo-Json | Set-Content "$dir/results.json"
Write-Host 'PASS: Phase7C2 read-only USB BOT/SCSI, generic block/GPT/FAT32, native recovery/ownership, USB2/SuperSpeed BIOS/UEFI shell and ordinary raw USB boot image.'
