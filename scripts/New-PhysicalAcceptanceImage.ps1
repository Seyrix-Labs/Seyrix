. "$PSScriptRoot/Common.ps1"
$destination=Join-Path $script:Build ('physical-phase7d-acceptance-'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
$stage=Join-Path $destination 'source'
New-Item -ItemType Directory -Path "$stage/build" -Force | Out-Null
foreach ($name in @('kernel','scripts','tests','userland','tools')) {
    Copy-Item -LiteralPath (Join-Path $script:Root $name) -Destination $stage -Recurse
}
& "$stage/tests/PhysicalAcceptanceHost.ps1"
& "$stage/tests/AhciAcceptanceHost.ps1"
& "$stage/tests/PhysicalAcceptanceFence.ps1"
& "$stage/tests/ConsoleHost.ps1"
& "$stage/tests/FramebufferLayout.ps1"
& "$stage/tests/AhciHost.ps1"
& "$stage/tests/StorageHost.ps1"
& "$stage/tests/PartitionPreflightHost.ps1"
& "$stage/scripts/Build.ps1" -PhysicalAcceptance -BootCheckpoint 0 -PhysicalBootTrace
$map=Get-Content -LiteralPath "$stage/build/kernel.map" -Raw
foreach ($symbol in @('ahci_physical_writetest','tty_physical_confirmation','storage_write_scratch','nvme_init','virtio_block_init','usb_bot_command','configure_storage')) {
    if ($map -match ('\b'+$symbol+'\b')) { throw "Forbidden legacy/backend symbol: $symbol" }
}
foreach ($symbol in @('ahci_physical_acceptance','acceptance_execute','acceptance_verify','tty_acceptance_confirmation','gpt_scratch_inspect','block_acceptance_permitted','framebuffer_console_navigate')) {
    if ($map -notmatch ('\b'+$symbol+'\b')) { throw "Required symbol missing: $symbol" }
}
& "$stage/scripts/New-UsbImage.ps1"
& "$stage/tests/Inspect-UsbImage.ps1" -NegativeControls
$image=Join-Path $destination 'seyrix-phase7d-acceptance-uefi.img'
Copy-Item -LiteralPath "$stage/build/seyrix-usb.img" -Destination $image
Copy-Item -LiteralPath "$stage/build/kernel.map" -Destination "$destination/kernel.map"
Copy-Item -LiteralPath "$stage/kernel/include/seyrix/physical_acceptance.h" -Destination "$destination/compiled-profile.h"
$hash=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
"$hash  $([IO.Path]::GetFileName($image))" | Set-Content -LiteralPath "$image.sha256" -Encoding ascii
[ordered]@{
    image=$image;sha256=$hash;bytes=(Get-Item -LiteralPath $image).Length
    buildId='7D-20261010-A1';testId='sata-persist-01';sourceSnapshot=$stage;profile="$destination/compiled-profile.h"
    backend='AHCI/SATA';model='Patriot Burst';serial='7FEF070A0C0800285881';controller='0000:02:00.1';port=4
    sectorCount=468862128;sectorSize=512;wwn='absent';flushCacheExtRequired=$true;matchingDevices=1
    scratchFirst=468861000;scratchLast=468861031;scratchCount=32;scratchBytes=16384
    disposable=$true;restoration=$false;automaticStart=$false;bootDisarmed=$true
    boot='x64 UEFI GPT/FAT32';optimization='O2';checkpointPauses=0;console='early RAM-backed dirty cells, scrollback, PS2/USB keyboard, IRQ-enabled blocked review'
    confirmation='two fresh exact phrases with build identifier and displayed per-stage challenge; Enter alone rejects'
    policy='both GPTs required; no overlap; any contiguous scratch signature or sampled RAID/LVM signature rejects; unknown historical ownership requires explicit disposable acknowledgement'
    host='PASS';qemu='PENDING';physicalIdentity='previously PASS (user-provided context)';physicalWriteFlush='PENDING';physicalRebootPersistence='PENDING'
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$destination/manifest.json" -Encoding utf8
& "$stage/tests/PhysicalAcceptanceQemu.ps1" -ArtifactDirectory $destination
$firmware=Get-UefiFirmware
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
foreach ($noCom in @($false,$true)) {
    $argv=@("$stage/tests/boot_checkpoint_qemu.py",'--acceptance','--qemu',(Get-Qemu),'--image',$image,'--code',$firmware.Code,'--vars',$firmware.Vars,'--out',"$destination/verification-boot-$noCom")
    if ($noCom) { $argv+='--no-com1' }
    Invoke-Tool $python $argv
}
Invoke-Tool $python @("$stage/tests/physical_acceptance_artifact.py",'--artifact',$destination,'--qemu-io',(Join-Path (Split-Path (Get-Qemu)) 'qemu-io.exe'))
Write-Host "Artifact: $image"
Write-Host "SHA256: $hash"
