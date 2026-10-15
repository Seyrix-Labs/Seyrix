. "$PSScriptRoot/Common.ps1"
$artifactDir=Join-Path $script:Root 'artifacts/phase8a-usb-storage-readonly'
$expectedRoot=[IO.Path]::GetFullPath($script:Root)+[IO.Path]::DirectorySeparatorChar
if (![IO.Path]::GetFullPath($artifactDir).StartsWith($expectedRoot,[StringComparison]::OrdinalIgnoreCase)) { throw 'Artifact path escaped repository root.' }
if ((Get-Item -LiteralPath $script:Root -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Refusing linked workspace root: $($script:Root)" }
if ((Test-Path -LiteralPath (Join-Path $script:Root 'artifacts')) -and ((Get-Item -LiteralPath (Join-Path $script:Root 'artifacts') -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Refusing linked artifacts directory.' }
if (Test-Path -LiteralPath $artifactDir) {
    if ((Get-Item -LiteralPath $artifactDir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Refusing linked artifact directory: $artifactDir" }
}
New-Item -ItemType Directory -Force $artifactDir | Out-Null
& "$PSScriptRoot/Build.ps1" -UsbStorageReadOnlyDiagnostic -BootCheckpoint 0
$map=Get-Content -LiteralPath "$script:Build/kernel.map" -Raw
foreach ($symbol in @('block_physical_authorize','ahci_physical_writetest','storage_writetest','physical_run_start','physical_acceptance')) { if ($map.Contains($symbol)) { throw "Read-only diagnostic unexpectedly contains physical authorization/write symbol: $symbol" } }
& "$PSScriptRoot/New-Image.ps1"
$image=Join-Path $artifactDir 'seyrix-usb-mass-storage-readonly.iso'
if ((Test-Path -LiteralPath $image) -and ((Get-Item -LiteralPath $image -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Refusing linked diagnostic ISO.' }
Copy-Item -LiteralPath "$script:Build/seyrix.iso" -Destination $image -Force
& "$script:Root/tests/UsbStorageReadOnlyDiagnosticQemu.ps1" -Iso $image
$xorriso=Find-Tool 'xorriso.exe' 'SEYRIX_XORRISO'
$isoCheck=Join-Path $script:Build 'verification/phase8a-usb-storage-readonly-iso-check'
New-Item -ItemType Directory -Force $isoCheck | Out-Null
$isoKernel=Join-Path $isoCheck 'seyrix-kernel.elf'; $isoInitramfs=Join-Path $isoCheck 'initramfs.sxr'
Push-Location $script:Root
try {
    Invoke-Tool $xorriso @('-osirrox','on','-indev',$image,'-extract','/boot/seyrix-kernel.elf','build/verification/phase8a-usb-storage-readonly-iso-check/seyrix-kernel.elf')
    Invoke-Tool $xorriso @('-osirrox','on','-indev',$image,'-extract','/boot/initramfs.sxr','build/verification/phase8a-usb-storage-readonly-iso-check/initramfs.sxr')
} finally { Pop-Location }
foreach ($pair in @(
    [pscustomobject]@{source="$script:Build/seyrix-kernel.elf";extracted=$isoKernel},
    [pscustomobject]@{source="$script:Build/initramfs.sxr";extracted=$isoInitramfs}
)) {
    if ((Get-FileHash -LiteralPath $pair.source -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath $pair.extracted -Algorithm SHA256).Hash) { throw "ISO boot file differs from the freshly built diagnostic input: $($pair.source)" }
}
. "$PSScriptRoot/UsbImage.ps1"
$usbInputs=Get-UsbImageInputs
& "$PSScriptRoot/New-UsbImage.ps1"
$rawImage=Join-Path $artifactDir 'seyrix-usb-mass-storage-readonly-uefi.img'
if ((Test-Path -LiteralPath $rawImage) -and ((Get-Item -LiteralPath $rawImage -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Refusing linked raw diagnostic image.' }
Copy-Item -LiteralPath "$script:Build/seyrix-usb.img" -Destination $rawImage -Force
[SeyrixUsbImage]::Validate([IO.File]::ReadAllBytes($rawImage),$usbInputs.Efi,$usbInputs.Kernel,$usbInputs.Config,$usbInputs.Initramfs)
& "$script:Root/tests/UsbStorageReadOnlyDiagnosticQemu.ps1" -RawUsbImage $rawImage
$isoHash=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash.ToLowerInvariant()
$rawHash=(Get-FileHash -LiteralPath $rawImage -Algorithm SHA256).Hash.ToLowerInvariant()
$isoBytes=(Get-Item -LiteralPath $image).Length; $rawBytes=(Get-Item -LiteralPath $rawImage).Length
$kernelHash=(Get-FileHash -LiteralPath "$script:Build/seyrix-kernel.elf" -Algorithm SHA256).Hash.ToLowerInvariant()
$initramfsHash=(Get-FileHash -LiteralPath "$script:Build/initramfs.sxr" -Algorithm SHA256).Hash.ToLowerInvariant()
$head=& (Find-Tool 'git.exe' 'SEYRIX_GIT') -C $script:Root rev-parse HEAD
if ($LASTEXITCODE -ne 0) { throw 'Could not identify the source base commit.' }
$readme=@'
# Seyrix Phase 8A USB mass-storage read-only diagnostic

Raw UEFI USB image: __RAW_IMAGE__
Raw image bytes: __RAW_BYTES__
Raw image SHA-256: __RAW_HASH__
Diagnostic ISO: __ISO_IMAGE__
ISO bytes: __ISO_BYTES__
ISO SHA-256: __ISO_HASH__
Embedded kernel SHA-256 (ISO and raw image): __KERNEL_HASH__
Embedded initramfs SHA-256 (ISO and raw image): __INITRAMFS_HASH__
Source base commit: __HEAD__
Build source: uncommitted working-tree changes based on that commit.

The ISO and raw image contain the same freshly built diagnostic kernel and initramfs. The raw image is a 128 MiB, 512-byte-sector GPT disk with one FAT32 EFI System Partition and the x64 UEFI removable-media loader at `EFI/BOOT/BOOTX64.EFI`. Its source and artifact bytes were reopened and structurally checked after writing.

The diagnostic initializes xHCI USB storage only. It does not initialize AHCI, NVMe, or VirtIO block devices. USB BOT accepts only INQUIRY, TEST UNIT READY, REQUEST SENSE, READ CAPACITY(10/16), and READ(10/16). USB block devices and their partitions have no write or flush callbacks. SCSI write, format, unmap, and cache-sync commands are rejected before transport submission.

The USB SCSI INQUIRY vendor/product/revision text is supplied by the USB bridge/device and is not proof of the attached HDD's identity. The image does not match or hard-code the Windows-reported JMicron name or bridge serial.

## Initial physical read-only test (operator-reported)

Seyrix reportedly booted on real UEFI hardware. USB0 reported 122,880,000 logical blocks of 512 bytes (62,914,560,000 bytes, about 62.9 GB). USB1 reported 312,581,808 logical blocks of 512 bytes (160,041,885,696 bytes, about 160.0 GB), matching the expected Hitachi capacity. Both roots reportedly passed `storage readtest`; repeated LBA 0 reads were identical, and multi-block and final-LBA reads succeeded. The operator reports that no physical write or flush was intentionally performed. Capacity and bridge-reported inquiry strings do not prove underlying-drive identity. The supplied physical screenshot did not establish publication of the Hitachi's expected MBR partition; that remains unconfirmed.

## Physical test instructions

1. Use an already-prepared Seyrix diagnostic boot stick. This task does not authorize or perform physical-media imaging; do not write this image to a USB device. Keep the Hitachi disk disconnected during any separately arranged preparation of boot media.
2. Shut down Windows before connecting the Hitachi disk through the JMicron USB-to-SATA adapter. Boot the test machine in x64 UEFI mode from the prepared Seyrix stick. Secure Boot may need to be disabled because this pinned Limine EFI loader is unsigned. Do not change Windows boot configuration.
3. Disconnect unrelated external USB storage. The only USB mass-storage devices should be the Seyrix boot stick and the JMicron adapter with the Hitachi 160 GB HDD. The QEMU test used separate virtual USB storage devices and a virtual keyboard; it did not test the exact physical bridge or disk.
4. At the shell, run `storage`. Confirm there are exactly two USB roots: one matching the prepared boot stick and one around 160 GB with 512-byte logical blocks. Device names such as `usb0` and `usb1` depend on enumeration order. Capacity and bridge inquiry strings alone do not prove which underlying drive is attached. If device mapping is uncertain, an extra storage device appears, or capacity/geometry differs, stop and power off. Do not assume the Hitachi MBR child was published; the physical test did not confirm it.
5. Treat the SCSI INQUIRY line as bridge/device-reported text only. Do not use a JMicron product string or bridge serial as proof that the underlying drive is the Hitachi.
6. Run `storage readtest` and confirm `READ TEST PASS` for both USB roots. It reads LBA 0 twice, an unaligned multi-block range, and each root's final LBA through the production read-only block path. It issues no writes or flushes.
7. The Hitachi volume is NTFS, which Seyrix does not mount. Do not run format, partition, filesystem-write, cache-sync, or other storage-mutating commands. Record the output, power the machine off, and disconnect the adapter only after power is off. Do not reconnect the Hitachi to Windows without a separate read-only handling plan.

QEMU verification used only disposable regular-file backing images. The raw UEFI test booted from the GPT/FAT32 USB image, enumerated a distinct sparse 160 GB MBR/FAT32 USB target plus a USB keyboard, exercised the shell through keyboard input, and confirmed zero write and flush operations on both USB block backends plus unchanged image/fixture data. EDK2 may update its per-run copied UEFI variables file; that file is separate from both USB images. QEMU's generic USB mass-storage emulation does not prove physical JMicron/Hitachi compatibility. This artifact-generation run did not access raw physical disks or flash physical USB media.
'@
$replacements=@{
    '__RAW_IMAGE__'='artifacts/phase8a-usb-storage-readonly/seyrix-usb-mass-storage-readonly-uefi.img'; '__RAW_BYTES__'=[string]$rawBytes; '__RAW_HASH__'=$rawHash
    '__ISO_IMAGE__'='artifacts/phase8a-usb-storage-readonly/seyrix-usb-mass-storage-readonly.iso'; '__ISO_BYTES__'=[string]$isoBytes; '__ISO_HASH__'=$isoHash
    '__KERNEL_HASH__'=$kernelHash; '__INITRAMFS_HASH__'=$initramfsHash; '__HEAD__'=$head
}
foreach ($key in $replacements.Keys) { $readme=$readme.Replace($key,[string]$replacements[$key]) }
$readme | Set-Content -LiteralPath (Join-Path $artifactDir 'README.md')
@("$isoHash  $(Split-Path -Leaf $image)","$rawHash  $(Split-Path -Leaf $rawImage)") | Set-Content -LiteralPath (Join-Path $artifactDir 'SHA256SUMS.txt') -Encoding ascii
@{status='QEMU PASS; initial physical read-only test reported; Hitachi MBR publication unconfirmed';
    rawImage='artifacts/phase8a-usb-storage-readonly/seyrix-usb-mass-storage-readonly-uefi.img';rawBytes=$rawBytes;rawSha256=$rawHash;
    iso='artifacts/phase8a-usb-storage-readonly/seyrix-usb-mass-storage-readonly.iso';isoBytes=$isoBytes;isoSha256=$isoHash;
    kernelSha256=$kernelHash;initramfsSha256=$initramfsHash;sourceBase=$head;sourceTree='working-tree build based on sourceBase';
    buildMode='USB read-only diagnostic; AHCI/NVMe/VirtIO initialization disabled';qemuIsoResults='build/verification/usb-storage-readonly-diagnostic/results.json';
    qemuRawUefiResults='build/verification/usb-storage-readonly-diagnostic/raw-uefi-results.json';
    physicalValidation='operator-reported initial read-only test; MBR publication unconfirmed';physicalWritesIntentionallyIssued=$false;physicalFlushesIntentionallyIssued=$false} |
    ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $artifactDir 'manifest.json')
Write-Host "Created and QEMU-verified read-only raw UEFI USB image: $rawImage"
Write-Host "SHA-256: $rawHash"
