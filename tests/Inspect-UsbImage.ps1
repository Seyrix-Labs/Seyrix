param([switch]$NegativeControls,[string]$Image='')
. "$PSScriptRoot/../scripts/Common.ps1"
. "$PSScriptRoot/../scripts/UsbImage.ps1"
$inputFiles = Get-UsbImageInputs
$imagePath=if ($Image) {[IO.Path]::GetFullPath($Image)} else {Join-Path $script:Build 'seyrix-usb.img'}
$image = [IO.File]::ReadAllBytes($imagePath)
[SeyrixUsbImage]::Validate($image, $inputFiles.Efi, $inputFiles.Kernel, $inputFiles.Config, $inputFiles.Initramfs)
Write-Host 'PASS: protective MBR, both GPT headers/arrays and CRCs, one ESP, FAT32 BPB/FSInfo/backups/mirrors/allocation, on-image paths and exact boot-file contents.'
if ($NegativeControls) {
    $wrongInitramfs=[byte[]]$inputFiles.Initramfs.Clone()
    $wrongInitramfs[0]=$wrongInitramfs[0] -bxor 1
    $rejected=$false
    try { [SeyrixUsbImage]::Validate($image, $inputFiles.Efi, $inputFiles.Kernel, $inputFiles.Config, $wrongInitramfs) } catch { $rejected=$true }
    if (!$rejected) { throw 'Mismatched on-image initramfs not rejected.' }
    # Mutate only an in-memory copy; leave the deliverable unchanged.
    foreach ($offset in @(528, 1024, (262143 * 512 + 16), (2048 * 512 + 13), (2080 * 512 + 8), (6178 * 512 + 64), (6180 * 512 + 64))) {
        $original = $image[$offset]
        $image[$offset] = $original -bxor 1
        $rejected = $false
        try { [SeyrixUsbImage]::Validate($image, $inputFiles.Efi, $inputFiles.Kernel, $inputFiles.Config, $inputFiles.Initramfs) } catch { $rejected = $true }
        finally { $image[$offset] = $original }
        if (!$rejected) { throw "Corruption not rejected at offset $offset" }
    }
    Write-Host 'PASS: corrupt GPT header/type/backup, FAT32 geometry/allocation, boot-file directory entry and actual EFI file contents rejected.'
}
