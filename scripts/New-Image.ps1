param([switch]$Phase8A,[switch]$Phase8B,[switch]$Phase8C,[switch]$Phase8E,[switch]$Phase8F,[switch]$Phase8G,[switch]$Phase9A,[switch]$Hardening,[switch]$UsbStorageWriteExperimental,[string]$ExperimentalOutputRoot='',[switch]$UsbStorageRebootVerifier,[string]$VerifierOutputRoot='',[string]$VerifierManifest='',[switch]$UsbStoragePhysicalPreflight,[string]$PhysicalPreflightOutputRoot='',[switch]$VirtioGpuTest,[string]$VirtioGpuOutputRoot='',[switch]$FramebufferOwnershipDiagnostic,[string]$OwnershipOutputRoot='')
if ($UsbStorageWriteExperimental -and ($Phase8A -or $Phase8B -or $Phase8C -or $Phase8E -or $Phase8F -or $Phase8G -or $Phase9A -or $Hardening)) { throw 'USB storage write experiment image excludes filesystem builds.' }
if ($UsbStorageRebootVerifier -and ($UsbStorageWriteExperimental -or $Phase8A -or $Phase8B -or $Phase8C -or $Phase8E -or $Phase8F -or $Phase8G -or $Phase9A -or $Hardening -or !$VerifierOutputRoot -or !$VerifierManifest)) { throw 'USB reboot verifier packaging requires its isolated output root and external manifest; filesystem and writer modes are forbidden.' }
if ($UsbStoragePhysicalPreflight -and ($UsbStorageWriteExperimental -or $UsbStorageRebootVerifier -or $Phase8A -or $Phase8B -or $Phase8C -or $Phase8E -or $Phase8F -or $Phase8G -or $Phase9A -or $Hardening -or !$PhysicalPreflightOutputRoot)) { throw 'USB physical preflight packaging requires its isolated output root and excludes filesystems, writer, and reboot verifier modes.' }
if ($VirtioGpuTest -and ($UsbStorageWriteExperimental -or $UsbStorageRebootVerifier -or $UsbStoragePhysicalPreflight -or $Phase8A -or $Phase8B -or $Phase8C -or $Phase8E -or $Phase8F -or $Phase8G -or $Phase9A -or $Hardening -or !$VirtioGpuOutputRoot)) { throw 'VirtioGpuTest packaging requires its isolated output root and excludes all filesystem, storage, and alternate test profiles.' }
if ($FramebufferOwnershipDiagnostic -and ($UsbStorageWriteExperimental -or $UsbStorageRebootVerifier -or $UsbStoragePhysicalPreflight -or $VirtioGpuTest -or $Phase8A -or $Phase8B -or $Phase8C -or $Phase8E -or $Phase8F -or $Phase8G -or $Phase9A -or $Hardening -or !$OwnershipOutputRoot)) { throw 'FramebufferOwnershipDiagnostic packaging requires its isolated output root and excludes all filesystem, storage, GPU, and alternate test profiles.' }
if (($Phase8C -and ($Phase8A -or $Phase8B)) -or ($Phase8B -and $Phase8A)) { throw 'Select one SXFS format version.' }
if ($Phase8B -or $Phase8C) { $Phase8A=[switch]::new($true) }
if ($Phase9A) { $Phase8F=[switch]::new($true); $Phase8G=[switch]::new($true) }
. "$PSScriptRoot/Common.ps1"
$imageRoot=$script:Build
if ($UsbStorageWriteExperimental) {
    if (!$ExperimentalOutputRoot) { throw 'Experimental ISO packaging requires its isolated build output root.' }
    $imageRoot=[IO.Path]::GetFullPath($ExperimentalOutputRoot)
    $expectedRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'usb-write-experimental'))
    if ($imageRoot -cne $expectedRoot) { throw 'Experimental ISO output must use its dedicated build directory.' }
    $markerPath=Join-Path $imageRoot 'experimental-build.json'
    $modulePath=Join-Path $imageRoot 'initramfs.sxr'
    if (!(Test-Path -LiteralPath $markerPath -PathType Leaf) -or !(Test-Path -LiteralPath $modulePath -PathType Leaf)) { throw 'Experimental kernel marker or isolated boot module is missing.' }
    $marker=Get-Content -LiteralPath $markerPath -Raw | ConvertFrom-Json
    if (!$marker.experimental -or $marker.run_id -cnotmatch '^[0-9a-f]{32}$' -or !(Test-Path -LiteralPath $marker.config_path -PathType Leaf)) { throw 'Experimental build marker is malformed.' }
    $config=Get-Content -LiteralPath $marker.config_path -Raw | ConvertFrom-Json
    if ($config.run_id -cne $marker.run_id -or [IO.Path]::GetFullPath([string]$config.target_path) -cne [IO.Path]::GetFullPath([string]$marker.target_path) -or (Get-FileHash -LiteralPath $marker.target_path -Algorithm SHA256).Hash.ToLowerInvariant() -cne $marker.target_sha256) { throw 'Experimental build marker does not match its fresh run config and target image.' }
    $moduleBytes=[IO.File]::ReadAllBytes($modulePath)
    $moduleZero=$true
    foreach ($byte in $moduleBytes) { if ($byte -ne 0) { $moduleZero=$false; break } }
    if ($moduleBytes.Length -ne 64 -or !$moduleZero) { throw 'Experimental boot module must be the exact inert 64-byte placeholder.' }
} elseif ($UsbStorageRebootVerifier) {
    $imageRoot=[IO.Path]::GetFullPath($VerifierOutputRoot)
    $expectedRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'usb-storage-reboot-verifier'))
    $verificationRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'verification'))+[IO.Path]::DirectorySeparatorChar
    $manifestPath=[IO.Path]::GetFullPath($VerifierManifest)
    $markerPath=Join-Path $imageRoot 'verifier-build.json'
    if ($imageRoot -cne $expectedRoot -or !$manifestPath.StartsWith($verificationRoot,[StringComparison]::OrdinalIgnoreCase) -or !(Test-Path -LiteralPath $manifestPath -PathType Leaf) -or !(Test-Path -LiteralPath $markerPath -PathType Leaf)) { throw 'Verifier ISO requires the isolated build marker and a binary manifest under build/verification.' }
    $marker=Get-Content -LiteralPath $markerPath -Raw | ConvertFrom-Json
    if (!$marker.read_only_verifier -or $marker.contains_writer -or $marker.contains_block_registry -or $marker.contains_filesystem -or $marker.manifest_abi -ne 1 -or $marker.source_allowlist -notcontains 'kernel/drivers/usb/xhci_device.c' -or $marker.linked_symbol_audit.status -cne 'PASS') { throw 'Verifier build marker does not prove the isolated read-only source and linked-symbol profile.' }
    $mapPath=Join-Path $imageRoot 'kernel.map'
    if (!(Test-Path -LiteralPath $mapPath -PathType Leaf) -or (Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant() -cne $marker.linked_symbol_audit.kernel_map_sha256) { throw 'Verifier link-map evidence is missing or stale.' }
    $python=Find-Tool 'python3' 'SEYRIX_PYTHON'
    & $python (Join-Path $PSScriptRoot '../tests/usbwrite/reboot_fixture.py') validate-manifest --binary $manifestPath | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'USB verifier manifest failed the mandatory packaging freshness and CRC preflight.' }
    $modulePath=Join-Path $imageRoot 'initramfs.sxr'
    $manifestBytes=[IO.File]::ReadAllBytes($manifestPath)
    if ($manifestBytes.Length -ne 8938) { throw 'Verifier binary manifest has an unexpected ABI length.' }
    [IO.File]::WriteAllBytes($modulePath,$manifestBytes)
    $marker | Add-Member -NotePropertyName manifest_sha256 -NotePropertyValue (Get-FileHash -LiteralPath $modulePath -Algorithm SHA256).Hash.ToLowerInvariant() -Force
    $marker | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $markerPath -Encoding ascii
} elseif ($UsbStoragePhysicalPreflight) {
    $imageRoot=[IO.Path]::GetFullPath($PhysicalPreflightOutputRoot)
    $expectedRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'usb-storage-physical-preflight'))
    $markerPath=Join-Path $imageRoot 'physical-preflight-build.json'
    if ($imageRoot -cne $expectedRoot -or !(Test-Path -LiteralPath $markerPath -PathType Leaf)) { throw 'Physical preflight ISO requires its dedicated build directory and evidence marker.' }
    $marker=Get-Content -LiteralPath $markerPath -Raw | ConvertFrom-Json
    if (!$marker.read_only_physical_preflight -or $marker.contains_writer -or $marker.contains_block_registry -or
        $marker.contains_filesystem -or $marker.contains_partition_publisher -or $marker.physical_write_authorization -or
        $marker.source_allowlist -notcontains 'kernel/drivers/usb/xhci_device.c' -or
        $marker.source_allowlist -notcontains 'kernel/drivers/usb/usb_preflight.c' -or
        $marker.source_allowlist -contains 'kernel/drivers/block.c' -or
        $marker.linked_symbol_audit.status -cne 'PASS') { throw 'Physical preflight marker does not prove the isolated read-only source and linked-symbol profile.' }
    if ($marker.expected_vpd83_identifier) {
        if ([string]$marker.expected_vpd83_identifier -cnotmatch '^t(?:2:(?:[0-9a-f]{16}|[0-9a-f]{24}|[0-9a-f]{32})|3:(?:[0-9a-f]{16}|[0-9a-f]{32})|8:[0-9a-f]{32})$' -or
            [string]$marker.expected_usb_vid -cnotmatch '^(0|[1-9][0-9]{0,4})$' -or
            [string]$marker.expected_usb_pid -cnotmatch '^(0|[1-9][0-9]{0,4})$' -or
            [string]$marker.expected_inquiry_vendor -cnotmatch '^[-A-Za-z0-9 ._+:/]+$' -or
            [string]$marker.expected_inquiry_product -cnotmatch '^[-A-Za-z0-9 ._+:/]+$' -or
            [string]$marker.expected_inquiry_revision -cnotmatch '^[-A-Za-z0-9 ._+:/]+$') { throw 'Physical preflight marker lacks a complete observed USB/SCSI identity pin.' }
    } elseif ($marker.expected_usb_vid -or $marker.expected_usb_pid -or $marker.expected_inquiry_vendor -or $marker.expected_inquiry_product -or $marker.expected_inquiry_revision) {
        throw 'Inventory-only physical preflight must not carry a partial identity pin.'
    }
    $mapPath=Join-Path $imageRoot 'kernel.map'
    if (!(Test-Path -LiteralPath $mapPath -PathType Leaf) -or (Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant() -cne $marker.linked_symbol_audit.kernel_map_sha256) { throw 'Physical preflight link-map evidence is missing or stale.' }
    $modulePath=Join-Path $imageRoot 'initramfs.sxr'
    $moduleBytes=[IO.File]::ReadAllBytes($modulePath)
    if ($moduleBytes.Length -ne 64 -or @($moduleBytes | Where-Object { $_ -ne 0 }).Count) { throw 'Physical preflight boot module must be the exact inert 64-byte placeholder.' }
} elseif ($VirtioGpuTest) {
    $imageRoot=[IO.Path]::GetFullPath($VirtioGpuOutputRoot)
    $expectedRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'virtio-gpu-test'))
    $markerPath=Join-Path $imageRoot 'virtio-gpu-test-build.json'
    if ($imageRoot -cne $expectedRoot -or !(Test-Path -LiteralPath $markerPath -PathType Leaf)) { throw 'VirtioGpuTest ISO requires its dedicated build directory and source/link audit marker.' }
    $marker=Get-Content -LiteralPath $markerPath -Raw | ConvertFrom-Json
    if (!$marker.virtio_gpu_qemu_test -or $marker.storage_initialization_enabled -or
        $marker.qemu_attaches_physical_disks -or $marker.contains_virgl -or
        $marker.protocol -cne 'OASIS VirtIO 1.4' -or
        $marker.source_allowlist -notcontains 'kernel/core/main.c' -or
        $marker.source_allowlist -notcontains 'kernel/drivers/virtio_gpu.c' -or
        $marker.source_allowlist -notcontains 'kernel/drivers/virtio_gpu_protocol.c' -or
        $marker.linked_symbol_audit.status -cne 'PASS') { throw 'VirtioGpuTest marker does not prove an isolated modern 2D boot path with storage initialization disabled.' }
    $mapPath=Join-Path $imageRoot 'kernel.map'
    if (!(Test-Path -LiteralPath $mapPath -PathType Leaf) -or
        (Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant() -cne $marker.linked_symbol_audit.kernel_map_sha256) { throw 'VirtioGpuTest link-map evidence is missing or stale.' }
    $modulePath=Join-Path $imageRoot 'initramfs.sxr'
    $moduleBytes=[IO.File]::ReadAllBytes($modulePath)
    if ($moduleBytes.Length -ne 64 -or @($moduleBytes | Where-Object { $_ -ne 0 }).Count) { throw 'VirtioGpuTest boot module must be the exact inert 64-byte placeholder.' }
} elseif ($FramebufferOwnershipDiagnostic) {
    $imageRoot=[IO.Path]::GetFullPath($OwnershipOutputRoot)
    $expectedRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'framebuffer-ownership-diagnostic'))
    $markerPath=Join-Path $imageRoot 'framebuffer-ownership-build.json'
    if ($imageRoot -cne $expectedRoot -or !(Test-Path -LiteralPath $markerPath -PathType Leaf)) { throw 'Framebuffer ownership ISO requires its dedicated build directory and source/link audit marker.' }
    $marker=Get-Content -LiteralPath $markerPath -Raw | ConvertFrom-Json
    if (!$marker.read_only_framebuffer_ownership_diagnostic -or !$marker.pci_config_writes_hard_disabled -or
        !$marker.active_bar_sizing_compiled_out -or !$marker.framebuffer_aperture_mapping_and_painting_disabled -or
        $marker.contains_virtio_gpu_driver -or $marker.contains_dma_driver -or $marker.contains_storage_drivers -or
        $marker.source_allowlist -notcontains 'kernel/core/framebuffer_ownership.c' -or
        $marker.source_allowlist -contains 'kernel/drivers/virtio_gpu.c' -or
        $marker.source_allowlist -contains 'kernel/memory/dma.c' -or
        $marker.linked_symbol_audit.status -cne 'PASS') { throw 'Framebuffer ownership marker does not prove the isolated read-only source and linked-symbol profile.' }
    $mapPath=Join-Path $imageRoot 'kernel.map'
    if (!(Test-Path -LiteralPath $mapPath -PathType Leaf) -or
        (Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant() -cne $marker.linked_symbol_audit.kernel_map_sha256) { throw 'Framebuffer ownership link-map evidence is missing or stale.' }
    $modulePath=Join-Path $imageRoot 'initramfs.sxr'
    $moduleBytes=[IO.File]::ReadAllBytes($modulePath)
    if ($moduleBytes.Length -ne 64 -or @($moduleBytes | Where-Object { $_ -ne 0 }).Count) { throw 'Framebuffer ownership boot module must be the exact inert 64-byte placeholder.' }
} elseif ($ExperimentalOutputRoot) { throw 'ExperimentalOutputRoot requires UsbStorageWriteExperimental.' }
$limine = Assert-Limine
$xorriso = Find-Tool 'xorriso.exe' 'SEYRIX_XORRISO'
if (!(Test-Path -LiteralPath (Join-Path $imageRoot 'seyrix-kernel.elf'))) { throw 'Build the kernel first: .\scripts\Build.ps1' }
if (!$UsbStorageWriteExperimental -and !$UsbStorageRebootVerifier -and !$UsbStoragePhysicalPreflight -and !$VirtioGpuTest -and !$FramebufferOwnershipDiagnostic -and !(Test-Path -LiteralPath "$script:Build/hello.elf")) { throw 'Build the independent userspace ELF first: .\scripts\Build.ps1' }
$stage = Join-Path $imageRoot 'iso-root'
if ([IO.Path]::GetFullPath($stage) -ne [IO.Path]::GetFullPath((Join-Path $imageRoot 'iso-root'))) {
    throw "Refusing to stage an ISO outside this project's build directory: $stage"
}
if (Test-Path -LiteralPath $stage) {
    $stageItem = Get-Item -LiteralPath $stage -Force
    if ($stageItem.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Refusing linked ISO staging directory: $stage" }
    if ($VirtioGpuTest -or $FramebufferOwnershipDiagnostic) { throw "Preserving an existing isolated diagnostic ISO staging directory for inspection: $stage" }
    foreach ($child in Get-ChildItem -LiteralPath $stage -Force -Recurse) {
        if ($child.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Refusing linked ISO staging path: $($child.FullName)" }
    }
    Remove-Item -LiteralPath $stage -Recurse -Force
}
New-Item -ItemType Directory -Force "$stage/boot/limine", "$stage/EFI/BOOT" | Out-Null
Copy-Item -LiteralPath (Join-Path $imageRoot 'seyrix-kernel.elf') -Destination "$stage/boot/seyrix-kernel.elf"
if (!$UsbStorageWriteExperimental -and !$UsbStorageRebootVerifier -and !$UsbStoragePhysicalPreflight -and !$VirtioGpuTest -and !$FramebufferOwnershipDiagnostic) { & "$PSScriptRoot/New-Initramfs.ps1" -Phase8A:$Phase8A -Phase8E:$Phase8E -Phase8F:$Phase8F -Phase8G:$Phase8G -Phase9A:$Phase9A -Hardening:$Hardening }
Copy-Item -LiteralPath (Join-Path $imageRoot 'initramfs.sxr') -Destination "$stage/boot/initramfs.sxr"
Copy-Item -LiteralPath "$script:Root/tools/limine.conf" -Destination "$stage/limine.conf"
foreach ($file in @('limine-bios.sys', 'limine-bios-cd.bin', 'limine-uefi-cd.bin')) {
    Copy-Item -LiteralPath "$limine/$file" -Destination "$stage/boot/limine/$file"
}
Copy-Item -LiteralPath "$limine/BOOTX64.EFI" -Destination "$stage/EFI/BOOT/BOOTX64.EFI"
$isoName=if ($UsbStorageWriteExperimental) {'seyrix-usb-write-experimental.iso'} elseif ($UsbStorageRebootVerifier) {'seyrix-usb-storage-reboot-verifier.iso'} elseif ($UsbStoragePhysicalPreflight) {'seyrix-usb-physical-preflight.iso'} elseif ($FramebufferOwnershipDiagnostic) {'seyrix-framebuffer-ownership-diagnostic.iso'} elseif ($VirtioGpuTest) {'seyrix-virtio-gpu-test.iso'} else {'seyrix.iso'}
$finalIsoPath=Join-Path $imageRoot $isoName
$temporaryIsoPath=Join-Path $imageRoot ('.'+$isoName+'.tmp')
$backupIsoPath=Join-Path $imageRoot ('.'+$isoName+'.previous')
if ((Test-Path -LiteralPath $temporaryIsoPath) -or (Test-Path -LiteralPath $backupIsoPath)) { throw 'An ISO transaction artifact already exists. Preserve and inspect it before retrying.' }
Push-Location $imageRoot
try {
$mkisofsArgs = @('-as', 'mkisofs', '-R', '-r', '-J',
    '--modification-date=2000010100000000', '--set_all_file_dates', '2000010100000000')
$gptDiskGuidByIso = @{
    'seyrix.iso' = '675fce90-17b1-4d0d-9d2b-a1b57c05d65b'
    'seyrix-usb-write-experimental.iso' = '675fce91-17b1-4d0d-9d2b-a1b57c05d65b'
    'seyrix-usb-storage-reboot-verifier.iso' = '675fce92-17b1-4d0d-9d2b-a1b57c05d65b'
    'seyrix-usb-physical-preflight.iso' = '675fce93-17b1-4d0d-9d2b-a1b57c05d65b'
    'seyrix-virtio-gpu-test.iso' = '675fce94-17b1-4d0d-9d2b-a1b57c05d65b'
    'seyrix-framebuffer-ownership-diagnostic.iso' = '675fce95-17b1-4d0d-9d2b-a1b57c05d65b'
}
if (!$gptDiskGuidByIso.ContainsKey($isoName)) { throw "No deterministic GPT disk GUID is defined for $isoName." }
# Each ISO profile keeps a stable, distinct GPT disk identity across builds.
$mkisofsArgs += @('--gpt_disk_guid', [string]$gptDiskGuidByIso[$isoName])
$mkisofsArgs += @(
    '-b', 'boot/limine/limine-bios-cd.bin', '-no-emul-boot', '-boot-load-size', '4', '-boot-info-table',
    '--efi-boot', 'boot/limine/limine-uefi-cd.bin', '-efi-boot-part', '--efi-boot-image',
    '--protective-msdos-label', 'iso-root', '-o', [IO.Path]::GetFileName($temporaryIsoPath))
Invoke-Tool $xorriso $mkisofsArgs
} finally { Pop-Location }
# Validate before publishing, preserving the last valid ISO on packaging failure.
$tempItem=Get-Item -LiteralPath $temporaryIsoPath -ErrorAction Stop
if ($tempItem.Length -lt 32768) { throw 'Generated ISO is too small to contain the boot image.' }
$report=& $xorriso '-indev' $temporaryIsoPath '-report_el_torito' 'plain' 2>&1
$reportText=$report -join "`n"
if ($LASTEXITCODE -ne 0 -or $reportText -notmatch '(?im)^El Torito boot img\s*:.*BIOS' -or $reportText -notmatch '(?im)^El Torito boot img\s*:.*UEFI') { throw 'Generated ISO failed BIOS/UEFI El Torito validation; previous ISO was preserved.' }
if (Test-Path -LiteralPath $finalIsoPath) {
    [IO.File]::Replace($temporaryIsoPath,$finalIsoPath,$backupIsoPath,$true)
    Remove-Item -LiteralPath $backupIsoPath -Force
} else { [IO.File]::Move($temporaryIsoPath,$finalIsoPath) }
Remove-Item -LiteralPath $stage -Recurse -Force
# El Torito CD boot needs no BIOS hard-disk installation step.
Write-Host "Created and validated $finalIsoPath (BIOS and UEFI El Torito entries)."
