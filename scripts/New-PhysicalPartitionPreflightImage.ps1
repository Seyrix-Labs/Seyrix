param([switch]$NoBootVisibility)
. "$PSScriptRoot/Common.ps1"
$destination=Join-Path $script:Build ('physical-phase7d-partition-preflight-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
$stage=Join-Path $destination 'source'
New-Item -ItemType Directory -Path "$stage/build" -Force | Out-Null
foreach ($name in @('kernel','scripts','tests','userland','tools')) {
    Copy-Item -LiteralPath (Join-Path $script:Root $name) -Destination $stage -Recurse
}
& "$stage/tests/ConsoleHost.ps1"
& "$stage/tests/FramebufferLayout.ps1"
& "$stage/tests/PhysicalBlockHost.ps1"
& "$stage/tests/AhciHost.ps1"
& "$stage/tests/StorageHost.ps1"
& "$stage/tests/PartitionPreflightHost.ps1"
& "$stage/scripts/Build.ps1" -BootCheckpoint 0 -PhysicalBootTrace:(!$NoBootVisibility) -PhysicalAuthorizationDiagnostic -PhysicalPartitionPreflight -PhysicalStorageWriteSerial '7FEF070A0C0800285881' -PhysicalStorageWriteWwn absent -PhysicalStorageWriteController '0000:02:00.1' -PhysicalStorageWritePort 4
$map=Get-Content -LiteralPath "$stage/build/kernel.map" -Raw
$forbidden='\b(block_write|block_flush|block_set_writable|block_physical_authorize|block_physical_disarm|write_blocks|flush_blocks|storage_write_scratch|storage_writetest|ahci_physical_writetest|tty_physical_confirmation|nvme_init|virtio_block_init|usb_bot_command|storage_write|storage_flush|configure_storage)\b'
if ($map -match $forbidden) { throw "Forbidden diagnostic symbol: $($Matches[0])" }
foreach ($required in @('framebuffer_console_write','framebuffer_console_navigate','console_model_put','ata_serial_compare','ahci_authorization_report','gpt_scratch_audit','ps2_keyboard_init','usb_init')) {
    if ($map -notmatch ('\b'+$required+'\b')) {throw "Required diagnostic symbol absent: $required"}
}
$kernel=[Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes("$stage/build/seyrix-kernel.elf"))
if ($kernel.Contains('PATRIOT BURST DESTRUCTIVE WRITE TEST')) { throw 'Destructive confirmation phrase present.' }
& "$stage/scripts/New-UsbImage.ps1"
& "$stage/tests/Inspect-UsbImage.ps1" -NegativeControls
$image=Join-Path $destination 'seyrix-phase7d-partition-preflight-uefi.img'
Copy-Item -LiteralPath "$stage/build/seyrix-usb.img" -Destination $image
Copy-Item -LiteralPath "$stage/build/kernel.map" -Destination (Join-Path $destination 'kernel.map')
$hash=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
"$hash  $([IO.Path]::GetFileName($image))" | Set-Content -LiteralPath "$image.sha256" -Encoding ascii
[ordered]@{
    image=$image; sha256=$hash; bytes=(Get-Item -LiteralPath $image).Length; boot='x64 UEFI raw GPT/FAT32 ESP'
    mode='Phase 7D read-only GPT and bounded ownership evidence; no destructive authorization'
    backend='AHCI/SATA'; model='Patriot Burst'; serial='7FEF070A0C0800285881'; wwn='NOT ADVERTISED'
    sectorCount=468862128; logicalSectorBytes=512; flushCacheExtRequired=$true
    controller='0000:02:00.1'; ahciPort=4; enumerationUsedAsIdentity=$false
    sharedProductionHelpers=@('ata_serial_compare','ata_physical_write_predicates','ata_physical_write_target_valid','physical_predicates','physical_matches','physical_match_count','set_capabilities')
    io='Only ATA IDENTIFY and unique exact-target READ DMA EXT may be submitted; write/flush/authorization/scratch/confirmation symbols absent'
    capabilityMetadata='Production capability availability; diagnostic has no write or flush callbacks'
    buildConfiguration=@{PhysicalBootTrace=(!$NoBootVisibility);checkpointPauses=0;BootCheckpoint=0;PhysicalPartitionPreflight=$true;PhysicalAuthorizationDiagnostic=$true;PhysicalStorageWriteTest=$false;Phase7D=$false;optimization='O2';console='RAM history, dirty cells, glyph pixel comparison';review='navigation only, PS2/USB workers, blocked bootstrap, IRQ-enabled idle'}
    scratchFirst=468861000;scratchLast=468861031;scratchAudit='PENDING physical metadata capture and explicit reservation';writeArmed=$false;flushArmed=$false
    destructiveImageModified=$false; physicalHardwareResult='NOT RUN'; sourceSnapshot=$stage
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $destination 'manifest.json') -Encoding utf8
foreach ($options in @(@{},@{UsbKeyboard=$true},@{ExactTopology=$true},@{ExactTopology=$true;DuplicateIdentity=$true},@{ExactTopology=$true;SerialMismatch=$true})) {
    & "$PSScriptRoot/../tests/PhysicalAuthorizationDiagnosticQemu.ps1" -ArtifactDirectory $destination -PartitionPreflight @options
}
foreach ($layout in @('Clear','Overlap','Corrupt','Mismatch','Unknown','Signatures')) {
    & "$PSScriptRoot/../tests/PhysicalAuthorizationDiagnosticQemu.ps1" -ArtifactDirectory $destination -PartitionPreflight -ExactTopology -Layout $layout
}
if (!$NoBootVisibility) {
    $firmware=Get-UefiFirmware
    $python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
    foreach ($noCom1 in @($false,$true)) {
        $arguments=@("$stage/tests/boot_checkpoint_qemu.py",'--qemu',(Get-Qemu),'--image',$image,'--code',$firmware.Code,'--vars',$firmware.Vars,'--out',(Join-Path $destination $(if ($noCom1) {'verification-boot-no-com1'} else {'verification-boot-com1'})))
        if ($noCom1) {$arguments+='--no-com1'}
        Invoke-Tool $python $arguments
    }
}
$manifestPath=Join-Path $destination 'manifest.json'
$manifest=Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
$manifest | Add-Member -NotePropertyName validation -NotePropertyValue ([ordered]@{
    status='PASS';packagedUefiQemuCases=11;structuralLayouts=@('absent rejected','valid clear','overlap rejected','corrupt backup rejected','backup mismatch rejected','unknown content pending','known signature evidence pending')
    protectedBlockReads=0;diskWrites=0;diskFlushes=0;fixtureHashesUnchanged=$true
    confirmation='absent; character and Enter ignored; writes impossible'
    bootWithAndWithoutCOM1=$(if ($NoBootVisibility) {'NOT RUN'} else {'PASS'})
    physicalScratchApproval='PENDING';physicalWriteFlush='PENDING';rebootPersistence='NOT RUN / INCONCLUSIVE'
})
$manifest | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $manifestPath -Encoding utf8
Write-Host "Artifact: $image"
Write-Host "SHA256: $hash"
