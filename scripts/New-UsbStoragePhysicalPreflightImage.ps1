param([ValidateSet('Error','Warn','Info','Debug','Trace')][string]$LogLevel='Info')
. "$PSScriptRoot/Common.ps1"

$buildRoot=Join-Path $script:Build 'usb-storage-physical-preflight'
$expectedRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'usb-storage-physical-preflight'))

& "$PSScriptRoot/Build.ps1" -UsbStoragePhysicalPreflight -BootCheckpoint 0 -LogLevel $LogLevel
if (!$?) { throw 'The isolated inventory-only USB preflight build failed.' }

if ([IO.Path]::GetFullPath($buildRoot) -cne $expectedRoot -or !(Test-Path -LiteralPath $buildRoot -PathType Container)) {
    throw 'The inventory-only image output directory is missing or unexpected.'
}
if ((Get-Item -LiteralPath $buildRoot -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
    throw 'Refusing linked inventory-only image output directory.'
}

$markerPath=Join-Path $buildRoot 'physical-preflight-build.json'
$mapPath=Join-Path $buildRoot 'kernel.map'
$kernelPath=Join-Path $buildRoot 'seyrix-kernel.elf'
$initramfsPath=Join-Path $buildRoot 'initramfs.sxr'
foreach ($path in @($markerPath,$mapPath,$kernelPath,$initramfsPath)) {
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing inventory-only build input: $path" }
}
$marker=Get-Content -LiteralPath $markerPath -Raw | ConvertFrom-Json
if (!$marker.read_only_physical_preflight -or $marker.contains_writer -or $marker.contains_block_registry -or
    $marker.contains_filesystem -or $marker.contains_partition_publisher -or $marker.physical_write_authorization -or
    $marker.expected_vpd83_identifier -or $marker.expected_usb_vid -or $marker.expected_usb_pid -or
    $marker.expected_inquiry_vendor -or $marker.expected_inquiry_product -or $marker.expected_inquiry_revision -or
    $marker.linked_symbol_audit.status -cne 'PASS') {
    throw 'Inventory-only image packaging requires a passing unpinned read-only preflight build.'
}
$requiredSources=@('kernel/drivers/usb/xhci_device.c','kernel/drivers/usb/usb_storage.c','kernel/drivers/usb/usb_preflight.c')
foreach ($source in $requiredSources) {
    if ($marker.source_allowlist -notcontains $source) { throw "Inventory-only build omitted required diagnostic source: $source" }
}
$forbiddenSources=@($marker.source_allowlist | Where-Object { $_ -match '(?i)(?:block\.c|gpt\.c|mbr\.c|/fs/|physical_acceptance|physical_run|usb_reboot_verify|usbwrite)' })
if ($forbiddenSources.Count) { throw "Inventory-only build admitted forbidden source: $($forbiddenSources -join ', ')" }
$mapSha256=(Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant()
if ($mapSha256 -cne [string]$marker.linked_symbol_audit.kernel_map_sha256) {
    throw 'The physical-preflight link map does not match its linked-symbol audit.'
}
$initramfs=[IO.File]::ReadAllBytes($initramfsPath)
if ($initramfs.Length -ne 64 -or @($initramfs | Where-Object { $_ -ne 0 }).Count) {
    throw 'Inventory-only image packaging requires the exact inert 64-byte initramfs.'
}

$limine=Assert-Limine
$efi=[IO.File]::ReadAllBytes((Join-Path $limine 'BOOTX64.EFI'))
$kernel=[IO.File]::ReadAllBytes($kernelPath)
$config=[IO.File]::ReadAllBytes((Join-Path $script:Root 'tools/limine.conf'))
if (!('SeyrixUsbImage' -as [type])) { Add-Type -Path "$PSScriptRoot/UsbImage.cs" }
$image=[SeyrixUsbImage]::CreateInventoryOnlyPreflight($efi,$kernel,$config,$initramfs)
$rawPath=Join-Path $buildRoot 'seyrix-usb-physical-preflight-uefi.img'
if ((Test-Path -LiteralPath $rawPath) -and ((Get-Item -LiteralPath $rawPath -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
    throw 'Refusing linked inventory-only raw image.'
}
[IO.File]::WriteAllBytes($rawPath,$image)
$image=$null
[SeyrixUsbImage]::ValidateInventoryOnlyPreflight([IO.File]::ReadAllBytes($rawPath),$efi,$kernel,$config,$initramfs)

$git=Find-Tool 'git.exe' 'SEYRIX_GIT'
$sourceCommit=& $git -C $script:Root rev-parse HEAD
if ($LASTEXITCODE -ne 0) { throw 'Could not identify the source commit for the inventory-only image.' }
$kernelSha256=(Get-FileHash -LiteralPath $kernelPath -Algorithm SHA256).Hash.ToLowerInvariant()
$imageSha256=(Get-FileHash -LiteralPath $rawPath -Algorithm SHA256).Hash.ToLowerInvariant()
$isoPath=Join-Path $buildRoot 'seyrix-usb-physical-preflight.iso'
if (!(Test-Path -LiteralPath $isoPath -PathType Leaf)) { throw 'The validated inventory-only ISO is missing.' }
$isoSha256=(Get-FileHash -LiteralPath $isoPath -Algorithm SHA256).Hash.ToLowerInvariant()
$manifest=[ordered]@{
    status='PASS'
    profile='inventory-only USB physical preflight'
    image='build/usb-storage-physical-preflight/seyrix-usb-physical-preflight-uefi.img'
    image_bytes=(Get-Item -LiteralPath $rawPath).Length
    image_sha256=$imageSha256
    iso='build/usb-storage-physical-preflight/seyrix-usb-physical-preflight.iso'
    iso_sha256=$isoSha256
    source_commit=([string]$sourceCommit).Trim()
    kernel='build/usb-storage-physical-preflight/seyrix-kernel.elf'
    kernel_sha256=$kernelSha256
    link_map='build/usb-storage-physical-preflight/kernel.map'
    link_map_sha256=$mapSha256
    linked_symbol_audit='PASS'
    gpt_fat32_and_exact_boot_contents='PASS'
    identity_pin='NONE'
    contains_writer=$false
    contains_block_registry=$false
    contains_filesystem=$false
    contains_partition_publisher=$false
    physical_write_authorization=$false
    created_utc=[DateTimeOffset]::UtcNow.ToString('o')
}
$manifestPath=Join-Path $buildRoot 'usb-image-manifest.json'
$manifest | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $manifestPath -Encoding ascii
Write-Host "Created and validated inventory-only UEFI USB image: $rawPath"
Write-Host "SHA-256: $imageSha256"
