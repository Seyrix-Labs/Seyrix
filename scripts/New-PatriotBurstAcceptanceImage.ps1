# Dedicated hardware policy; all compilation and tests use a private source copy.
# No ordinary build outputs are overwritten and no physical devices are opened.
. "$PSScriptRoot/Common.ps1"
$destination = Join-Path $script:Build ('physical-phase7d-patriot-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
$stage = Join-Path $destination 'source'
New-Item -ItemType Directory -Path $stage | Out-Null
foreach ($name in @('kernel','scripts','tests','userland','tools')) {
    Copy-Item -LiteralPath (Join-Path $script:Root $name) -Destination $stage -Recurse
}
New-Item -ItemType Directory -Path "$stage/build" | Out-Null
& "$stage/tests/AhciHost.ps1"
& "$stage/tests/PhysicalBlockHost.ps1"
& "$stage/scripts/Build.ps1" -BootCheckpoint 0 -PhysicalStorageWriteTest -PhysicalStorageWriteConfirmation 'PATRIOT BURST DESTRUCTIVE WRITE TEST' -PhysicalStorageWriteSerial '7FEF070A0C0800285881' -PhysicalStorageWriteWwn absent -PhysicalStorageWriteController '0000:02:00.1' -PhysicalStorageWritePort 4
& "$stage/scripts/New-UsbImage.ps1"
& "$stage/tests/Inspect-UsbImage.ps1" -NegativeControls
$image = Join-Path $destination 'seyrix-patriot-burst-write-acceptance-uefi.img'
Copy-Item -LiteralPath "$stage/build/seyrix-usb.img" -Destination $image
$hash = (Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
"$hash  $([IO.Path]::GetFileName($image))" | Set-Content -LiteralPath "$image.sha256" -Encoding ascii
[ordered]@{
    image=$image; sha256=$hash; bytes=(Get-Item -LiteralPath $image).Length
    boot='x64 UEFI; raw GPT/FAT32 ESP'; backend='AHCI/SATA'; model='Patriot Burst'
    serial='7FEF070A0C0800285881'; wwn='NOT ADVERTISED'; wwnRequired=$false
    sectors=468862128; logicalSectorBytes=512; flushCacheExtRequired=$true
    controller='0000:02:00.1'; ahciPort=4; enumerationUsedAsIdentity=$false
    scratchFirst=468861000; scratchLast=468861031
    identityPinned=$true; automaticStart=$false
    runtimeConfirmationRequired='PATRIOT BURST DESTRUCTIVE WRITE TEST'
    excluded=@('All other SATA devices','TOSHIBA HDWD120','NVMe','All non-AHCI devices')
    flow=@('Original snapshot','Pattern A write','Flush','Readback A','Pattern B write','Flush','Readback B','Original restore','Flush','Exact restoration readback')
    passRequiresExactRestoration=$true; physicalHardwareResult='NOT RUN'
    sourceSnapshot=$stage
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $destination 'manifest.json') -Encoding utf8
Write-Host "Artifact: $image"
Write-Host "SHA256: $hash"
