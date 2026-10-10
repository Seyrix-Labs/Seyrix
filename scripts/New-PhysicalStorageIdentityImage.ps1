. "$PSScriptRoot/Common.ps1"
& "$PSScriptRoot/Build.ps1" -BootCheckpoint 0 -PhysicalStorageIdentity
$map=Get-Content -LiteralPath (Join-Path $script:Build 'kernel.map') -Raw
if ($map -match '\b(block_write|block_flush|block_set_writable|write_blocks|flush_blocks|storage_write_scratch|storage_writetest|ahci_physical_writetest|nvme_init|virtio_block_init|usb_init)\b') { throw "Forbidden writable/backend symbol in identity image: $($Matches[0])" }
& "$PSScriptRoot/New-UsbImage.ps1"
$destination=Join-Path $script:Build 'physical-storage-identity'
if ((Test-Path -LiteralPath $destination) -and ((Get-Item -LiteralPath $destination).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Refusing linked artifact directory.' }
New-Item -ItemType Directory -Force -Path $destination | Out-Null
foreach ($name in @('seyrix-storage-identity-uefi.img','seyrix-kernel.elf','kernel.map','manifest.json')) {
    $path=Join-Path $destination $name
    if ((Test-Path -LiteralPath $path) -and ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Refusing linked artifact file.' }
}
$image=Join-Path $destination 'seyrix-storage-identity-uefi.img'
Copy-Item -LiteralPath (Join-Path $script:Build 'seyrix-usb.img') -Destination $image
foreach ($name in @('seyrix-kernel.elf','kernel.map')) { Copy-Item -LiteralPath (Join-Path $script:Build $name) -Destination (Join-Path $destination $name) }
$hash=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
[ordered]@{image=$image;sha256=$hash;bytes=(Get-Item -LiteralPath $image).Length;mode='READ-ONLY AHCI IDENTIFY';blockWritePath=$false;flushCommands=$false;gptScan=$false;physicalHardwareResult='NOT RUN'} |
    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $destination 'manifest.json') -Encoding utf8
Write-Host "Read-only identity image: $image"
Write-Host "SHA256: $hash"
